/*
 * test_detector.c - detector de degraus (CLAUDE.md, secao 4) com RMS dado quadro a quadro.
 * Os tempos com sinal real (fase, janela de 80 pontos) estao em test_ciclo.c.
 */
#include "detector.h"
#include "teste.h"

#define L 6.0f
#define Q_MS 2   /* passo de tempo dos testes (ms); so importa para o timeout de 2 s */

static det_param_t g_p;
static detector_t g_d;
static int64_t g_t;

static void comeca(float i_inicial)
{
    g_p = detector_param_padrao(L);
    detector_init(&g_d);
    g_t = 1000;
    (void)avalia_evento(&g_d, &g_p, i_inicial, false, g_t);   /* fixa I_ref */
}

static det_resultado_t quadro(float i_rms)
{
    g_t += Q_MS;
    return avalia_evento(&g_d, &g_p, i_rms, false, g_t);
}

static void parametros_do_claude_md(void)
{
    det_param_t p = detector_param_padrao(7.5f);
    VERIFICA_PERTO(p.limiar_a, 7.5f, 1e-6);
    VERIFICA_PERTO(p.alfa, 1.0f / 128.0f, 1e-9);
    VERIFICA(p.n_confirma == 4);
    VERIFICA(p.m_estaveis == 8);
    VERIFICA(p.timeout_ms == 2000);
}

static void primeiro_quadro_fixa_a_referencia(void)
{
    detector_t d;
    detector_init(&d);
    det_param_t p = detector_param_padrao(L);
    det_resultado_t r = avalia_evento(&d, &p, 37.0f, false, 0);
    VERIFICA(r.motivo == DET_MOTIVO_NENHUM && r.novo == DET_MODO_NORMAL);
    VERIFICA_PERTO(d.i_ref, 37.0f, 1e-6);   /* sem degrau no primeiro quadro */
}

static void referencia_lenta_so_em_normal(void)
{
    comeca(10.0f);
    /* 13 A (dI = 3 < L): I_ref anda alfa por quadro: apos 128 quadros, ~63 % do caminho */
    for (int i = 0; i < 128; i++) {
        VERIFICA(quadro(13.0f).novo == DET_MODO_NORMAL);
    }
    VERIFICA_PERTO(g_d.i_ref, 13.0f - 3.0f * 0.3664f, 0.01f);   /* (1 - 1/128)^128 = 0,3664 */
    /* em transitorio e evento a referencia para */
    float antes = g_d.i_ref;
    (void)quadro(40.0f);
    VERIFICA(g_d.modo == DET_MODO_TRANSITORIO && g_d.i_ref == antes);
    for (int i = 0; i < 4; i++) {
        (void)quadro(40.0f);
    }
    VERIFICA(g_d.modo == DET_MODO_EVENTO && g_d.i_ref == antes);
}

static void degrau_entra_em_transitorio_e_confirma_com_n_4(void)
{
    comeca(10.0f);
    det_resultado_t r = quadro(30.0f);
    VERIFICA(r.anterior == DET_MODO_NORMAL && r.novo == DET_MODO_TRANSITORIO);
    VERIFICA(r.motivo == DET_MOTIVO_ACIMA);
    VERIFICA_PERTO(r.delta_a, 20.0f, 1e-4);
    int64_t t_det = g_t;
    VERIFICA(r.ts_deteccao_ms == t_det);
    /* mais 3 quadros acima de L: ainda transitorio */
    for (int i = 0; i < 3; i++) {
        r = quadro(30.0f);
        VERIFICA(r.novo == DET_MODO_TRANSITORIO && r.motivo == DET_MOTIVO_NENHUM);
    }
    /* 4o quadro extra acima de L: evento */
    r = quadro(30.0f);
    VERIFICA(r.anterior == DET_MODO_TRANSITORIO && r.novo == DET_MODO_EVENTO);
    VERIFICA(r.motivo == DET_MOTIVO_CONFIRMADO);
    VERIFICA(r.ts_deteccao_ms == t_det);   /* tsDeteccao e o do primeiro quadro */
}

static void limiar_estrito(void)
{
    comeca(10.0f);
    VERIFICA(quadro(10.0f + L).novo == DET_MODO_NORMAL);   /* dI = L nao basta: precisa de > L */
    comeca(10.0f);
    VERIFICA(quadro(10.0f - L - 0.01f).novo == DET_MODO_TRANSITORIO);   /* degrau para baixo tambem */
}

static void transitorio_estabiliza_abaixo_de_0_9_l(void)
{
    comeca(10.0f);
    (void)quadro(30.0f);
    float ref = g_d.i_ref;
    det_resultado_t r = quadro(10.0f + 0.9f * L - 0.01f);
    VERIFICA(r.anterior == DET_MODO_TRANSITORIO && r.novo == DET_MODO_NORMAL);
    VERIFICA(r.motivo == DET_MOTIVO_ESTABILIZOU);
    VERIFICA(g_d.i_ref == ref);   /* estabilizou: a referencia continua a antiga */
}

static void transitorio_faixa_de_histerese_nao_conta_nem_zera(void)
{
    /* Decisao (CLAUDE.md secao 4): N quadros acima de L nao precisam ser seguidos */
    comeca(10.0f);
    (void)quadro(30.0f);                        /* entra */
    (void)quadro(30.0f);                        /* 1 */
    (void)quadro(30.0f);                        /* 2 */
    for (int i = 0; i < 5; i++) {
        det_resultado_t r = quadro(10.0f + 0.95f * L);   /* faixa: 0,9 L <= dI <= L */
        VERIFICA(r.novo == DET_MODO_TRANSITORIO && r.motivo == DET_MOTIVO_NENHUM);
    }
    VERIFICA(g_d.cont_acima == 2);
    (void)quadro(30.0f);                        /* 3 */
    VERIFICA(quadro(30.0f).novo == DET_MODO_EVENTO);   /* 4: confirmado */
    /* dI exatamente L tambem e faixa (nao e > L) */
    comeca(10.0f);
    (void)quadro(30.0f);
    (void)quadro(10.0f + L);
    VERIFICA(g_d.cont_acima == 0 && g_d.modo == DET_MODO_TRANSITORIO);
}

/* Coloca o detector em evento a partir de 10 A, com o degrau para 30 A */
static void ate_evento(void)
{
    comeca(10.0f);
    for (int i = 0; i < 5; i++) {
        (void)quadro(30.0f);
    }
    VERIFICA(g_d.modo == DET_MODO_EVENTO);
}

static void evento_sai_com_m_8_quadros_estaveis(void)
{
    ate_evento();
    for (int i = 0; i < 7; i++) {
        det_resultado_t r = quadro(11.0f);   /* dI = 1 < 0,9 L */
        VERIFICA(r.novo == DET_MODO_EVENTO);
    }
    det_resultado_t r = quadro(11.0f);
    VERIFICA(r.anterior == DET_MODO_EVENTO && r.novo == DET_MODO_NORMAL);
    VERIFICA(r.motivo == DET_MOTIVO_M_ESTAVEIS);
    VERIFICA_PERTO(g_d.i_ref, 11.0f, 1e-6);   /* ao voltar, I_ref = I_RMS */
}

static void evento_qualquer_quadro_acima_de_0_9_l_zera_a_contagem(void)
{
    /* Decisao (CLAUDE.md secao 4) */
    ate_evento();
    for (int i = 0; i < 7; i++) {
        (void)quadro(11.0f);
    }
    VERIFICA(g_d.cont_estavel == 7);
    VERIFICA(quadro(10.0f + 0.9f * L).novo == DET_MODO_EVENTO);   /* dI = 0,9 L: nao e < 0,9 L */
    VERIFICA(g_d.cont_estavel == 0);
    for (int i = 0; i < 7; i++) {
        VERIFICA(quadro(11.0f).novo == DET_MODO_EVENTO);
    }
    VERIFICA(quadro(11.0f).motivo == DET_MOTIVO_M_ESTAVEIS);
}

static void evento_sai_por_timeout_de_2_s(void)
{
    ate_evento();
    int64_t t_evento = g_d.ts_inicio_evento_ms;
    det_resultado_t r;
    do {
        r = quadro(30.0f);   /* corrente continua alta: so o timeout tira do evento */
    } while (r.novo == DET_MODO_EVENTO && g_t - t_evento < 3000);
    VERIFICA(r.motivo == DET_MOTIVO_TIMEOUT);
    VERIFICA(g_t - t_evento == 2000);
    VERIFICA_PERTO(g_d.i_ref, 30.0f, 1e-6);
    /* nova referencia: 30 A agora e normal */
    VERIFICA(quadro(30.0f).novo == DET_MODO_NORMAL);
}

static void reconhecimento_so_vale_em_evento(void)
{
    comeca(10.0f);
    g_t += Q_MS;
    det_resultado_t r = avalia_evento(&g_d, &g_p, 10.0f, true, g_t);
    VERIFICA(r.motivo == DET_MOTIVO_NENHUM && r.novo == DET_MODO_NORMAL);
    (void)quadro(30.0f);
    g_t += Q_MS;
    r = avalia_evento(&g_d, &g_p, 30.0f, true, g_t);
    VERIFICA(r.novo == DET_MODO_TRANSITORIO);   /* em transitorio tambem nao */

    ate_evento();
    g_t += Q_MS;
    r = avalia_evento(&g_d, &g_p, 30.0f, true, g_t);
    VERIFICA(r.anterior == DET_MODO_EVENTO && r.novo == DET_MODO_NORMAL);
    VERIFICA(r.motivo == DET_MOTIVO_RECONHECIDO);
    VERIFICA_PERTO(g_d.i_ref, 30.0f, 1e-6);
}

static void rampa_lenta_nao_dispara(void)
{
    /* Quadro de 2,083 ms; tau da referencia = 128 quadros = 267 ms.
     * Atraso em regime = taxa x tau: 10 A/s -> 2,7 A (nao dispara); 30 A/s -> 8 A (dispara). */
    const float q_s = 0.0020833f;
    comeca(10.0f);
    bool disparou = false;
    for (int i = 0; i < 2000; i++) {
        disparou |= quadro(10.0f + 10.0f * q_s * (float)i).novo != DET_MODO_NORMAL;
    }
    VERIFICA(!disparou);
    comeca(10.0f);
    disparou = false;
    for (int i = 0; i < 2000 && !disparou; i++) {
        disparou = quadro(10.0f + 30.0f * q_s * (float)i).novo != DET_MODO_NORMAL;
    }
    VERIFICA(disparou);
}

static void traducao_para_a_maquina(void)
{
    evento_t ev[2];
    det_resultado_t r = { .anterior = DET_MODO_NORMAL, .novo = DET_MODO_NORMAL };
    VERIFICA(det_eventos_fsm(&r, ev) == 1 && ev[0] == EV_DELTA_NORMAL);
    r.novo = DET_MODO_TRANSITORIO;
    VERIFICA(det_eventos_fsm(&r, ev) == 1 && ev[0] == EV_DELTA_ACIMA);
    r.anterior = DET_MODO_TRANSITORIO;
    VERIFICA(det_eventos_fsm(&r, ev) == 1 && ev[0] == EV_DELTA_ACIMA);
    r.novo = DET_MODO_EVENTO;
    VERIFICA(det_eventos_fsm(&r, ev) == 2 && ev[0] == EV_DELTA_ACIMA && ev[1] == EV_DELTA_CONFIRMADO);
    r.novo = DET_MODO_NORMAL;
    VERIFICA(det_eventos_fsm(&r, ev) == 2 && ev[0] == EV_DELTA_ACIMA && ev[1] == EV_ESTABILIZOU);
    r.anterior = DET_MODO_EVENTO;
    r.novo = DET_MODO_EVENTO;
    VERIFICA(det_eventos_fsm(&r, ev) == 1 && ev[0] == EV_DELTA_CONFIRMADO);
    r.novo = DET_MODO_NORMAL;
    r.motivo = DET_MOTIVO_M_ESTAVEIS;
    VERIFICA(det_eventos_fsm(&r, ev) == 2 && ev[1] == EV_M_ESTAVEIS);
    r.motivo = DET_MOTIVO_TIMEOUT;
    VERIFICA(det_eventos_fsm(&r, ev) == 2 && ev[1] == EV_TIMEOUT_EVENTO);
    r.motivo = DET_MOTIVO_RECONHECIDO;
    VERIFICA(det_eventos_fsm(&r, ev) == 2 && ev[0] == EV_DELTA_CONFIRMADO && ev[1] == EV_RECONHECIDO);
}

int main(void)
{
    RODA(parametros_do_claude_md);
    RODA(primeiro_quadro_fixa_a_referencia);
    RODA(referencia_lenta_so_em_normal);
    RODA(degrau_entra_em_transitorio_e_confirma_com_n_4);
    RODA(limiar_estrito);
    RODA(transitorio_estabiliza_abaixo_de_0_9_l);
    RODA(transitorio_faixa_de_histerese_nao_conta_nem_zera);
    RODA(evento_sai_com_m_8_quadros_estaveis);
    RODA(evento_qualquer_quadro_acima_de_0_9_l_zera_a_contagem);
    RODA(evento_sai_por_timeout_de_2_s);
    RODA(reconhecimento_so_vale_em_evento);
    RODA(rampa_lenta_nao_dispara);
    RODA(traducao_para_a_maquina);
    return RESULTADO();
}
