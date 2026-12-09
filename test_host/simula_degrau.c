/*
 * simula_degrau.c - roda o dsp e o detector reais com um degrau sintetico e grava CSV.
 * Usado por tools/graficos_detector.py (graficos e tabela do relatorio). Nao e teste.
 *
 * Uso:
 *   simula_degrau quadros <i0_A> <i1_A> <fase_amostras> <limiar_A> <saida.csv>
 *       uma linha por quadro: k,t_ms,rms_A,iref_A,delta_A,modo
 *       (k = 0 e o primeiro quadro depois do degrau; t_ms desde o degrau)
 *   simula_degrau amostras <i0_A> <i1_A> <fase_amostras> <saida.csv>
 *       uma linha por amostra decimada: t_ms,i_A (corrente sem offset, no primario)
 *   simula_degrau tempo <i0_A> <i1_A> <limiar_A>
 *       imprime "pior melhor" em quadros ate a deteccao, varrendo a fase (passo 4 amostras)
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "detector.h"
#include "dsp.h"
#include "sinal.h"

#define QUADROS_ANTES   40
#define QUADROS_DEPOIS  24
#define AMOSTRAS_CICLO  320

typedef struct {
    float rms;
    float iref;
    float delta;
    det_modo_t modo;
} linha_t;

/* Roda QUADROS_ANTES + QUADROS_DEPOIS quadros; degrau no fim do quadro QUADROS_ANTES - 1 */
static int simula(double i0, double i1, long fase, float limiar, linha_t *saida, int max_linhas,
                  FILE *amostras)
{
    dsp_janela_t j;
    dsp_janela_init(&j);
    detector_t d;
    detector_init(&d);
    det_param_t p = detector_param_padrao(limiar);
    float ia[DSP_BRUTAS_QUADRO];
    float ref[DSP_BRUTAS_QUADRO];
    long n = 0;
    int deteccao = -1;
    int64_t t_ms = 0;
    for (int q = 0; q < QUADROS_ANTES + QUADROS_DEPOIS; q++) {
        double amp = (q < QUADROS_ANTES) ? i0 : i1;
        for (int k = 0; k < DSP_BRUTAS_QUADRO; k++) {
            double t = (double)(n + fase) / (double)DSP_FS_BRUTA_HZ;
            double i = amp * sqrt(2.0) * sin(2.0 * SINAL_PI * 60.0 * t);
            ia[k] = (float)(SINAL_VREF_MV + i * SINAL_MV_POR_A);
            ref[k] = (float)SINAL_VREF_MV;
            if (amostras != NULL && k % DSP_FATOR_DECIMACAO == 0 && q >= QUADROS_ANTES - 8) {
                double t_deg = (double)(n - (long)QUADROS_ANTES * DSP_BRUTAS_QUADRO) * 1000.0 / (double)DSP_FS_BRUTA_HZ;
                fprintf(amostras, "%.4f,%.4f\n", t_deg, i);
            }
            n++;
        }
        dsp_saida_t o;
        dsp_processa_quadro(&j, ia, ref, DSP_BRUTAS_QUADRO, 1.0f, 0.0f, &o);
        t_ms += 2;
        if (!o.valido) {
            continue;
        }
        det_resultado_t r = avalia_evento(&d, &p, o.ia_a, false, t_ms);
        int k = q - QUADROS_ANTES;   /* 0 = primeiro quadro depois do degrau */
        if (k >= 0 && deteccao < 0 && r.motivo == DET_MOTIVO_ACIMA) {
            deteccao = k;
        }
        int idx = q - (QUADROS_ANTES - 8);
        if (saida != NULL && idx >= 0 && idx < max_linhas) {
            saida[idx].rms = o.ia_a;
            saida[idx].iref = d.i_ref;
            saida[idx].delta = r.delta_a;
            saida[idx].modo = r.novo;
        }
    }
    return deteccao;
}

int main(int argc, char **argv)
{
    if (argc >= 7 && strcmp(argv[1], "quadros") == 0) {
        static linha_t l[QUADROS_DEPOIS + 8];
        int det = simula(atof(argv[2]), atof(argv[3]), atol(argv[4]), (float)atof(argv[5]),
                         l, QUADROS_DEPOIS + 8, NULL);
        FILE *f = fopen(argv[6], "w");
        if (f == NULL) {
            return 1;
        }
        fprintf(f, "k,t_ms,rms_A,iref_A,delta_A,modo\n");
        for (int i = 0; i < QUADROS_DEPOIS + 8; i++) {
            int k = i - 8;
            /* o quadro k termina (k + 1) x 2,083 ms depois do degrau */
            fprintf(f, "%d,%.4f,%.4f,%.4f,%.4f,%s\n", k, (double)(k + 1) * (double)DSP_PERIODO_QUADRO_MS,
                    (double)l[i].rms, (double)l[i].iref, (double)l[i].delta, det_modo_nome(l[i].modo));
        }
        fclose(f);
        printf("%d\n", det);
        return 0;
    }
    if (argc >= 6 && strcmp(argv[1], "amostras") == 0) {
        FILE *f = fopen(argv[5], "w");
        if (f == NULL) {
            return 1;
        }
        fprintf(f, "t_ms,i_A\n");
        (void)simula(atof(argv[2]), atof(argv[3]), atol(argv[4]), 6.0f, NULL, 0, f);
        fclose(f);
        return 0;
    }
    if (argc >= 5 && strcmp(argv[1], "tempo") == 0) {
        int pior = -1;
        int melhor = 1000;
        for (long fase = 0; fase < AMOSTRAS_CICLO; fase += 4) {
            int k = simula(atof(argv[2]), atof(argv[3]), fase, (float)atof(argv[4]), NULL, 0, NULL);
            if (k < 0) {
                printf("-1 -1\n");
                return 0;
            }
            /* k e o indice (0 = primeiro quadro depois do degrau): quadros = k + 1 */
            pior = (k + 1) > pior ? (k + 1) : pior;
            melhor = (k + 1) < melhor ? (k + 1) : melhor;
        }
        printf("%d %d\n", pior, melhor);
        return 0;
    }
    fprintf(stderr, "uso: ver o comentario no inicio de simula_degrau.c\n");
    return 2;
}
