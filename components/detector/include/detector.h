/*
 * detector.h - detector de degraus de corrente (CLAUDE.md, secao 4).
 * C puro. Compara o RMS com uma referencia lenta, nunca quadro com quadro.
 *
 *   dI = |I_RMS - I_ref|;  I_ref += alfa (I_RMS - I_ref) so em modo normal
 *   Normal      -> Transitorio: dI > L em 1 quadro (registra tsDeteccao)
 *   Transitorio -> Evento:      dI > L em mais N quadros
 *   Transitorio -> Normal:      dI < 0,9 L
 *   Evento      -> Normal:      dI < 0,9 L por M quadros seguidos, ou 100/10 com
 *                               comando 0, ou 2 s em evento; ao voltar, I_ref = I_RMS
 *
 * Decisoes (CLAUDE.md, secao 4; batem com avalia_evento do relatorio):
 *   - Transitorio: os N quadros acima de L nao precisam ser seguidos; um quadro na
 *     faixa de histerese (0,9 L <= dI <= L) nao conta nem cancela.
 *   - Evento: qualquer quadro com dI >= 0,9 L zera a contagem dos M quadros.
 */
#ifndef DETECTOR_H
#define DETECTOR_H

#include <stdbool.h>
#include <stdint.h>

#include "fsm.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DET_ALFA_PADRAO        (1.0f / 128.0f)
#define DET_LIMIAR_PADRAO_A    6.0f
#define DET_HISTERESE          0.9f     /* saida quando dI < 0,9 L */
#define DET_N_CONFIRMA         4        /* quadros extras acima de L para confirmar */
#define DET_M_ESTAVEIS         8        /* quadros seguidos abaixo de 0,9 L para sair */
#define DET_TIMEOUT_EVENTO_MS  2000

typedef enum {
    DET_MODO_NORMAL = 0,
    DET_MODO_TRANSITORIO,
    DET_MODO_EVENTO
} det_modo_t;

/* Por que o modo mudou (ou nao) neste quadro */
typedef enum {
    DET_MOTIVO_NENHUM = 0,      /* modo continua */
    DET_MOTIVO_ACIMA,           /* normal -> transitorio */
    DET_MOTIVO_CONFIRMADO,      /* transitorio -> evento */
    DET_MOTIVO_ESTABILIZOU,     /* transitorio -> normal */
    DET_MOTIVO_M_ESTAVEIS,      /* evento -> normal (M quadros) */
    DET_MOTIVO_TIMEOUT,         /* evento -> normal (2 s) */
    DET_MOTIVO_RECONHECIDO      /* evento -> normal (100/10 comando 0) */
} det_motivo_t;

typedef struct {
    float limiar_a;       /* L = limiarDeltaI (A) */
    float alfa;
    int   n_confirma;
    int   m_estaveis;
    int   timeout_ms;
} det_param_t;

typedef struct {
    det_modo_t modo;
    float      i_ref;               /* A */
    int        cont_acima;          /* quadros acima de L desde o transitorio */
    int        cont_estavel;        /* quadros seguidos abaixo de 0,9 L em evento */
    int64_t    ts_deteccao_ms;      /* quadro que entrou em transitorio */
    int64_t    ts_inicio_evento_ms;
    bool       iniciado;            /* I_ref ja recebeu o primeiro RMS valido */
} detector_t;

typedef struct {
    det_modo_t   anterior;
    det_modo_t   novo;
    det_motivo_t motivo;
    float        delta_a;           /* dI deste quadro (A) */
    int64_t      ts_deteccao_ms;    /* valido em transitorio e evento */
} det_resultado_t;

/* Parametros do CLAUDE.md com o limiar dado (A) */
det_param_t detector_param_padrao(float limiar_a);

/* I_ref so e fixado no primeiro RMS valido (avalia_evento) */
void detector_init(detector_t *d);

/*
 * Aplica o detector ao RMS de um quadro (Codigo 2 do relatorio).
 * reconhecer: 100/10 com comando 0 chegou desde o quadro anterior (so tem efeito em evento).
 */
det_resultado_t avalia_evento(detector_t *d, const det_param_t *p, float i_rms, bool reconhecer,
                              int64_t agora_ms);

/*
 * Traduz o resultado para os eventos da maquina de estados, a partir de E5, sem
 * mudar a tabela da secao 5. Retorna quantos eventos (1 ou 2) foram escritos:
 *   normal -> normal            DELTA_NORMAL                  (E5 -> E6)
 *   normal -> transitorio       DELTA_ACIMA                   (E5 -> E7)
 *   transitorio -> transitorio  DELTA_ACIMA                   (E5 -> E7)
 *   transitorio -> evento       DELTA_ACIMA, DELTA_CONFIRMADO (E5 -> E7 -> E8)
 *   transitorio -> normal       DELTA_ACIMA, ESTABILIZOU      (E5 -> E7 -> E6)
 *   evento -> evento            DELTA_CONFIRMADO              (E5 -> E8)
 *   evento -> normal            DELTA_CONFIRMADO, M_ESTAVEIS | TIMEOUT_EVENTO | RECONHECIDO
 */
int det_eventos_fsm(const det_resultado_t *r, evento_t ev[2]);

const char *det_modo_nome(det_modo_t m);

#ifdef __cplusplus
}
#endif

#endif /* DETECTOR_H */
