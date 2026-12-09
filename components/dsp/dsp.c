/*
 * dsp.c - decimacao, RMS e Goertzel (C puro).
 */
#include "dsp.h"

#include <math.h>
#include <string.h>

#define DSP_PI 3.14159265358979323846f

size_t dsp_decima(const float *entrada, size_t n_entrada, size_t fator, float *saida)
{
    if (entrada == NULL || saida == NULL || fator == 0) {
        return 0;
    }
    size_t n_saida = n_entrada / fator;
    for (size_t i = 0; i < n_saida; i++) {
        float soma = 0.0f;
        for (size_t k = 0; k < fator; k++) {
            soma += entrada[i * fator + k];
        }
        saida[i] = soma / (float)fator;
    }
    return n_saida;
}

float dsp_mv_para_amperes(float mv)
{
    /* I_primario = (V_burden / R_burden) * relacao do TC */
    return (mv / 1000.0f) / DSP_R_BURDEN_OHM * DSP_RELACAO_TC;
}

void dsp_janela_init(dsp_janela_t *j)
{
    memset(j, 0, sizeof(*j));
}

void dsp_janela_insere(dsp_janela_t *j, const float *pontos, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        j->amostra[j->idx] = pontos[i];
        j->idx = (j->idx + 1) % DSP_PONTOS_JANELA;
        if (j->cheia < DSP_PONTOS_JANELA) {
            j->cheia++;
        }
    }
}

float dsp_rms(const dsp_janela_t *j)
{
    if (j->cheia < DSP_PONTOS_JANELA) {
        return 0.0f;
    }
    float soma = 0.0f;
    for (size_t i = 0; i < DSP_PONTOS_JANELA; i++) {
        soma += j->amostra[i] * j->amostra[i];
    }
    return sqrtf(soma / (float)DSP_PONTOS_JANELA);
}

/* Coeficientes 2 cos(2 pi k / N) dos bins k = 1..4, calculados uma vez */
static float coeficiente(size_t k)
{
    static float coef[DSP_N_HARMONICAS];
    static bool pronto = false;
    if (!pronto) {
        for (size_t i = 0; i < DSP_N_HARMONICAS; i++) {
            coef[i] = 2.0f * cosf(2.0f * DSP_PI * (float)(i + 1) / (float)DSP_PONTOS_JANELA);
        }
        pronto = true;
    }
    return coef[k];
}

void dsp_harmonicas(const dsp_janela_t *j, float harm[DSP_N_HARMONICAS])
{
    if (j->cheia < DSP_PONTOS_JANELA) {
        for (size_t k = 0; k < DSP_N_HARMONICAS; k++) {
            harm[k] = 0.0f;
        }
        return;
    }
    for (size_t k = 0; k < DSP_N_HARMONICAS; k++) {
        float c = coeficiente(k);
        float s1 = 0.0f;
        float s2 = 0.0f;
        /* Da mais antiga (idx) para a mais nova: a magnitude nao depende da fase inicial */
        for (size_t i = 0; i < DSP_PONTOS_JANELA; i++) {
            float x = j->amostra[(j->idx + i) % DSP_PONTOS_JANELA];
            float s0 = x + c * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        /* |X_k|^2 = s1^2 + s2^2 - c s1 s2; amplitude de pico = 2 |X_k| / N; RMS = pico / sqrt(2) */
        float mag2 = s1 * s1 + s2 * s2 - c * s1 * s2;
        float mag = sqrtf(mag2 > 0.0f ? mag2 : 0.0f);
        harm[k] = (2.0f * mag / (float)DSP_PONTOS_JANELA) / sqrtf(2.0f);
    }
}

bool dsp_processa_quadro(dsp_janela_t *j, const float *ia_mv, const float *ref_mv, size_t n_brutas,
                         float ganho, float offset_a, dsp_saida_t *out)
{
    if (j == NULL || ia_mv == NULL || ref_mv == NULL || out == NULL || n_brutas == 0 ||
        n_brutas % DSP_FATOR_DECIMACAO != 0 ||
        n_brutas / DSP_FATOR_DECIMACAO > DSP_MAX_PONTOS_QUADRO) {
        return false;
    }
    float ia[DSP_MAX_PONTOS_QUADRO];
    size_t n = dsp_decima(ia_mv, n_brutas, DSP_FATOR_DECIMACAO, ia);

    /*
     * Referencia de 1,65 V: e DC, entao basta a media. A media do quadro (40 amostras)
     * seguida de uma EMA lenta tira o ruido do GPIO 35 (26 mV RMS medidos em 04/12/2026),
     * que antes, subtraido amostra por amostra, aparecia como ~1,6 A falsos no RMS.
     */
    float soma_ref = 0.0f;
    for (size_t i = 0; i < n_brutas; i++) {
        soma_ref += ref_mv[i];
    }
    float media_ref = soma_ref / (float)n_brutas;
    if (!j->ref_iniciada) {
        j->ref_mv = media_ref;
        j->ref_iniciada = true;
    } else {
        j->ref_mv += DSP_ALFA_REF * (media_ref - j->ref_mv);
    }
    for (size_t i = 0; i < n; i++) {
        ia[i] = dsp_mv_para_amperes(ia[i] - j->ref_mv);   /* remove o offset de 1,65 V */
    }
    dsp_janela_insere(j, ia, n);

    out->valido = j->cheia >= DSP_PONTOS_JANELA;
    float rms = dsp_rms(j);
    out->ia_a = out->valido ? ganho * rms + offset_a : 0.0f;
    dsp_harmonicas(j, out->harm_a);
    for (size_t k = 0; k < DSP_N_HARMONICAS; k++) {
        out->harm_a[k] *= ganho;   /* offset so no RMS total */
    }
    return true;
}
