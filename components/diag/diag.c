/*
 * diag.c - GPIOs de depuracao, heartbeat das tarefas, log de transicoes e supervisor.
 * TODO(F7): estatisticas (pilha minima, uso de CPU, tempo maximo de ciclo).
 */
#include "diag.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "diag";

#define DIAG_FILA_LOG        32
#define DIAG_FILA_T2         32
#define DIAG_PERIODO_MS      1000
#define DIAG_HEAP_A_CADA     10     /* periodos entre registros do heap, tempos e CPU (10 s) */
#define DIAG_MAX_TAREFAS_SO  40     /* tarefas do sistema na tabela de uso de CPU */

static atomic_uint   s_batidas[DIAG_N_TAREFAS];
static unsigned      s_ultima[DIAG_N_TAREFAS];
static atomic_uint   s_contador[DIAG_N_CONTADORES];
static unsigned      s_contador_logado[DIAG_N_CONTADORES];
static atomic_uint   s_ciclo[FSM_N_ESTADOS][FSM_N_ESTADOS];   /* contagem por (anterior, novo) */
static atomic_bool   s_frame_nivel;

/* Tempos de ciclo por tarefa (janela de 10 s e maximo desde o boot) */
typedef struct {
    atomic_uint n;
    atomic_uint soma_us;
    atomic_uint max_us;
    atomic_uint max_boot_us;
} diag_tempo_reg_t;
static diag_tempo_reg_t s_tempo[DIAG_N_TEMPOS];

static const char *const NOMES_TEMPO[DIAG_N_TEMPOS] = {
    [DIAG_TEMPO_ACQ_QUADRO]   = "acq_task (quadro)",
    [DIAG_TEMPO_TX_SCHEDULER] = "tx_scheduler",
    [DIAG_TEMPO_NET_TX]       = "net_tx_task",
    [DIAG_TEMPO_CONN_MANAGER] = "conn_manager",
    [DIAG_TEMPO_CMD_SERVER]   = "cmd_server",
    [DIAG_TEMPO_SUPERVISOR]   = "supervisor",
};
static QueueHandle_t s_fila_log;

/* Registro do teste T2 (docs/bancada_t2.md): transicoes de evento e deteccao -> send() */
typedef enum { T2_TRANSICAO = 0, T2_ENVIO, T2_SEM_ENVIO } t2_tipo_t;
typedef struct {
    uint8_t  tipo;
    uint8_t  anterior;
    uint8_t  evento;
    uint8_t  novo;
    uint32_t ev;          /* numero do evento desde o boot */
    int64_t  t_us;        /* esp_timer */
    float    delta_a;
    float    i_a;
    float    i_ref_a;
    int64_t  ts_det;      /* tsDeteccao (epoch ms) do primeiro 99/2 */
    uint32_t dt_us;       /* deteccao -> send() */
} t2_reg_t;
static QueueHandle_t s_fila_t2;
static atomic_uint   s_t2_ev;          /* numero do evento em curso (0 = nenhum ainda) */
static atomic_uint   s_meas_t0_us;     /* instante da subida do GPIO 26 (32 bits baixos) */
static atomic_bool   s_meas_ativo;     /* GPIO 26 em nivel alto, esperando o send() */

static const char *const NOMES_TAREFA[DIAG_N_TAREFAS] = {
    [DIAG_T_ACQ]          = "acq_task",
    [DIAG_T_TX_SCHEDULER] = "tx_scheduler",
    [DIAG_T_NET_TX]       = "net_tx_task",
    [DIAG_T_CONN_MANAGER] = "conn_manager",
    [DIAG_T_CMD_SERVER]   = "cmd_server",
};

static const char *const NOMES_CONTADOR[DIAG_N_CONTADORES] = {
    [DIAG_C_EVENTOS_PERDIDOS]  = "eventos da maquina perdidos (fila cheia)",
    [DIAG_C_LOG_PERDIDO]       = "transicoes sem log (fila de log cheia)",
    [DIAG_C_ENTRADA_TX_CHEIA]  = "pacotes perdidos na entrada da net_tx_task",
    [DIAG_C_SEM_RELOGIO]       = "pacotes descartados antes do SNTP",
    [DIAG_C_MONTAGEM_FALHOU]   = "pacotes recusados na montagem (proto)",
    [DIAG_C_ADC_LEITURA]       = "erros de leitura do ADC",
    [DIAG_C_ADC_POOL_OVF]      = "quadros do ADC perdidos (overflow do pool do DMA)",
    [DIAG_C_ADC_DESSINCRONIA]  = "quadros do ADC descartados (canais dessincronizados)",
    [DIAG_C_REFERENCIA_FORA]   = "quadros com VREF fora de 1,4..1,9 V",
    [DIAG_C_ENVIO_ADIADO_HEAP] = "envio para 5300/5400 suspenso: heap abaixo de 40 KB (vezes)",
    [DIAG_C_ENVIO_ADIADO_5200] = "envio para a 5200 suspenso: heap abaixo de 24 KB (vezes)",
    [DIAG_C_SINT_ALTERADO]     = "gerador sintetico reconfigurado pela serial (vezes)",
};

/* ---------- causa do reset e tarefa parada (sobrevive ao reset por watchdog) ---------- */

#define DIAG_RTC_MAGICO  0x4D55F7A1u
#define DIAG_NOME_MAX    16

typedef struct {
    uint32_t magico;
    uint32_t etapa;                    /* proximo teste de trava (F7) */
    uint32_t resets_watchdog;          /* desde o ultimo power-on */
    char     tarefa[DIAG_NOME_MAX];    /* tarefa sem heartbeat antes do reset */
} diag_rtc_t;

static RTC_NOINIT_ATTR diag_rtc_t s_rtc;
static int  s_trava_alvo = -1;         /* diag_tarefa_t que trava neste boot, ou -1 */

static const char *nome_reset(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:  return "POWERON (energia ou botao EN)";
    case ESP_RST_SW:       return "SW (esp_restart)";
    case ESP_RST_PANIC:    return "PANIC (excecao ou abort)";
    case ESP_RST_INT_WDT:  return "INT_WDT (watchdog de interrupcao)";
    case ESP_RST_TASK_WDT: return "TASK_WDT (watchdog de tarefa)";
    case ESP_RST_WDT:      return "WDT (outro watchdog)";
    case ESP_RST_BROWNOUT: return "BROWNOUT (queda de tensao)";
    case ESP_RST_DEEPSLEEP:return "DEEPSLEEP";
    default:               return "outra";
    }
}

#if CONFIG_MU_TESTE_TRAVA_ACQ || CONFIG_MU_TESTE_TRAVA_NET_TX
/* Sequencia de testes de trava habilitados no menu */
static int testes_de_trava(diag_tarefa_t lista[2])
{
    int n = 0;
#if CONFIG_MU_TESTE_TRAVA_ACQ
    lista[n++] = DIAG_T_ACQ;
#endif
#if CONFIG_MU_TESTE_TRAVA_NET_TX
    lista[n++] = DIAG_T_NET_TX;
#endif
    (void)lista;
    return n;
}
#endif

static void registra_boot(void)
{
    esp_reset_reason_t r = esp_reset_reason();
    if (s_rtc.magico != DIAG_RTC_MAGICO || r == ESP_RST_POWERON || r == ESP_RST_UNKNOWN) {
        memset(&s_rtc, 0, sizeof(s_rtc));   /* power-on: memoria RTC sem conteudo valido */
        s_rtc.magico = DIAG_RTC_MAGICO;
    }
    bool por_watchdog = r == ESP_RST_TASK_WDT || r == ESP_RST_INT_WDT || r == ESP_RST_WDT || r == ESP_RST_PANIC;
    if (por_watchdog) {
        s_rtc.resets_watchdog++;
        ESP_LOGE(TAG, "boot: causa do reset = %s (%d); %lu reinicios por watchdog/panic desde o power-on",
                 nome_reset(r), (int)r, (unsigned long)s_rtc.resets_watchdog);
    } else {
        ESP_LOGI(TAG, "boot: causa do reset = %s (%d)", nome_reset(r), (int)r);
    }
    if (s_rtc.tarefa[0] != '\0') {
        s_rtc.tarefa[DIAG_NOME_MAX - 1] = '\0';
        ESP_LOGE(TAG, "boot: antes do reset o supervisor detectou a tarefa parada: %s", s_rtc.tarefa);
        s_rtc.tarefa[0] = '\0';
        s_rtc.etapa++;   /* o teste anterior terminou: passa para o proximo */
    }

#if CONFIG_MU_TESTE_TRAVA_ACQ || CONFIG_MU_TESTE_TRAVA_NET_TX
    /* So compila com algum teste T7 ligado (MU_TESTE_TRAVA_APOS_MS so existe entao) */
    diag_tarefa_t lista[2];
    int n = testes_de_trava(lista);
    if (s_rtc.etapa < (uint32_t)n) {
        s_trava_alvo = (int)lista[s_rtc.etapa];
        ESP_LOGW(TAG, "TESTE T7 (%lu de %d): %s vai travar de proposito %d ms depois do boot",
                 (unsigned long)s_rtc.etapa + 1, n, NOMES_TAREFA[s_trava_alvo], CONFIG_MU_TESTE_TRAVA_APOS_MS);
    } else {
        ESP_LOGW(TAG, "TESTE T7 concluido: %d trava(s) testada(s), %lu reinicio(s) por watchdog/panic",
                 n, (unsigned long)s_rtc.resets_watchdog);
    }
#endif
}

#if CONFIG_MU_TESTE_TRAVA_ACQ || CONFIG_MU_TESTE_TRAVA_NET_TX
bool diag_teste_trava(diag_tarefa_t t, int64_t agora_ms)
{
    return s_trava_alvo == (int)t && agora_ms >= CONFIG_MU_TESTE_TRAVA_APOS_MS;
}
#endif

void diag_trava_para_sempre(void)
{
    for (;;) {
        vTaskDelay(portMAX_DELAY);   /* bloqueada e sem heartbeat: o supervisor deve perceber */
    }
}

esp_err_t diag_init(void)
{
    registra_boot();

    gpio_config_t io = {
        .pin_bit_mask = (1ULL << DIAG_GPIO_MEAS) | (1ULL << DIAG_GPIO_FRAME),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io));
    gpio_set_level(DIAG_GPIO_MEAS, 0);
    gpio_set_level(DIAG_GPIO_FRAME, 0);

    s_fila_log = xQueueCreate(DIAG_FILA_LOG, sizeof(transicao_t));
    s_fila_t2 = xQueueCreate(DIAG_FILA_T2, sizeof(t2_reg_t));
    return (s_fila_log != NULL && s_fila_t2 != NULL) ? ESP_OK : ESP_ERR_NO_MEM;
}

static void t2_envia(const t2_reg_t *r)
{
    if (s_fila_t2 == NULL || xQueueSend(s_fila_t2, r, 0) != pdTRUE) {
        diag_conta(DIAG_C_LOG_PERDIDO);   /* nunca bloqueia */
    }
}

void diag_meas_sobe(void)
{
    gpio_set_level(DIAG_GPIO_MEAS, 1);
    uint32_t t0 = (uint32_t)esp_timer_get_time();   /* 32 bits: diferencas validas por 71 min */
    unsigned anterior = atomic_load(&s_t2_ev);
    atomic_store(&s_meas_t0_us, t0);
    atomic_store(&s_t2_ev, anterior + 1u);
    if (atomic_exchange(&s_meas_ativo, true)) {
        /* o primeiro 99/2 do evento anterior nunca saiu na 5200 */
        t2_reg_t r = { .tipo = T2_SEM_ENVIO, .ev = anterior };
        t2_envia(&r);
    }
}

void diag_meas_desce(int64_t ts_deteccao_epoch_ms)
{
    uint32_t agora = (uint32_t)esp_timer_get_time();
    gpio_set_level(DIAG_GPIO_MEAS, 0);
    if (!atomic_exchange(&s_meas_ativo, false)) {
        return;
    }
    t2_reg_t r = {
        .tipo = T2_ENVIO,
        .ev = atomic_load(&s_t2_ev),
        .dt_us = agora - atomic_load(&s_meas_t0_us),
        .ts_det = ts_deteccao_epoch_ms,
    };
    t2_envia(&r);
}

void diag_meas_sem_envio(void)
{
    gpio_set_level(DIAG_GPIO_MEAS, 0);
    if (atomic_exchange(&s_meas_ativo, false)) {
        t2_reg_t r = { .tipo = T2_SEM_ENVIO, .ev = atomic_load(&s_t2_ev) };
        t2_envia(&r);
    }
}

void diag_t2_transicao(estado_t anterior, evento_t evento, estado_t novo, float delta_a, float i_a,
                       float i_ref_a)
{
    t2_reg_t r = {
        .tipo = T2_TRANSICAO,
        .anterior = (uint8_t)anterior,
        .evento = (uint8_t)evento,
        .novo = (uint8_t)novo,
        .ev = atomic_load(&s_t2_ev),
        .t_us = esp_timer_get_time(),
        .delta_a = delta_a,
        .i_a = i_a,
        .i_ref_a = i_ref_a,
    };
    t2_envia(&r);
}

void diag_frame_alterna(void)
{
    bool nivel = !atomic_load(&s_frame_nivel);
    atomic_store(&s_frame_nivel, nivel);
    gpio_set_level(DIAG_GPIO_FRAME, nivel ? 1 : 0);
}

void diag_heartbeat(diag_tarefa_t t)
{
    if ((unsigned)t < DIAG_N_TAREFAS) {
        atomic_fetch_add_explicit(&s_batidas[t], 1u, memory_order_relaxed);
    }
}

void diag_conta(diag_contador_t c)
{
    if ((unsigned)c < DIAG_N_CONTADORES) {
        atomic_fetch_add_explicit(&s_contador[c], 1u, memory_order_relaxed);
    }
}

void diag_log_transicao(const transicao_t *t, void *ctx)
{
    (void)ctx;
    if (fsm_transicao_ciclica(t)) {
        atomic_fetch_add_explicit(&s_ciclo[t->anterior][t->novo], 1u, memory_order_relaxed);
        return;
    }
    /* Fila cheia: conta a perda, nunca bloqueia o Core 1 */
    if (s_fila_log == NULL || xQueueSend(s_fila_log, t, 0) != pdTRUE) {
        diag_conta(DIAG_C_LOG_PERDIDO);
    }
}

static void max_atomico(atomic_uint *m, unsigned v)
{
    unsigned atual = atomic_load_explicit(m, memory_order_relaxed);
    while (v > atual && !atomic_compare_exchange_weak_explicit(m, &atual, v, memory_order_relaxed,
                                                               memory_order_relaxed)) {
    }
}

void diag_ciclo_fim(diag_tempo_t t, int64_t inicio_us)
{
    if ((unsigned)t >= DIAG_N_TEMPOS) {
        return;
    }
    int64_t d = esp_timer_get_time() - inicio_us;
    unsigned us = (d < 0) ? 0u : (d > 0x7FFFFFFF ? 0x7FFFFFFFu : (unsigned)d);
    diag_tempo_reg_t *r = &s_tempo[t];
    atomic_fetch_add_explicit(&r->n, 1u, memory_order_relaxed);
    atomic_fetch_add_explicit(&r->soma_us, us, memory_order_relaxed);
    max_atomico(&r->max_us, us);
    max_atomico(&r->max_boot_us, us);
}

/* Uma linha por tarefa: ciclos/s, media e maximo da janela, maximo desde o boot */
static void registra_tempos(float janela_s)
{
    for (int i = 0; i < DIAG_N_TEMPOS; i++) {
        diag_tempo_reg_t *r = &s_tempo[i];
        unsigned n = atomic_exchange_explicit(&r->n, 0u, memory_order_relaxed);
        unsigned soma = atomic_exchange_explicit(&r->soma_us, 0u, memory_order_relaxed);
        unsigned max = atomic_exchange_explicit(&r->max_us, 0u, memory_order_relaxed);
        unsigned max_boot = atomic_load_explicit(&r->max_boot_us, memory_order_relaxed);
        if (n == 0u) {
            ESP_LOGW(TAG, "tempo %-18s sem ciclos na janela", NOMES_TEMPO[i]);
            continue;
        }
        ESP_LOGI(TAG, "tempo %-18s %7.1f ciclos/s  media %6u us  max %6u us  (max desde o boot %u us)",
                 NOMES_TEMPO[i], (double)((float)n / janela_s), soma / n, max, max_boot);
    }
}

/*
 * Uso de CPU por nucleo na janela: 100 % menos a fracao do tempo em que a tarefa
 * IDLE daquele nucleo rodou. Contadores de run time em us (esp_timer), deltas
 * entre duas chamadas. Tambem a fracao de cada tarefa da aplicacao.
 */
static TaskStatus_t s_so[DIAG_MAX_TAREFAS_SO];
static uint32_t     s_rt_ant[DIAG_MAX_TAREFAS_SO];   /* runtime anterior por xTaskNumber % N */
static UBaseType_t  s_num_ant[DIAG_MAX_TAREFAS_SO];
static int64_t      s_t_cpu_ant;

static uint32_t delta_runtime(const TaskStatus_t *t)
{
    unsigned k = (unsigned)(t->xTaskNumber % DIAG_MAX_TAREFAS_SO);
    uint32_t atual = (uint32_t)t->ulRunTimeCounter;
    uint32_t d = (s_num_ant[k] == t->xTaskNumber) ? atual - s_rt_ant[k] : 0u;
    s_num_ant[k] = t->xTaskNumber;
    s_rt_ant[k] = atual;
    return d;
}

static void registra_cpu(void)
{
    int64_t agora = esp_timer_get_time();
    configRUN_TIME_COUNTER_TYPE total = 0;
    UBaseType_t n = uxTaskGetSystemState(s_so, DIAG_MAX_TAREFAS_SO, &total);
    int64_t janela_us = agora - s_t_cpu_ant;
    bool primeira = s_t_cpu_ant == 0;
    s_t_cpu_ant = agora;
    if (n == 0) {
        ESP_LOGW(TAG, "uxTaskGetSystemState: mais de %d tarefas", DIAG_MAX_TAREFAS_SO);
        return;
    }
    uint32_t idle[2] = { 0, 0 };
    char linha[200];
    int pos = 0;
    for (UBaseType_t i = 0; i < n; i++) {
        uint32_t d = delta_runtime(&s_so[i]);
        const char *nome = s_so[i].pcTaskName;
        if (strncmp(nome, "IDLE", 4) == 0 && s_so[i].xCoreID >= 0 && s_so[i].xCoreID < 2) {
            idle[s_so[i].xCoreID] += d;
        } else if (!primeira && janela_us > 0 && pos < (int)sizeof(linha) - 32 &&
                   (strcmp(nome, "acq_task") == 0 || strcmp(nome, "tx_scheduler") == 0 ||
                    strcmp(nome, "net_tx_task") == 0 || strcmp(nome, "conn_manager") == 0 ||
                    strcmp(nome, "cmd_server") == 0 || strcmp(nome, "tiT") == 0 ||
                    strcmp(nome, "wifi") == 0)) {
            int r = snprintf(linha + pos, sizeof(linha) - (size_t)pos, " %s=%.1f%%", nome,
                             100.0 * (double)d / (double)janela_us);
            pos += (r > 0) ? r : 0;
        }
    }
    if (primeira || janela_us <= 0) {
        return;   /* primeira chamada so registra a base */
    }
    for (int c = 0; c < 2; c++) {
        double uso = 100.0 - 100.0 * (double)idle[c] / (double)janela_us;
        ESP_LOGI(TAG, "CPU nucleo %d: %.1f %% ocupado (janela de %.1f s)", c, uso < 0.0 ? 0.0 : uso,
                 (double)janela_us / 1e6);
    }
    if (pos > 0) {
        ESP_LOGI(TAG, "CPU por tarefa:%s", linha);
    }
}

/* Tabela do FreeRTOS (acumulada desde o boot), como pedido para a F7 */
static void registra_run_time_stats(void)
{
    static char tabela[2048];
    vTaskGetRunTimeStats(tabela);
    ESP_LOGI(TAG, "vTaskGetRunTimeStats (tarefa, tempo em us, %% desde o boot):\n%s", tabela);
}

/* Tamanho do prefixo "E5" de "E5_AVALIA_EVENTO" */
static int prefixo_estado(const char *nome)
{
    int n = 0;
    while (nome[n] != '\0' && nome[n] != '_') {
        n++;
    }
    return n;
}

static void esvazia_log(void)
{
    transicao_t t;
    while (xQueueReceive(s_fila_log, &t, 0) == pdTRUE) {
        ESP_LOGI(TAG, "FSM t=%lld %s --%s--> %s", (long long)t.t_ms,
                 fsm_estado_nome(t.anterior), fsm_evento_nome(t.evento), fsm_estado_nome(t.novo));
    }
    /* Formato lido por tools/bancada_t2.py: nao mudar sem atualizar o script */
    t2_reg_t r;
    while (xQueueReceive(s_fila_t2, &r, 0) == pdTRUE) {
        if (r.tipo == T2_TRANSICAO) {
            const char *a = fsm_estado_nome((estado_t)r.anterior);
            const char *b = fsm_estado_nome((estado_t)r.novo);
            ESP_LOGI(TAG, "T2 ev=%lu t_us=%lld %.*s->%.*s %s dI=%.2f A I=%.2f A Iref=%.2f A",
                     (unsigned long)r.ev, (long long)r.t_us, prefixo_estado(a), a, prefixo_estado(b), b,
                     fsm_evento_nome((evento_t)r.evento), (double)r.delta_a, (double)r.i_a,
                     (double)r.i_ref_a);
        } else if (r.tipo == T2_ENVIO) {
            ESP_LOGI(TAG, "T2 ev=%lu deteccao->send=%lu us (primeiro 99/2 na 5200, tsDeteccao=%lld)",
                     (unsigned long)r.ev, (unsigned long)r.dt_us, (long long)r.ts_det);
        } else {
            ESP_LOGW(TAG, "T2 ev=%lu sem envio do primeiro 99/2 na 5200", (unsigned long)r.ev);
        }
    }
}

/* Uma linha a cada 10 s com as transicoes ciclicas do periodo */
static void resume_ciclo(void)
{
    char linha[256];
    int n = 0;
    for (int a = 0; a < FSM_N_ESTADOS; a++) {
        for (int b = 0; b < FSM_N_ESTADOS; b++) {
            unsigned c = atomic_exchange_explicit(&s_ciclo[a][b], 0u, memory_order_relaxed);
            if (c == 0u || n >= (int)sizeof(linha) - 1) {
                continue;
            }
            /* "E4>E5:10" usando so o prefixo do nome (E4, E10...) */
            const char *na = fsm_estado_nome((estado_t)a);
            const char *nb = fsm_estado_nome((estado_t)b);
            int la = 0;
            int lb = 0;
            while (na[la] != '\0' && na[la] != '_') { la++; }
            while (nb[lb] != '\0' && nb[lb] != '_') { lb++; }
            int r = snprintf(linha + n, sizeof(linha) - (size_t)n, " %.*s>%.*s:%u", la, na, lb, nb, c);
            if (r > 0) {
                n += r;
            }
        }
    }
    if (n > 0) {
        ESP_LOGI(TAG, "FSM ciclo (10 s):%s", linha);
    }
}

static void verifica_contadores(void)
{
    for (int i = 0; i < DIAG_N_CONTADORES; i++) {
        unsigned v = atomic_load_explicit(&s_contador[i], memory_order_relaxed);
        if (v != s_contador_logado[i]) {
            ESP_LOGW(TAG, "%s: +%u em 10 s (%u no total)", NOMES_CONTADOR[i], v - s_contador_logado[i], v);
            s_contador_logado[i] = v;
        }
    }
}

void supervisor(void *arg)
{
    (void)arg;
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));

    TickType_t ultimo = xTaskGetTickCount();
    unsigned n_periodo = 0;
    registra_cpu();   /* base da primeira janela */
    for (;;) {
        vTaskDelayUntil(&ultimo, pdMS_TO_TICKS(DIAG_PERIODO_MS));
        int64_t t0 = diag_ciclo_inicio();
        esvazia_log();
        if (++n_periodo % DIAG_HEAP_A_CADA == 0u) {
            /* Resumos a cada 10 s: o que muda todo quadro nao inunda o log */
            resume_ciclo();
            verifica_contadores();
            /* Custo em RAM dos buffers de rede (F3): livre agora, minimo desde o boot, maior bloco */
            ESP_LOGI(TAG, "heap: livre=%u minimo=%u maior_bloco=%u bytes",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned)esp_get_minimum_free_heap_size(),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
            registra_tempos((float)(DIAG_HEAP_A_CADA * DIAG_PERIODO_MS) / 1000.0f);
            registra_cpu();
            registra_run_time_stats();
        }

        bool todas_vivas = true;
        for (int i = 0; i < DIAG_N_TAREFAS; i++) {
            unsigned b = atomic_load_explicit(&s_batidas[i], memory_order_relaxed);
            if (b == s_ultima[i]) {
                ESP_LOGE(TAG, "tarefa %s sem heartbeat%s: o watchdog vai reiniciar a placa", NOMES_TAREFA[i],
                         (s_trava_alvo == i) ? " (trava de teste T7)" : "");
                if (s_rtc.tarefa[0] == '\0') {
                    /* primeira tarefa parada: guardada para o log do proximo boot */
                    size_t n = strnlen(NOMES_TAREFA[i], DIAG_NOME_MAX - 1);
                    memcpy(s_rtc.tarefa, NOMES_TAREFA[i], n);
                    s_rtc.tarefa[n] = '\0';
                }
                todas_vivas = false;
            }
            s_ultima[i] = b;
        }

        /* So alimenta o watchdog se todas as tarefas estao vivas */
        if (todas_vivas) {
            esp_task_wdt_reset();
        }
        diag_ciclo_fim(DIAG_TEMPO_SUPERVISOR, t0);
    }
}
