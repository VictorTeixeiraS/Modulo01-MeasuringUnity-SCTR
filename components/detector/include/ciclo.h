/*
 * ciclo.h - um quadro pela maquina de estados (C puro, testado em test_host/).
 *
 * A acq_task (F5) chama ciclo_quadro uma vez por quadro do DMA. Sequencia:
 *   1. detector sempre roda (mantem I_ref mesmo em E2/E9: "medicao continua");
 *   2. QUADRO_PROCESSADO: E4 -> E5 (ou E2 se o link caiu, E9 se desabilitado);
 *   3. em E5, os eventos do detector (det_eventos_fsm) levam a E6, E7 ou E8;
 *   4. PACOTE_PRONTO: E6/E7/E8 -> E10 (a medida e publicada para o tx_scheduler);
 *   5. ENVIO_CONCLUIDO: E10 -> E4, pronto para o proximo quadro.
 * O 100/10 com comando 0 passa pelo detector (ciclo_reconhece) e sai como
 * RECONHECIDO a partir de E8 no proximo quadro; assim nao se perde quando a
 * maquina nao esta em E8 no instante em que o comando chega.
 */
#ifndef CICLO_H
#define CICLO_H

#include <stdbool.h>
#include <stdint.h>

#include "detector.h"
#include "fsm.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    fsm_t      *fsm;
    detector_t  det;
    det_param_t param;
    bool        reconhecer;      /* 100/10 comando 0 pendente */
} ciclo_t;

typedef struct {
    estado_t        estado;          /* estado no fim do quadro (E4 se o ciclo fechou) */
    bool            publicar;        /* passou por E10: publicar a medida */
    bool            modo_evento;     /* pacote do quadro: false = 99/1, true = 99/2 */
    bool            inicio_evento;   /* primeiro quadro do transitorio (DBG_MEAS, tsDeteccao) */
    int64_t         ts_deteccao_ms;  /* valido se modo_evento */
    det_resultado_t det;
} ciclo_saida_t;

void ciclo_init(ciclo_t *c, fsm_t *fsm, const det_param_t *param);

/* Parametros novos (100/11), aplicados a partir do proximo quadro */
void ciclo_param(ciclo_t *c, const det_param_t *param);

/* 100/10 com comando 0 */
void ciclo_reconhece(ciclo_t *c);

/*
 * Processa um quadro. valido = janela de 1 ciclo cheia (dsp_saida_t.valido);
 * sem janela cheia nao ha RMS: nada muda na maquina nem no detector.
 */
void ciclo_quadro(ciclo_t *c, bool valido, float i_rms, int64_t agora_ms, ciclo_saida_t *out);

#ifdef __cplusplus
}
#endif

#endif /* CICLO_H */
