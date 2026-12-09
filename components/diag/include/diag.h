/*
 * diag.h - GPIOs de medicao, supervisor (watchdog), log de transicoes e contadores.
 */
#ifndef DIAG_H
#define DIAG_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "sdkconfig.h"
#include "esp_timer.h"
#include "fsm.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DIAG_GPIO_MEAS   26   /* sobe em tsDeteccao, desce antes do send() do 1o 99/2 na 5200 */
#define DIAG_GPIO_FRAME  27   /* alterna a cada quadro do DMA */

/* Tarefas supervisionadas */
typedef enum {
    DIAG_T_ACQ = 0,
    DIAG_T_TX_SCHEDULER,
    DIAG_T_NET_TX,
    DIAG_T_CONN_MANAGER,
    DIAG_T_CMD_SERVER,
    DIAG_N_TAREFAS
} diag_tarefa_t;

/* Contadores de anomalias (incremento atomico de qualquer tarefa/nucleo) */
typedef enum {
    DIAG_C_EVENTOS_PERDIDOS = 0,   /* fila de eventos da maquina cheia */
    DIAG_C_LOG_PERDIDO,            /* fila de log de transicoes cheia */
    DIAG_C_ENTRADA_TX_CHEIA,       /* fila de entrada da net_tx_task cheia */
    DIAG_C_SEM_RELOGIO,            /* pedido descartado antes do SNTP */
    DIAG_C_MONTAGEM_FALHOU,        /* proto_monta_* recusou o pacote */
    DIAG_C_ADC_LEITURA,            /* adc_continuous_read/parse com erro */
    DIAG_C_ADC_POOL_OVF,           /* pool do driver do ADC cheio: quadros perdidos */
    DIAG_C_ADC_DESSINCRONIA,       /* canais IA e VREF com contagens diferentes num quadro */
    DIAG_C_REFERENCIA_FORA,        /* VREF fora de 1,4..1,9 V (quadros) */
    DIAG_C_ENVIO_ADIADO_HEAP,      /* heap < 40 KB: envio para 5300/5400 parou (vezes) */
    DIAG_C_ENVIO_ADIADO_5200,      /* heap < 24 KB: envio para a 5200 tambem parou (vezes) */
    DIAG_C_SINT_ALTERADO,          /* gerador sintetico reconfigurado pela serial */
    DIAG_N_CONTADORES
} diag_contador_t;

esp_err_t diag_init(void);

/*
 * GPIO 26 (DBG_MEAS) e registro do teste T2 (docs/bancada_t2.md):
 *  - diag_meas_sobe: acq_task, no quadro em que o detector registra tsDeteccao
 *    (E5 -> E7). Sobe o GPIO, marca o instante (esp_timer) e numera o evento.
 *  - diag_meas_desce: net_tx_task, imediatamente antes do send() do lote da 5200
 *    que contem o primeiro 99/2 do evento. Desce o GPIO e registra o tempo
 *    deteccao -> send() em us, com o tsDeteccao (epoch ms) do pacote.
 *  - diag_meas_sem_envio: o primeiro 99/2 nao saiu na 5200 (desconectada).
 * Nada bloqueia: os registros vao para uma fila e o supervisor os escreve no log.
 */
void diag_meas_sobe(void);
void diag_meas_desce(int64_t ts_deteccao_epoch_ms);
void diag_meas_sem_envio(void);
void diag_frame_alterna(void);

/*
 * Transicoes de evento (E5->E7, E7->E8, E7->E6, E8->E6), uma a uma no log, com o
 * instante (esp_timer, us), o dI e a corrente do quadro. Chamada pela acq_task
 * quando o modo do detector muda; seguro no Core 1. As transicoes do ciclo por
 * quadro continuam agregadas (diag_log_transicao).
 */
void diag_t2_transicao(estado_t anterior, evento_t evento, estado_t novo, float delta_a, float i_a,
                       float i_ref_a);

/* Chamada por cada tarefa a cada iteracao do seu laco (atomico, nao bloqueia) */
void diag_heartbeat(diag_tarefa_t t);

void diag_conta(diag_contador_t c);

/*
 * Registra uma transicao (usar como fsm_log_fn; nao bloqueia, seguro no Core 1).
 * Transicoes do ciclo por quadro viram contagens por par (anterior, novo),
 * resumidas a cada 10 s; as demais vao uma a uma para o log.
 */
void diag_log_transicao(const transicao_t *t, void *ctx);

/*
 * Tempo de execucao por ciclo de cada tarefa (para a analise de escalonabilidade, F7).
 * Uso:  int64_t t0 = diag_ciclo_inicio();  ...trabalho do ciclo...  diag_ciclo_fim(DIAG_TEMPO_X, t0);
 * O inicio e marcado depois que a tarefa acorda (fora da espera) e o fim antes de
 * voltar a esperar: o valor e o tempo de resposta do ciclo, incluindo preempcoes.
 * Contadores atomicos de 32 bits (sem lock): seguro no Core 1 e em qualquer tarefa.
 * O supervisor registra a cada 10 s: ciclos, media, maximo da janela e desde o boot.
 */
typedef enum {
    DIAG_TEMPO_ACQ_QUADRO = 0,   /* acq_task: um quadro (dsp + ciclo + publicacao) */
    DIAG_TEMPO_TX_SCHEDULER,     /* tx_scheduler: um tick de 1 ms */
    DIAG_TEMPO_NET_TX,           /* net_tx_task: distribuir a entrada e enviar */
    DIAG_TEMPO_CONN_MANAGER,     /* conn_manager: um periodo de 100 ms */
    DIAG_TEMPO_CMD_SERVER,       /* cmd_server: um retorno do select */
    DIAG_TEMPO_SUPERVISOR,       /* supervisor: um periodo de 1 s */
    DIAG_N_TEMPOS
} diag_tempo_t;

static inline int64_t diag_ciclo_inicio(void)
{
    return esp_timer_get_time();
}

void diag_ciclo_fim(diag_tempo_t t, int64_t inicio_us);

/*
 * Testes de robustez da F7 (menu "Testes de robustez (F7)", desligados por padrao).
 * diag_teste_trava(t, agora_ms) diz se a tarefa t deve travar agora (MU_TESTE_TRAVA_*,
 * depois de MU_TESTE_TRAVA_APOS_MS). Com as duas opcoes ligadas, os testes rodam em
 * sequencia entre reinicios: acq_task, depois net_tx_task, depois o relatorio.
 * A tarefa que trava chama diag_trava_para_sempre(): fica bloqueada sem heartbeat;
 * o supervisor detecta, registra a tarefa (memoria que sobrevive ao reset) e deixa
 * o watchdog reiniciar a placa. No boot seguinte, diag_init registra a causa.
 */
#if CONFIG_MU_TESTE_TRAVA_ACQ || CONFIG_MU_TESTE_TRAVA_NET_TX
bool diag_teste_trava(diag_tarefa_t t, int64_t agora_ms);
#else
static inline bool diag_teste_trava(diag_tarefa_t t, int64_t agora_ms)
{
    (void)t;
    (void)agora_ms;
    return false;
}
#endif
void diag_trava_para_sempre(void);

/* Tarefa supervisor (Core 0, prioridade baixa, periodo 1 s) */
void supervisor(void *arg);

#ifdef __cplusplus
}
#endif

#endif /* DIAG_H */
