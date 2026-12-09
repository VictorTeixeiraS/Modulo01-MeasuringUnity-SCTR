/*
 * sinal.h - sinais sinteticos para os testes (amostras brutas a 19.200 Hz, em mV).
 *
 * Corrente no primario I (A RMS) -> tensao no burden: V_rms = I x 33 / 2000 (V),
 * ou seja 16,5 mV por A RMS. A tensao fica somada a referencia de 1.650 mV.
 */
#ifndef SINAL_H
#define SINAL_H

#include <math.h>
#include <stddef.h>

#include "dsp.h"

#define SINAL_PI      3.14159265358979323846
#define SINAL_MV_POR_A (33.0 * 1000.0 / 2000.0)   /* 16,5 mV por A */
#define SINAL_VREF_MV 1650.0

typedef struct {
    double fund_a;        /* RMS da fundamental (A) */
    double freq_hz;
    double harm_a[3];     /* RMS das harmonicas 2, 3 e 4 (A) */
    double dc_a;          /* componente continua que NAO e removida pela referencia (A) */
} sinal_t;

/* Uma amostra bruta (mV) no instante n / 19.200 s */
static inline double sinal_amostra_mv(const sinal_t *s, long n)
{
    double t = (double)n / (double)DSP_FS_BRUTA_HZ;
    double i = s->fund_a * sqrt(2.0) * sin(2.0 * SINAL_PI * s->freq_hz * t);
    for (int h = 0; h < 3; h++) {
        i += s->harm_a[h] * sqrt(2.0) * sin(2.0 * SINAL_PI * s->freq_hz * (double)(h + 2) * t);
    }
    return SINAL_VREF_MV + (i + s->dc_a) * SINAL_MV_POR_A;
}

/* Preenche um quadro (n_brutas amostras de ia e da referencia) a partir da amostra n0 */
static inline void sinal_quadro(const sinal_t *s, long n0, float *ia_mv, float *ref_mv, size_t n_brutas)
{
    for (size_t k = 0; k < n_brutas; k++) {
        ia_mv[k] = (float)sinal_amostra_mv(s, n0 + (long)k);
        ref_mv[k] = (float)SINAL_VREF_MV;
    }
}

#endif /* SINAL_H */
