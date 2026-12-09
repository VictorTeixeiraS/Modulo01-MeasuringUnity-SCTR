/*
 * acq.c - aquisicao e acq_task (Core 1).
 *
 * Fonte real (padrao): adc_continuous com 2 canais (GPIO 36 = IA, GPIO 35 = VREF),
 * 19.200 Hz por canal, 12 dB, quadro de 80 conversoes (40 por canal = 2,08 ms).
 * O callback do DMA (ISR, IRAM) so notifica a acq_task; a leitura, a separacao
 * dos canais e a calibracao para mV acontecem na tarefa.
 *
 * Fonte sintetica (modo de teste, escolhido no boot pela NVS; comandos na serial,
 * ver mu_teste.h): um esp_timer de 2.083 us notifica a acq_task, que gera 40
 * amostras por canal de uma senoide de 60 Hz com degrau programavel. Os parametros
 * do gerador podem mudar em execucao (aplicados entre quadros). O resto da cadeia
 * e identico.
 *
 * Por quadro: dsp_processa_quadro -> ciclo_quadro (detector + maquina) ->
 * publica a medida no buffer duplo para o tx_scheduler. Nada bloqueante e nenhum
 * ESP_LOG no laco: anomalias viram contadores do diag (registrados no Core 0).
 */
#include "acq.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_continuous.h"

#include "ciclo.h"
#include "detector.h"
#include "diag.h"
#include "mu_config.h"

static const char *TAG = "acq";

#define ACQ_FILA_EVENTOS     32
#define ACQ_ESPERA_MAX_MS    100   /* acorda sem notificacao para o heartbeat */

#define ACQ_BIT_QUADRO       (1u << 0)   /* DMA ou esp_timer: quadro pronto */
#define ACQ_BIT_EVENTO       (1u << 1)   /* evento na fila */

static _Atomic(TaskHandle_t) s_tarefa;
static TaskHandle_t volatile s_tarefa_isr;   /* copia simples para o callback em IRAM */
static QueueHandle_t s_fila_eventos;
static atomic_int    s_estado = E1_INICIALIZACAO;

/* Buffer duplo com contador de sequencia (escritor unico: acq_task) */
static acq_medida_t s_medida[2];
static atomic_uint  s_seq;           /* numero de publicacoes; slot ativo = s_seq % 2 */

/* Estado do processamento (so a acq_task acessa) */
static fsm_t            s_fsm;
static ciclo_t          s_ciclo;
static dsp_janela_t     s_janela;
static const mu_param_t *s_param_aplicado;
static uint32_t         s_n_quadro;
static float            s_ia_mv[ACQ_AMOSTRAS_QUADRO];
static float            s_ref_mv[ACQ_AMOSTRAS_QUADRO];

/* Resumo do ADC por segundo (comando "adc"): acumulado na acq_task, publicado com seqlock */
#define ACQ_QUADROS_ESTAT   (1000000 / ACQ_PERIODO_QUADRO_US)   /* ~480 quadros = 1 s */
static acq_estat_adc_t s_estat[2];
static atomic_uint     s_estat_seq;
#define ACQ_CENTRO_MV       1650.0f   /* somas em torno do centro: menos erro de float */
static struct {
    float    ia_min, ia_max, ia_soma, ia_quad, ref_min, ref_max, ref_soma;
    float    ia_quad_c, ref_quad_c;   /* somas de (x - centro)^2 */
    uint32_t n_amostras;
    uint32_t n_quadros;
} s_acum;

/* E1: referencia em 1,65 V por 3 s seguidos */
static int64_t s_ref_desde_ms = -1;
static bool    s_referencia_ok;

/* ======================= fonte do sinal ======================= */

/*
 * Firmware unico: as duas fontes sempre compiladas; a escolha e feita no boot
 * pelo modo de teste da NVS (mu_config_teste()->fonte, comando "fonte" na serial).
 */
static bool s_sintetica;

/* ---------- gerador sintetico ---------- */

static esp_timer_handle_t s_timer;
static long s_n_sint;   /* amostra bruta (por canal) desde o inicio: fase da senoide */

static void timer_quadro(void *arg)
{
    (void)arg;
    TaskHandle_t t = atomic_load(&s_tarefa);
    if (t != NULL) {
        (void)xTaskNotify(t, ACQ_BIT_QUADRO, eSetBits);
    }
}

/*
 * Degrau na resolucao de uma amostra (19.200 Hz por canal). O primeiro degrau cai
 * no quadro que contem 'inicio_ms', na posicao escolhida (amostra 0, 20 ou 39 do
 * quadro de 40); o periodo e arredondado para um multiplo do quadro, para todos os
 * degraus cairem na mesma posicao. Os tempos contam a partir do boot ou da ultima
 * alteracao dos parametros pela serial (s_base), sempre numa fronteira de quadro.
 */
#define SINT_AMOSTRAS(ms)    ((long)(ms) * ACQ_FS_CANAL_HZ / 1000L)

static const mu_teste_t *s_sint_aplicado;   /* ponteiro da configuracao em uso */
static mu_teste_t s_sint;                    /* copia local (a acq_task e a unica leitora) */
static long  s_base;        /* amostra em que a configuracao atual passou a valer */
static long  s_degrau_ini;  /* amostra do primeiro degrau, relativa a s_base */
static long  s_degrau_per;  /* periodo em amostras, multiplo do quadro (0 = uma vez) */
static long  s_degrau_dur;  /* duracao em amostras (0 = permanente) */
static float s_h_pct[3];

static long deslocamento(mu_posicao_t pos)
{
    switch (pos) {
    case MU_POS_MEIO:
        return 20;
    case MU_POS_FIM:
        return ACQ_AMOSTRAS_QUADRO - 1;
    default:
        return 0;
    }
}

static void prepara_degrau(const mu_teste_t *t)
{
    s_sint = *t;
    s_base = s_n_sint;
    s_degrau_ini = 0;
    if (t->inicio_ms > 0u) {
        long quadro = SINT_AMOSTRAS(t->inicio_ms) / ACQ_AMOSTRAS_QUADRO;
        s_degrau_ini = quadro * ACQ_AMOSTRAS_QUADRO + deslocamento(t->posicao);
    }
    s_degrau_per = SINT_AMOSTRAS(t->periodo_ms) / ACQ_AMOSTRAS_QUADRO * ACQ_AMOSTRAS_QUADRO;
    s_degrau_dur = SINT_AMOSTRAS(t->duracao_ms);
    for (int h = 0; h < 3; h++) {
        s_h_pct[h] = (float)t->h_pct[h] / 100.0f;
    }
}

/* Troca de configuracao pela serial: aplicada so entre quadros, como os parametros */
static void parametros_sinteticos(void)
{
    const mu_teste_t *t = mu_config_teste();
    if (t != s_sint_aplicado) {
        prepara_degrau(t);
        s_sint_aplicado = t;
        diag_conta(DIAG_C_SINT_ALTERADO);
    }
}

/* Amplitude da fundamental (A RMS) na amostra n: antes ou depois do degrau */
static float corrente_sintetica(long n)
{
    long rel = n - s_base;
    if (s_sint.inicio_ms == 0u || rel < s_degrau_ini) {
        return s_sint.corrente_a;
    }
    rel -= s_degrau_ini;
    if (s_degrau_per > 0) {
        rel %= s_degrau_per;
    }
    bool ativo = s_degrau_dur == 0 || rel < s_degrau_dur;
    return ativo ? s_sint.final_a : s_sint.corrente_a;
}

/*
 * Tabela de um ciclo de seno (19.200 / 60 = 320 amostras), calculada uma vez.
 * A harmonica h na amostra n usa o indice (h x n) mod 320: sem seno por amostra
 * (o ESP32 nao tem FPU de double e sinf custaria ~80 chamadas por quadro).
 */
#define SINT_AMOSTRAS_CICLO (ACQ_FS_CANAL_HZ / 60)
static float s_seno[SINT_AMOSTRAS_CICLO];

static void prepara_tabela(void)
{
    for (int i = 0; i < SINT_AMOSTRAS_CICLO; i++) {
        s_seno[i] = sinf(2.0f * 3.14159265f * (float)i / (float)SINT_AMOSTRAS_CICLO);
    }
}

/*
 * Gera um quadro (40 amostras por canal, mV) no formato do DMA: IA em torno de
 * 1.650 mV e VREF constante em 1.650 mV. A amplitude e avaliada por amostra, entao
 * o degrau cai na posicao escolhida dentro do quadro.
 */
static void gera_quadro_sintetico(void)
{
    const float mv_por_a = 33.0f * 1000.0f / 2000.0f;   /* 16,5 mV por A no burden */
    parametros_sinteticos();
    for (int k = 0; k < ACQ_AMOSTRAS_QUADRO; k++) {
        float pico_mv = corrente_sintetica(s_n_sint) * 1.41421356f * mv_por_a;
        long n = s_n_sint++ % SINT_AMOSTRAS_CICLO;
        float y = s_seno[n];
        for (int h = 0; h < 3; h++) {
            y += s_h_pct[h] * s_seno[(n * (h + 2)) % SINT_AMOSTRAS_CICLO];
        }
        s_ia_mv[k] = 1650.0f + pico_mv * y;
        s_ref_mv[k] = 1650.0f;
    }
}

static esp_err_t inicia_sintetico(void)
{
    prepara_tabela();
    const mu_teste_t *t = mu_config_teste();
    prepara_degrau(t);
    s_sint_aplicado = t;
    const esp_timer_create_args_t targs = { .callback = timer_quadro, .name = "acq_sint" };
    esp_err_t err = esp_timer_create(&targs, &s_timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_timer_create: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGW(TAG, "GERADOR SINTETICO (sem ADC): %.1f A -> %.1f A aos %lu ms, por %lu ms, a cada %lu ms; "
                  "harmonicas 2/3/4 = %u/%u/%u %%",
             (double)t->corrente_a, (double)t->final_a, (unsigned long)t->inicio_ms,
             (unsigned long)t->duracao_ms, (unsigned long)t->periodo_ms, (unsigned)t->h_pct[0],
             (unsigned)t->h_pct[1], (unsigned)t->h_pct[2]);
    ESP_LOGW(TAG, "degrau na amostra %ld do quadro; primeira amostra do degrau = %ld, "
                  "periodo = %ld amostras (%.3f ms). Alteravel pela serial ('ajuda').",
             deslocamento(t->posicao), s_degrau_ini, s_degrau_per,
             (double)s_degrau_per * 1000.0 / ACQ_FS_CANAL_HZ);
    return ESP_OK;
}

/* ---------- ADC real ---------- */

static adc_continuous_handle_t s_adc;
static adc_cali_handle_t       s_cali;
static adc_channel_t           s_canal_ia;
static adc_channel_t           s_canal_ref;
static uint8_t                 s_bruto[ACQ_BYTES_QUADRO];
static adc_continuous_data_t   s_amostras[ACQ_CONV_QUADRO];
static size_t                  s_n_ia;
static size_t                  s_n_ref;
static DRAM_ATTR volatile uint32_t s_pool_ovf;   /* quadros perdidos: pool do driver cheio */
static uint32_t                s_pool_ovf_contado;

/* ISR (IRAM): so notifica a acq_task; o processamento todo e na tarefa */
static bool IRAM_ATTR adc_quadro_pronto(adc_continuous_handle_t h, const adc_continuous_evt_data_t *edata,
                                        void *user)
{
    (void)h;
    (void)edata;
    (void)user;
    BaseType_t acordou = pdFALSE;
    TaskHandle_t t = s_tarefa_isr;
    if (t != NULL) {
        xTaskNotifyFromISR(t, ACQ_BIT_QUADRO, eSetBits, &acordou);
    }
    return acordou == pdTRUE;
}

/* ISR (IRAM): o pool encheu (a acq_task nao consumiu a tempo) e o driver descartou dados */
static bool IRAM_ATTR adc_pool_cheio(adc_continuous_handle_t h, const adc_continuous_evt_data_t *edata,
                                     void *user)
{
    (void)h;
    (void)edata;
    (void)user;
    s_pool_ovf = s_pool_ovf + 1u;
    return false;
}

/* Repassa ao diag (contador visivel no log do supervisor, Core 0) */
static void conta_pool_ovf(void)
{
    uint32_t agora = s_pool_ovf;
    while (s_pool_ovf_contado != agora) {
        s_pool_ovf_contado++;
        diag_conta(DIAG_C_ADC_POOL_OVF);
    }
}

static float bruto_para_mv(uint32_t raw)
{
    int mv = 0;
    if (s_cali != NULL && adc_cali_raw_to_voltage(s_cali, (int)raw, &mv) == ESP_OK) {
        return (float)mv;
    }
    /* Sem calibracao: aproximacao linear de 12 bits com 12 dB (~0..3,1 V) */
    return (float)raw * 3100.0f / 4095.0f;
}

/*
 * Configura o ADC. Erros de configuracao NAO reiniciam a placa: sao registrados
 * com clareza e a MU fica em E1 (sem referencia), com rede e comandos ativos.
 */
static esp_err_t inicia_adc(void)
{
    ESP_LOGI(TAG, "ESP-IDF instalado: SOC_ADC_SAMPLE_FREQ_THRES_LOW = %d Hz, "
                  "SOC_ADC_SAMPLE_FREQ_THRES_HIGH = %d Hz, SOC_ADC_DIGI_RESULT_BYTES = %d",
             SOC_ADC_SAMPLE_FREQ_THRES_LOW, SOC_ADC_SAMPLE_FREQ_THRES_HIGH, SOC_ADC_DIGI_RESULT_BYTES);
    if (ACQ_FS_TOTAL_HZ < SOC_ADC_SAMPLE_FREQ_THRES_LOW || ACQ_FS_TOTAL_HZ > SOC_ADC_SAMPLE_FREQ_THRES_HIGH) {
        ESP_LOGE(TAG, "%d Hz (2 canais x %d Hz) fora da faixa do adc_continuous (%d a %d Hz)",
                 ACQ_FS_TOTAL_HZ, ACQ_FS_CANAL_HZ, SOC_ADC_SAMPLE_FREQ_THRES_LOW, SOC_ADC_SAMPLE_FREQ_THRES_HIGH);
        return ESP_ERR_INVALID_ARG;
    }

    adc_unit_t unidade;
    esp_err_t err = adc_continuous_io_to_channel(ACQ_GPIO_IA, &unidade, &s_canal_ia);
    if (err == ESP_OK) {
        err = adc_continuous_io_to_channel(ACQ_GPIO_VREF, &unidade, &s_canal_ref);
    }
    if (err != ESP_OK || unidade != ADC_UNIT_1) {
        ESP_LOGE(TAG, "GPIO %d/%d nao sao canais do ADC1 (%s)", ACQ_GPIO_IA, ACQ_GPIO_VREF, esp_err_to_name(err));
        return ESP_ERR_INVALID_ARG;
    }

    adc_continuous_handle_cfg_t hcfg = {
        .max_store_buf_size = ACQ_BYTES_QUADRO * 16,   /* 16 quadros = 33 ms de folga */
        .conv_frame_size = ACQ_BYTES_QUADRO,
        .flags.flush_pool = 1,                          /* pool cheio: descarta o antigo e conta */
    };
    err = adc_continuous_new_handle(&hcfg, &s_adc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc_continuous_new_handle: %s", esp_err_to_name(err));
        return err;
    }

    adc_digi_pattern_config_t padrao[ACQ_N_CANAIS] = {
        { .atten = ADC_ATTEN_DB_12, .channel = (uint8_t)s_canal_ia, .unit = ADC_UNIT_1,
          .bit_width = SOC_ADC_DIGI_MAX_BITWIDTH },
        { .atten = ADC_ATTEN_DB_12, .channel = (uint8_t)s_canal_ref, .unit = ADC_UNIT_1,
          .bit_width = SOC_ADC_DIGI_MAX_BITWIDTH },
    };
    adc_continuous_config_t cfg = {
        .pattern_num = ACQ_N_CANAIS,
        .adc_pattern = padrao,
        .sample_freq_hz = ACQ_FS_TOTAL_HZ,
        .conv_mode = ADC_CONV_SINGLE_UNIT_1,
    };
    err = adc_continuous_config(s_adc, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc_continuous_config RECUSOU %d Hz, 2 canais, 12 dB, %d bits: %s. "
                      "Sem aquisicao: a MU fica em E1.",
                 ACQ_FS_TOTAL_HZ, SOC_ADC_DIGI_MAX_BITWIDTH, esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "adc_continuous aceitou %d Hz (%d Hz por canal), quadro de %d bytes",
             ACQ_FS_TOTAL_HZ, ACQ_FS_CANAL_HZ, ACQ_BYTES_QUADRO);

    adc_cali_line_fitting_config_t ccfg = {
        .unit_id = ADC_UNIT_1,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
        .default_vref = 1100,
    };
    if (adc_cali_create_scheme_line_fitting(&ccfg, &s_cali) != ESP_OK) {
        s_cali = NULL;
        ESP_LOGW(TAG, "sem calibracao do ADC no eFuse: usando aproximacao linear");
    }

    adc_continuous_evt_cbs_t cbs = { .on_conv_done = adc_quadro_pronto, .on_pool_ovf = adc_pool_cheio };
    err = adc_continuous_register_event_callbacks(s_adc, &cbs, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc_continuous_register_event_callbacks: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "ADC: GPIO %d = canal %d (IA), GPIO %d = canal %d (VREF), %d Hz no total",
             ACQ_GPIO_IA, (int)s_canal_ia, ACQ_GPIO_VREF, (int)s_canal_ref, ACQ_FS_TOTAL_HZ);
    return ESP_OK;
}


/* ======================= interface ======================= */

esp_err_t acq_init(void)
{
    s_fila_eventos = xQueueCreate(ACQ_FILA_EVENTOS, sizeof(evento_t));
    if (s_fila_eventos == NULL) {
        return ESP_ERR_NO_MEM;
    }
    dsp_janela_init(&s_janela);
    ESP_LOGI(TAG, "quadro: %d pontos decimados, %d amostras brutas por canal, %d conversoes, %d bytes, %d us",
             ACQ_PONTOS_QUADRO, ACQ_AMOSTRAS_QUADRO, ACQ_CONV_QUADRO, ACQ_BYTES_QUADRO, ACQ_PERIODO_QUADRO_US);
    s_sintetica = (mu_config_teste()->fonte == MU_FONTE_SINTETICA);
    return s_sintetica ? inicia_sintetico() : inicia_adc();
}

esp_err_t acq_start(void)
{
    if (s_sintetica) {
        return (s_timer != NULL) ? esp_timer_start_periodic(s_timer, ACQ_PERIODO_QUADRO_US)
                                 : ESP_ERR_INVALID_STATE;
    }
    return (s_adc != NULL) ? adc_continuous_start(s_adc) : ESP_ERR_INVALID_STATE;
}

/*
 * Escritor: grava no slot inativo e so depois avanca s_seq (troca o slot ativo).
 * Leitor: a copia e valida se nenhuma publicacao terminou durante a leitura.
 * O slot lido so volta a ser escrito depois da proxima publicacao (s_seq == antes + 1),
 * entao s_seq inalterado garante copia integra. Quadro de 2,08 ms >> tempo da copia.
 */
static void publica_medida(const acq_medida_t *m)
{
    unsigned seq = atomic_load_explicit(&s_seq, memory_order_relaxed);
    unsigned inativo = (seq + 1u) % 2u;
    s_medida[inativo] = *m;
    atomic_store_explicit(&s_seq, seq + 1u, memory_order_release);
}

bool acq_le_ultima(acq_medida_t *out)
{
    for (int tentativa = 0; tentativa < 4; tentativa++) {
        unsigned antes = atomic_load_explicit(&s_seq, memory_order_acquire);
        if (antes == 0u) {
            return false;   /* nada publicado ainda */
        }
        *out = s_medida[antes % 2u];
        atomic_thread_fence(memory_order_acquire);
        unsigned depois = atomic_load_explicit(&s_seq, memory_order_relaxed);
        if (depois == antes) {
            return true;
        }
    }
    return false;
}

bool acq_envia_evento(evento_t ev)
{
    if (s_fila_eventos == NULL) {
        return false;
    }
    if (xQueueSend(s_fila_eventos, &ev, 0) != pdTRUE) {
        diag_conta(DIAG_C_EVENTOS_PERDIDOS);   /* o supervisor registra no log (Core 0) */
        return false;
    }
    TaskHandle_t t = atomic_load(&s_tarefa);
    if (t != NULL) {
        (void)xTaskNotify(t, ACQ_BIT_EVENTO, eSetBits);
    }
    return true;
}

estado_t acq_estado(void)
{
    return (estado_t)atomic_load(&s_estado);
}

/* ======================= processamento ======================= */

static void processa_evento(evento_t ev, int64_t agora_ms)
{
    if (ev == EV_RECONHECIDO) {
        ciclo_reconhece(&s_ciclo);   /* sai de E8 no proximo quadro (ciclo.h) */
        return;
    }
    estado_t e = fsm_processa(&s_fsm, ev, agora_ms);
    atomic_store(&s_estado, (int)e);
}

/* Parametros do 100/11: troca de ponteiro aplicada so entre quadros */
static const mu_param_t *parametros_do_quadro(void)
{
    const mu_param_t *p = mu_config_param();
    if (p != s_param_aplicado) {
        det_param_t dp = detector_param_padrao(p->limiar_delta_i);
        ciclo_param(&s_ciclo, &dp);
        s_param_aplicado = p;
    }
    return p;
}

/* E1: REFERENCIA_OK depois de 3 s seguidos com VREF em 1,4..1,9 V */
static void verifica_referencia(int64_t agora_ms)
{
    if (s_referencia_ok) {
        return;
    }
    float soma = 0.0f;
    for (int k = 0; k < ACQ_AMOSTRAS_QUADRO; k++) {
        soma += s_ref_mv[k];
    }
    float media = soma / (float)ACQ_AMOSTRAS_QUADRO;
    if (media < (float)ACQ_VREF_MIN_MV || media > (float)ACQ_VREF_MAX_MV) {
        diag_conta(DIAG_C_REFERENCIA_FORA);
        s_ref_desde_ms = -1;
        return;
    }
    if (s_ref_desde_ms < 0) {
        s_ref_desde_ms = agora_ms;
    } else if (agora_ms - s_ref_desde_ms >= ACQ_ESPERA_REFERENCIA_MS) {
        s_referencia_ok = true;
        processa_evento(EV_REFERENCIA_OK, agora_ms);
    }
}

/*
 * Transicoes de evento uma a uma no log (teste T2): o modo do detector mudou neste
 * quadro. Mapeia para a transicao correspondente da maquina (det_eventos_fsm).
 */
static void registra_transicao_evento(const det_resultado_t *r, float i_a)
{
    estado_t de;
    estado_t para;
    evento_t ev;
    if (r->anterior == DET_MODO_NORMAL) {
        de = E5_AVALIA_EVENTO;
        para = E7_TRANSITORIO;
        ev = EV_DELTA_ACIMA;
    } else if (r->anterior == DET_MODO_TRANSITORIO) {
        de = E7_TRANSITORIO;
        para = (r->novo == DET_MODO_EVENTO) ? E8_EVENTO : E6_NORMAL;
        ev = (r->novo == DET_MODO_EVENTO) ? EV_DELTA_CONFIRMADO : EV_ESTABILIZOU;
    } else {
        de = E8_EVENTO;
        para = E6_NORMAL;
        ev = (r->motivo == DET_MOTIVO_RECONHECIDO) ? EV_RECONHECIDO
           : (r->motivo == DET_MOTIVO_TIMEOUT)     ? EV_TIMEOUT_EVENTO
                                                    : EV_M_ESTAVEIS;
    }
    diag_t2_transicao(de, ev, para, r->delta_a, i_a, s_ciclo.det.i_ref);
}

/* Acumula o quadro no resumo do ADC; publica a cada ~1 s (poucos us por quadro) */
static void acumula_estat_adc(void)
{
    if (s_acum.n_quadros == 0u) {
        s_acum.ia_min = s_acum.ref_min = 1e9f;
        s_acum.ia_max = s_acum.ref_max = -1e9f;
        s_acum.ia_soma = s_acum.ia_quad = s_acum.ref_soma = 0.0f;
        s_acum.ia_quad_c = s_acum.ref_quad_c = 0.0f;
        s_acum.n_amostras = 0u;
    }
    /* Somas do quadro em torno de 1.650 mV (numeros pequenos: menos erro de float),
       somadas ao acumulador uma vez por quadro */
    float s_ia = 0.0f, q_ia = 0.0f, s_ref = 0.0f, q_ref = 0.0f, q_dif = 0.0f;
    for (int k = 0; k < ACQ_AMOSTRAS_QUADRO; k++) {
        float ia = s_ia_mv[k];
        float ref = s_ref_mv[k];
        s_acum.ia_min = fminf(s_acum.ia_min, ia);
        s_acum.ia_max = fmaxf(s_acum.ia_max, ia);
        s_acum.ref_min = fminf(s_acum.ref_min, ref);
        s_acum.ref_max = fmaxf(s_acum.ref_max, ref);
        float di = ia - ACQ_CENTRO_MV;
        float dr = ref - ACQ_CENTRO_MV;
        s_ia += di;
        q_ia += di * di;
        s_ref += dr;
        q_ref += dr * dr;
        float rf = s_janela.ref_iniciada ? s_janela.ref_mv : ref;   /* mesma referencia do DSP */
        q_dif += (ia - rf) * (ia - rf);
    }
    s_acum.ia_soma += s_ia;
    s_acum.ia_quad_c += q_ia;
    s_acum.ref_soma += s_ref;
    s_acum.ref_quad_c += q_ref;
    s_acum.ia_quad += q_dif;
    s_acum.n_amostras += ACQ_AMOSTRAS_QUADRO;
    if (++s_acum.n_quadros < ACQ_QUADROS_ESTAT) {
        return;
    }
    unsigned seq = atomic_load_explicit(&s_estat_seq, memory_order_relaxed);
    acq_estat_adc_t *e = &s_estat[(seq + 1u) % 2u];
    float n = (float)s_acum.n_amostras;
    float m_ia = s_acum.ia_soma / n;     /* media em torno de ACQ_CENTRO_MV */
    float m_ref = s_acum.ref_soma / n;
    e->ia_min_mv = s_acum.ia_min;
    e->ia_max_mv = s_acum.ia_max;
    e->ia_media_mv = ACQ_CENTRO_MV + m_ia;
    e->ia_rms_mv = sqrtf(s_acum.ia_quad / n);
    e->ia_ac_rms_mv = sqrtf(fmaxf(s_acum.ia_quad_c / n - m_ia * m_ia, 0.0f));
    e->ref_min_mv = s_acum.ref_min;
    e->ref_max_mv = s_acum.ref_max;
    e->ref_media_mv = ACQ_CENTRO_MV + m_ref;
    e->ref_ac_rms_mv = sqrtf(fmaxf(s_acum.ref_quad_c / n - m_ref * m_ref, 0.0f));
    e->n_janela = seq + 1u;
    atomic_store_explicit(&s_estat_seq, seq + 1u, memory_order_release);
    s_acum.n_quadros = 0u;
}

bool acq_estat_adc(acq_estat_adc_t *out)
{
    for (int tentativa = 0; tentativa < 4; tentativa++) {
        unsigned antes = atomic_load_explicit(&s_estat_seq, memory_order_acquire);
        if (antes == 0u) {
            return false;
        }
        *out = s_estat[antes % 2u];
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&s_estat_seq, memory_order_relaxed) == antes) {
            return true;
        }
    }
    return false;
}

/* Um quadro completo em s_ia_mv / s_ref_mv */
static void processa_quadro(int64_t agora_ms)
{
    int64_t t0 = diag_ciclo_inicio();
    diag_frame_alterna();
    acumula_estat_adc();
    verifica_referencia(agora_ms);
    const mu_param_t *p = parametros_do_quadro();

    dsp_saida_t d;
    dsp_processa_quadro(&s_janela, s_ia_mv, s_ref_mv, ACQ_AMOSTRAS_QUADRO, p->canal_a_ganho,
                        p->canal_a_offset, &d);
    ciclo_saida_t c;
    ciclo_quadro(&s_ciclo, d.valido, d.ia_a, agora_ms, &c);
    atomic_store(&s_estado, (int)c.estado);
    if (c.inicio_evento) {
        diag_meas_sobe();   /* tsDeteccao registrado: GPIO 26 sobe */
    }
    if (c.det.anterior != c.det.novo) {
        registra_transicao_evento(&c.det, d.ia_a);
    }

    acq_medida_t m = {
        .n_quadro = ++s_n_quadro,
        .t_ms = agora_ms,
        .ia = d.ia_a,
        .estado = c.estado,
        .publicar = c.publicar,
        .modo_evento = c.modo_evento,
        .ts_deteccao_ms = c.ts_deteccao_ms,
    };
    memcpy(m.harm_a, d.harm_a, sizeof(m.harm_a));
    publica_medida(&m);
    diag_ciclo_fim(DIAG_TEMPO_ACQ_QUADRO, t0);
}

/* Le tudo o que o DMA ja entregou e processa cada quadro completo */
static void consome_adc(int64_t agora_ms)
{
    conta_pool_ovf();
    for (;;) {
        uint32_t n_bytes = 0;
        esp_err_t err = adc_continuous_read(s_adc, s_bruto, sizeof(s_bruto), &n_bytes, 0);
        if (err == ESP_ERR_TIMEOUT) {
            return;   /* nada mais pronto */
        }
        uint32_t n = 0;
        if (err != ESP_OK ||
            adc_continuous_parse_data(s_adc, s_bruto, n_bytes, s_amostras, &n) != ESP_OK) {
            diag_conta(DIAG_C_ADC_LEITURA);
            return;
        }
        for (uint32_t i = 0; i < n; i++) {
            if (!s_amostras[i].valid) {
                continue;
            }
            if (s_amostras[i].channel == s_canal_ia && s_n_ia < ACQ_AMOSTRAS_QUADRO) {
                s_ia_mv[s_n_ia++] = bruto_para_mv(s_amostras[i].raw_data);
            } else if (s_amostras[i].channel == s_canal_ref && s_n_ref < ACQ_AMOSTRAS_QUADRO) {
                s_ref_mv[s_n_ref++] = bruto_para_mv(s_amostras[i].raw_data);
            } else {
                /* um canal encheu antes do outro: quadro dessincronizado, recomeca */
                diag_conta(DIAG_C_ADC_DESSINCRONIA);
                s_n_ia = 0;
                s_n_ref = 0;
                continue;
            }
            if (s_n_ia == ACQ_AMOSTRAS_QUADRO && s_n_ref == ACQ_AMOSTRAS_QUADRO) {
                processa_quadro(agora_ms);
                s_n_ia = 0;
                s_n_ref = 0;
            }
        }
    }
}

void acq_task(void *arg)
{
    (void)arg;
    const mu_param_t *p = mu_config_param();
    fsm_init(&s_fsm, p->habilitado, diag_log_transicao, NULL);
    det_param_t dp = detector_param_padrao(p->limiar_delta_i);
    ciclo_init(&s_ciclo, &s_fsm, &dp);
    s_param_aplicado = p;
    atomic_store(&s_tarefa, xTaskGetCurrentTaskHandle());
    s_tarefa_isr = xTaskGetCurrentTaskHandle();

    for (;;) {
        uint32_t bits = 0;
        (void)xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(ACQ_ESPERA_MAX_MS));
        diag_heartbeat(DIAG_T_ACQ);
        int64_t agora_ms = esp_timer_get_time() / 1000;
        if (diag_teste_trava(DIAG_T_ACQ, agora_ms)) {
            diag_trava_para_sempre();   /* teste T7 (menu, desligado por padrao) */
        }

        /* Eventos (rede, comandos) em ordem de chegada, antes do quadro */
        evento_t ev;
        while (xQueueReceive(s_fila_eventos, &ev, 0) == pdTRUE) {
            processa_evento(ev, agora_ms);
        }

        if ((bits & ACQ_BIT_QUADRO) == 0u) {
            continue;
        }
        if (s_sintetica) {
            gera_quadro_sintetico();
            processa_quadro(agora_ms);
        } else {
            consome_adc(agora_ms);
        }
    }
}
