/*
 * fsm.h - maquina de estados da MU (CLAUDE.md, secao 5).
 * C puro. As tarefas geram eventos; so fsm_processa muda o estado.
 *
 * Condicoes que chegam a qualquer momento (link, habilitado, referencia pronta)
 * sao guardadas como flags e avaliadas nos estados em que a tabela decide:
 *   E1: referencia pronta e link ok -> E3; referencia pronta e sem link -> E2
 *   E4: link caiu -> E2; habilitado = 0 -> E9; senao -> E5
 */
#ifndef FSM_H
#define FSM_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    E1_INICIALIZACAO = 0,
    E2_ERRO_REDE,
    E3_CONEXOES_TCP,
    E4_MEDIDAS,
    E5_AVALIA_EVENTO,
    E6_NORMAL,
    E7_TRANSITORIO,
    E8_EVENTO,
    E9_DESABILITADO,
    E10_ENVIO,
    FSM_N_ESTADOS
} estado_t;

typedef enum {
    EV_REFERENCIA_OK = 0,    /* acq: 3 s de referencia (E1) */
    EV_LINK_OK,              /* Wi-Fi com IP */
    EV_LINK_CAIU,            /* Wi-Fi caiu */
    EV_CONEXOES_ABERTAS,     /* conn_manager: servidor 5100 e clientes iniciados (E3 -> E4) */
    EV_QUADRO_PROCESSADO,    /* acq: quadro consumido (E4 decide) */
    EV_HABILITADO,           /* 100/11 habilitado = 1 */
    EV_DESABILITADO,         /* 100/11 habilitado = 0 */
    EV_DELTA_NORMAL,         /* detector: E5 -> E6 */
    EV_DELTA_ACIMA,          /* detector: E5 -> E7 (registra tsDeteccao) */
    EV_DELTA_CONFIRMADO,     /* detector: E5/E7 -> E8, apos N quadros */
    EV_ESTABILIZOU,          /* detector: E7 -> E6, dI < 0,9 L */
    EV_M_ESTAVEIS,           /* detector: E8 -> E6, M quadros estaveis */
    EV_RECONHECIDO,          /* 100/10 comando = 0: E8 -> E6 */
    EV_TIMEOUT_EVENTO,       /* 2 s em evento: E8 -> E6 */
    EV_PACOTE_PRONTO,        /* E6/E7/E8 -> E10 */
    EV_ENVIO_CONCLUIDO,      /* E10 -> E4 */
    FSM_N_EVENTOS
} evento_t;

/* Registro de uma transicao (vai para o log) */
typedef struct {
    int64_t  t_ms;
    estado_t anterior;
    evento_t evento;
    estado_t novo;
} transicao_t;

/* Callback de log; quem chama decide como registrar (sem printf no Core 1) */
typedef void (*fsm_log_fn)(const transicao_t *t, void *ctx);

typedef struct {
    estado_t   estado;
    bool       link_ok;
    bool       referencia_ok;
    bool       habilitado;
    fsm_log_fn log;
    void      *log_ctx;
} fsm_t;

/* Comeca em E1, sem link e sem referencia; 'habilitado' vem dos parametros (NVS) */
void fsm_init(fsm_t *f, bool habilitado, fsm_log_fn log, void *log_ctx);

/*
 * Unica funcao de transicao. Retorna o novo estado (igual ao atual se o evento
 * nao causa transicao). Cada transicao chama o callback de log.
 */
estado_t fsm_processa(fsm_t *f, evento_t ev, int64_t agora_ms);

const char *fsm_estado_nome(estado_t e);
const char *fsm_evento_nome(evento_t ev);

/*
 * true para as transicoes do ciclo por quadro (E4 -> E5 -> E6/E7/E8 -> E10 -> E4).
 * O log as resume em contagens por segundo; as demais saem uma a uma.
 */
bool fsm_transicao_ciclica(const transicao_t *t);

#ifdef __cplusplus
}
#endif

#endif /* FSM_H */
