/*
 * test_ciclo.c - cadeia inteira em C puro: sinal sintetico -> dsp -> detector -> maquina.
 *
 * Tempo ate o primeiro 99/2 (pior caso): o degrau e aplicado no fim de um quadro
 * e a fase da senoide no instante do degrau varre um ciclo inteiro (passo de 4,5
 * graus). O quadro k depois do degrau e processado k x 2,083 ms depois dele; o
 * primeiro 99/2 e preparado nesse mesmo quadro (E7).
 *   4L para cima:  ate 3 quadros (6,25 ms)
 *   10L para cima: ate 2 quadros (4,17 ms)
 *   2L para cima:  detectado, sem garantia de 10 ms (ate 4 quadros na simulacao)
 *   4L para baixo: ate 4 quadros (8,33 ms): o RMS cai mais devagar do que sobe
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ciclo.h"
#include "dsp.h"
#include "fsm.h"
#include "sinal.h"
#include "teste.h"

#define L 6.0f
#define LD 6.0   /* L em double, para as contas com o sinal */
#define AMOSTRAS_CICLO 320          /* 19.200 / 60 */
#define QUADROS_AQUECIMENTO 40      /* janela cheia e referencia assentada */

/* ---------- log da maquina ---------- */

#define MAX_LOG 64
static transicao_t g_log[MAX_LOG];
static int g_n_log;

static void grava_log(const transicao_t *t, void *ctx)
{
    (void)ctx;
    if (g_n_log < MAX_LOG) {
        g_log[g_n_log] = *t;
    }
    g_n_log++;
}

static bool houve(estado_t de, estado_t para, evento_t ev)
{
    for (int i = 0; i < g_n_log && i < MAX_LOG; i++) {
        if (g_log[i].anterior == de && g_log[i].novo == para && g_log[i].evento == ev) {
            return true;
        }
    }
    return false;
}

/* ---------- bancada ---------- */

typedef struct {
    fsm_t         fsm;
    ciclo_t       ciclo;
    dsp_janela_t  janela;
    long          n;          /* proxima amostra bruta */
    long          fase;       /* deslocamento da senoide (amostras) */
    double        i_a;        /* corrente atual (A RMS) */
    int64_t       t_ms;
} bancada_t;

static bancada_t g_b;
static float g_ia[DSP_BRUTAS_QUADRO];
static float g_ref[DSP_BRUTAS_QUADRO];

static void bancada_init(bancada_t *b, double i_a, long fase)
{
    memset(b, 0, sizeof(*b));
    g_n_log = 0;
    fsm_init(&b->fsm, true, grava_log, NULL);
    fsm_processa(&b->fsm, EV_LINK_OK, 0);
    fsm_processa(&b->fsm, EV_REFERENCIA_OK, 0);
    fsm_processa(&b->fsm, EV_CONEXOES_ABERTAS, 0);
    det_param_t p = detector_param_padrao(L);
    ciclo_init(&b->ciclo, &b->fsm, &p);
    dsp_janela_init(&b->janela);
    b->i_a = i_a;
    b->fase = fase;
    b->t_ms = 10000;
    g_n_log = 0;
}

/* Gera e processa o proximo quadro; o tempo avanca um quadro */
static ciclo_saida_t bancada_quadro(bancada_t *b)
{
    for (int k = 0; k < DSP_BRUTAS_QUADRO; k++) {
        double t = (double)(b->n + b->fase) / (double)DSP_FS_BRUTA_HZ;
        double i = b->i_a * sqrt(2.0) * sin(2.0 * SINAL_PI * 60.0 * t);
        g_ia[k] = (float)(SINAL_VREF_MV + i * SINAL_MV_POR_A);
        g_ref[k] = (float)SINAL_VREF_MV;
        b->n++;
    }
    dsp_saida_t d;
    dsp_processa_quadro(&b->janela, g_ia, g_ref, DSP_BRUTAS_QUADRO, 1.0f, 0.0f, &d);
    b->t_ms += 2;   /* resolucao de 1 ms basta para os contadores; o tempo real e k x 2,083 ms */
    ciclo_saida_t s;
    ciclo_quadro(&b->ciclo, d.valido, d.ia_a, b->t_ms, &s);
    return s;
}

static void aquece(bancada_t *b)
{
    for (int q = 0; q < QUADROS_AQUECIMENTO; q++) {
        (void)bancada_quadro(b);
    }
}

/* Quadros entre o degrau (no fim de um quadro) e o primeiro 99/2; -1 se nao detectou */
static int quadros_ate_99_2(double i0, double i1, long fase)
{
    bancada_init(&g_b, i0, fase);
    aquece(&g_b);
    g_b.i_a = i1;
    for (int k = 1; k <= 16; k++) {
        ciclo_saida_t s = bancada_quadro(&g_b);
        if (s.publicar && s.modo_evento) {
            VERIFICA(s.inicio_evento);   /* o primeiro 99/2 e o do quadro da deteccao */
            return k;
        }
    }
    return -1;
}

/* Pior caso de quadros na varredura de fase */
static int pior_caso(double i0, double i1)
{
    int pior = 0;
    for (long fase = 0; fase < AMOSTRAS_CICLO; fase += 4) {   /* 4 amostras = 4,5 graus */
        int k = quadros_ate_99_2(i0, i1, fase);
        if (k < 0) {
            return -1;
        }
        pior = k > pior ? k : pior;
    }
    return pior;
}

static void registra(const char *nome, double i0, int pior)
{
    printf("    %-14s de %5.1f A: pior caso %d quadros = %.2f ms\n", nome, i0, pior,
           (double)pior * (double)DSP_PERIODO_QUADRO_MS);
}

/* ---------- tempo de deteccao ---------- */

static void degrau_4l_detectado_em_ate_3_quadros(void)
{
    const double i0[3] = { 10.0, 50.0, 90.0 };
    for (int i = 0; i < 3; i++) {
        int pior = pior_caso(i0[i], i0[i] + 4.0 * LD);
        registra("4L (subida)", i0[i], pior);
        VERIFICA(pior > 0 && pior <= 3);
        VERIFICA((double)pior * (double)DSP_PERIODO_QUADRO_MS <= 6.26);
    }
}

static void degrau_grande_em_ate_2_quadros(void)
{
    const double i0[3] = { 10.0, 50.0, 90.0 };
    for (int i = 0; i < 3; i++) {
        int pior = pior_caso(i0[i], i0[i] + 10.0 * LD);
        registra("10L (subida)", i0[i], pior);
        VERIFICA(pior > 0 && pior <= 2);   /* ~4,2 ms */
    }
}

static void degrau_2l_detectado_sem_garantia_de_10_ms(void)
{
    const double i0[3] = { 10.0, 50.0, 90.0 };
    for (int i = 0; i < 3; i++) {
        int pior = pior_caso(i0[i], i0[i] + 2.0 * LD);
        registra("2L (subida)", i0[i], pior);
        VERIFICA(pior > 0 && pior <= 8);   /* detecta dentro de 1 ciclo */
    }
}

static void degrau_4l_para_baixo_em_ate_4_quadros(void)
{
    const double i0[2] = { 50.0, 90.0 };
    for (int i = 0; i < 2; i++) {
        int pior = pior_caso(i0[i], i0[i] - 4.0 * LD);
        registra("4L (descida)", i0[i], pior);
        VERIFICA(pior > 0 && pior <= 4);
    }
}

/* ---------- caminho pela maquina de estados ---------- */

static void janela_incompleta_nao_publica(void)
{
    bancada_init(&g_b, 10.0, 0);
    for (int q = 1; q <= 7; q++) {
        ciclo_saida_t s = bancada_quadro(&g_b);
        VERIFICA(!s.publicar && s.estado == E4_MEDIDAS);
    }
    ciclo_saida_t s = bancada_quadro(&g_b);   /* 8o quadro: 80 pontos */
    VERIFICA(s.publicar && !s.modo_evento && s.estado == E4_MEDIDAS);
}

static void regime_normal_publica_99_1_todo_quadro(void)
{
    bancada_init(&g_b, 10.0, 0);
    aquece(&g_b);
    for (int q = 0; q < 100; q++) {
        ciclo_saida_t s = bancada_quadro(&g_b);
        VERIFICA(s.publicar && !s.modo_evento && s.estado == E4_MEDIDAS);
    }
    VERIFICA(houve(E4_MEDIDAS, E5_AVALIA_EVENTO, EV_QUADRO_PROCESSADO));
    VERIFICA(houve(E5_AVALIA_EVENTO, E6_NORMAL, EV_DELTA_NORMAL));
    VERIFICA(houve(E6_NORMAL, E10_ENVIO, EV_PACOTE_PRONTO));
    VERIFICA(houve(E10_ENVIO, E4_MEDIDAS, EV_ENVIO_CONCLUIDO));
}

static void evento_completo_ate_m_estaveis(void)
{
    bancada_init(&g_b, 10.0, 0);
    aquece(&g_b);
    g_n_log = 0;
    g_b.i_a = 40.0;
    int k_det = 0;
    int k_evt = 0;
    int64_t ts_det = 0;
    for (int k = 1; k <= 20; k++) {
        ciclo_saida_t s = bancada_quadro(&g_b);
        if (s.inicio_evento) {
            k_det = k;
            ts_det = s.ts_deteccao_ms;
        }
        if (k_evt == 0 && s.det.motivo == DET_MOTIVO_CONFIRMADO) {
            k_evt = k;
        }
        if (k_det > 0) {
            VERIFICA(s.modo_evento && s.ts_deteccao_ms == ts_det);   /* 99/2 com o mesmo tsDeteccao */
        }
    }
    VERIFICA(k_det > 0 && k_evt == k_det + 4);   /* N = 4 quadros depois */
    VERIFICA(houve(E5_AVALIA_EVENTO, E7_TRANSITORIO, EV_DELTA_ACIMA));
    VERIFICA(houve(E7_TRANSITORIO, E8_EVENTO, EV_DELTA_CONFIRMADO));
    VERIFICA(houve(E7_TRANSITORIO, E10_ENVIO, EV_PACOTE_PRONTO));
    VERIFICA(houve(E8_EVENTO, E10_ENVIO, EV_PACOTE_PRONTO));

    /* Volta ao nivel antigo: M = 8 quadros estaveis depois que o RMS assentar */
    g_n_log = 0;
    g_b.i_a = 10.0;
    bool saiu = false;
    for (int k = 0; k < 40 && !saiu; k++) {
        ciclo_saida_t s = bancada_quadro(&g_b);
        saiu = s.det.motivo == DET_MOTIVO_M_ESTAVEIS;
        if (saiu) {
            VERIFICA(!s.modo_evento && s.estado == E4_MEDIDAS);   /* este quadro ja e 99/1 */
        }
    }
    VERIFICA(saiu);
    VERIFICA(houve(E8_EVENTO, E6_NORMAL, EV_M_ESTAVEIS));
}

static void transitorio_que_estabiliza_volta_a_e6(void)
{
    /*
     * Com sinal real, qualquer pulso que passe de L com folga fica na janela de 80
     * pontos por 8 quadros, mais que os N = 4 da confirmacao: vira evento. So um
     * cruzamento marginal (ondulacao perto de L) estabiliza. Aqui o RMS e dado
     * direto: um quadro logo acima de L e o seguinte abaixo de 0,9 L.
     */
    bancada_init(&g_b, 10.0, 0);
    ciclo_saida_t s;
    for (int k = 0; k < 10; k++) {
        ciclo_quadro(&g_b.ciclo, true, 10.0f, g_b.t_ms += 2, &s);
    }
    g_n_log = 0;
    ciclo_quadro(&g_b.ciclo, true, 10.0f + L + 0.2f, g_b.t_ms += 2, &s);
    VERIFICA(s.inicio_evento && s.modo_evento && s.publicar);   /* 99/2 ja sai em E7 */
    ciclo_quadro(&g_b.ciclo, true, 10.0f + 0.5f * L, g_b.t_ms += 2, &s);
    VERIFICA(s.det.motivo == DET_MOTIVO_ESTABILIZOU && !s.modo_evento && s.publicar);
    VERIFICA(houve(E5_AVALIA_EVENTO, E7_TRANSITORIO, EV_DELTA_ACIMA));
    VERIFICA(houve(E7_TRANSITORIO, E6_NORMAL, EV_ESTABILIZOU));
    VERIFICA(s.estado == E4_MEDIDAS);
}

static void pulso_curto_com_sinal_real_vira_evento(void)
{
    /* Consequencia da janela de 1 ciclo: 2 quadros (4,2 ms) a 40 A confirmam o evento */
    bancada_init(&g_b, 10.0, 0);
    aquece(&g_b);
    g_b.i_a = 40.0;
    (void)bancada_quadro(&g_b);
    (void)bancada_quadro(&g_b);
    g_b.i_a = 10.0;
    bool confirmou = false;
    for (int k = 0; k < 12; k++) {
        confirmou |= bancada_quadro(&g_b).det.motivo == DET_MOTIVO_CONFIRMADO;
    }
    VERIFICA(confirmou);
}

static void reconhecimento_100_10_sai_de_e8(void)
{
    bancada_init(&g_b, 10.0, 0);
    aquece(&g_b);
    g_b.i_a = 40.0;
    for (int k = 0; k < 12; k++) {
        (void)bancada_quadro(&g_b);
    }
    VERIFICA(g_b.ciclo.det.modo == DET_MODO_EVENTO);
    g_n_log = 0;
    ciclo_reconhece(&g_b.ciclo);   /* chega entre quadros, com a maquina em E4 */
    ciclo_saida_t s = bancada_quadro(&g_b);
    VERIFICA(s.det.motivo == DET_MOTIVO_RECONHECIDO && !s.modo_evento);
    VERIFICA(houve(E8_EVENTO, E6_NORMAL, EV_RECONHECIDO));
    s = bancada_quadro(&g_b);   /* 40 A e a nova referencia */
    VERIFICA(!s.modo_evento && s.det.motivo == DET_MOTIVO_NENHUM);
}

static void timeout_de_2_s_em_evento(void)
{
    bancada_init(&g_b, 10.0, 0);
    aquece(&g_b);
    g_b.i_a = 40.0;
    bool saiu = false;
    int quadros = 0;
    while (!saiu && quadros < 2000) {
        ciclo_saida_t s = bancada_quadro(&g_b);
        saiu = s.det.motivo == DET_MOTIVO_TIMEOUT;
        quadros++;
    }
    VERIFICA(saiu);
    VERIFICA(quadros > 1000 && quadros < 1010);   /* 2 s / 2 ms por quadro neste teste */
}

static void desabilitado_e_sem_link_nao_publicam(void)
{
    bancada_init(&g_b, 10.0, 0);
    aquece(&g_b);
    fsm_processa(&g_b.fsm, EV_DESABILITADO, g_b.t_ms);
    ciclo_saida_t s = bancada_quadro(&g_b);
    VERIFICA(s.estado == E9_DESABILITADO && !s.publicar);
    /* medicao continua em E9: o detector ve o degrau */
    g_b.i_a = 40.0;
    bool viu = false;
    for (int k = 0; k < 5; k++) {
        s = bancada_quadro(&g_b);
        viu |= s.det.motivo == DET_MOTIVO_ACIMA;
        VERIFICA(!s.publicar);
    }
    VERIFICA(viu);
    fsm_processa(&g_b.fsm, EV_HABILITADO, g_b.t_ms);
    s = bancada_quadro(&g_b);
    VERIFICA(s.publicar && s.modo_evento);   /* volta em evento: 99/2 */

    bancada_init(&g_b, 10.0, 0);
    aquece(&g_b);
    fsm_processa(&g_b.fsm, EV_LINK_CAIU, g_b.t_ms);
    s = bancada_quadro(&g_b);
    VERIFICA(s.estado == E2_ERRO_REDE && !s.publicar);
}

int main(void)
{
    RODA(degrau_4l_detectado_em_ate_3_quadros);
    RODA(degrau_grande_em_ate_2_quadros);
    RODA(degrau_2l_detectado_sem_garantia_de_10_ms);
    RODA(degrau_4l_para_baixo_em_ate_4_quadros);
    RODA(janela_incompleta_nao_publica);
    RODA(regime_normal_publica_99_1_todo_quadro);
    RODA(evento_completo_ate_m_estaveis);
    RODA(transitorio_que_estabiliza_volta_a_e6);
    RODA(pulso_curto_com_sinal_real_vira_evento);
    RODA(reconhecimento_100_10_sai_de_e8);
    RODA(timeout_de_2_s_em_evento);
    RODA(desabilitado_e_sem_link_nao_publicam);
    return RESULTADO();
}
