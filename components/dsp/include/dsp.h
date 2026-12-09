/*
 * dsp.h - decimacao, remocao do offset, RMS de 1 ciclo e harmonicas por Goertzel.
 * C puro: sem includes do ESP-IDF ou do FreeRTOS. Testado em test_host/test_dsp.c.
 *
 * Cadeia por quadro (CLAUDE.md, secao 3):
 *   40 amostras brutas por canal (mV, 19.200 Hz)
 *     -> media de 4 (4.800 Hz): 10 pontos por canal
 *     -> ia - referencia: media do GPIO 35 no quadro, suavizada por EMA lenta
 *        (DSP_ALFA_REF); antes era subtraida amostra por amostra (CLAUDE.md, 12.12)
 *     -> corrente no primario: (mV / 33 ohm) x 2000
 *     -> janela circular de 80 pontos (1 ciclo de 60 Hz)
 *     -> RMS e harmonicas k = 1..4; calibracao I = ganho x RMS + offset
 */
#ifndef DSP_H
#define DSP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DSP_FS_BRUTA_HZ       19200.0f
#define DSP_FATOR_DECIMACAO   4                                /* 19.200 Hz -> 4.800 Hz */
#define DSP_FS_HZ             (DSP_FS_BRUTA_HZ / DSP_FATOR_DECIMACAO)
#define DSP_PONTOS_QUADRO     10                               /* decimados por canal: 2,08 ms */
#define DSP_BRUTAS_QUADRO     (DSP_PONTOS_QUADRO * DSP_FATOR_DECIMACAO)   /* 40 por canal */
#define DSP_PERIODO_QUADRO_MS (1000.0f * DSP_PONTOS_QUADRO / DSP_FS_HZ)  /* 2,083 ms */
#define DSP_PONTOS_JANELA     80                               /* 1 ciclo de 60 Hz */
#define DSP_N_HARMONICAS      4                                /* bins k = 1..4 (60 a 240 Hz) */
#define DSP_MAX_PONTOS_QUADRO DSP_PONTOS_JANELA                /* limite de um quadro */

#define DSP_R_BURDEN_OHM      33.0f
#define DSP_RELACAO_TC        2000.0f
#define DSP_ALFA_REF          (1.0f / 64.0f)   /* EMA da referencia por quadro: tau ~ 64 quadros ~ 133 ms */

/* Janela circular de 1 ciclo (sinal ja sem offset, em A no primario) */
typedef struct {
    float  amostra[DSP_PONTOS_JANELA];
    size_t idx;      /* proxima posicao de escrita (a mais antiga, quando cheia) */
    size_t cheia;    /* numero de pontos validos (satura em DSP_PONTOS_JANELA) */
    float  ref_mv;   /* referencia filtrada (mV): EMA das medias do GPIO 35 por quadro */
    bool   ref_iniciada;
} dsp_janela_t;

/* Resultado de um quadro */
typedef struct {
    bool  valido;                       /* janela cheia (1 ciclo completo) */
    float ia_a;                         /* RMS calibrado (A): ganho x RMS + offset */
    float harm_a[DSP_N_HARMONICAS];     /* RMS de cada harmonica (A), x ganho; harm_a[0] = fundamental */
} dsp_saida_t;

/*
 * Media de 'fator' amostras consecutivas.
 * Retorna o numero de pontos escritos em 'saida' (n_entrada / fator); sobra descartada.
 */
size_t dsp_decima(const float *entrada, size_t n_entrada, size_t fator, float *saida);

/* Converte tensao no burden (mV) para corrente no primario (A) */
float dsp_mv_para_amperes(float mv);

void  dsp_janela_init(dsp_janela_t *j);
void  dsp_janela_insere(dsp_janela_t *j, const float *pontos, size_t n);

/* RMS da janela (A, sem calibracao); 0 se a janela ainda nao esta cheia */
float dsp_rms(const dsp_janela_t *j);

/*
 * RMS de cada bin k = 1..DSP_N_HARMONICAS (Goertzel), em A, sem calibracao.
 * Percorre a janela da amostra mais antiga para a mais nova. Zeros se nao cheia.
 */
void  dsp_harmonicas(const dsp_janela_t *j, float harm[DSP_N_HARMONICAS]);

/*
 * Processa um quadro: ia_mv e ref_mv com n_brutas amostras cada (multiplo de
 * DSP_FATOR_DECIMACAO, ate DSP_MAX_PONTOS_QUADRO pontos depois da decimacao).
 * Retorna false se n_brutas for invalido (janela inalterada).
 */
bool  dsp_processa_quadro(dsp_janela_t *j, const float *ia_mv, const float *ref_mv, size_t n_brutas,
                          float ganho, float offset_a, dsp_saida_t *out);

#ifdef __cplusplus
}
#endif

#endif /* DSP_H */
