/*
 * test_fsm.c - maquina de estados (secao 5). Detector em test_detector.c e a
 * cadeia inteira (dsp + detector + maquina) em test_ciclo.c.
 * Cada transicao da tabela e testada, e tambem as que nao devem ocorrer.
 */
#include <string.h>

#include "fsm.h"
#include "teste.h"

#define MAX_LOG 16
static transicao_t g_log[MAX_LOG];
static int g_n_log = 0;

static void grava_log(const transicao_t *t, void *ctx)
{
    (void)ctx;
    if (g_n_log < MAX_LOG) {
        g_log[g_n_log] = *t;
    }
    g_n_log++;
}

static void inicia(fsm_t *f, bool habilitado)
{
    g_n_log = 0;
    fsm_init(f, habilitado, grava_log, NULL);
}

/* Leva a maquina ate E4 pelo caminho normal: referencia, link, conexoes */
static void ate_e4(fsm_t *f)
{
    inicia(f, true);
    fsm_processa(f, EV_LINK_OK, 1);
    fsm_processa(f, EV_REFERENCIA_OK, 2);
    fsm_processa(f, EV_CONEXOES_ABERTAS, 3);
    g_n_log = 0;
}

/* Coloca a maquina em um estado do ciclo partindo de E4 */
static void ate_estado(fsm_t *f, estado_t alvo)
{
    ate_e4(f);
    if (alvo == E4_MEDIDAS) { g_n_log = 0; return; }
    fsm_processa(f, EV_QUADRO_PROCESSADO, 10);
    if (alvo == E5_AVALIA_EVENTO) { g_n_log = 0; return; }
    if (alvo == E6_NORMAL)      { fsm_processa(f, EV_DELTA_NORMAL, 11); g_n_log = 0; return; }
    if (alvo == E7_TRANSITORIO) { fsm_processa(f, EV_DELTA_ACIMA, 11); g_n_log = 0; return; }
    if (alvo == E8_EVENTO)      { fsm_processa(f, EV_DELTA_CONFIRMADO, 11); g_n_log = 0; return; }
    if (alvo == E10_ENVIO) {
        fsm_processa(f, EV_DELTA_NORMAL, 11);
        fsm_processa(f, EV_PACOTE_PRONTO, 12);
        g_n_log = 0;
    }
}

/* ---------- E1 ---------- */

static void e1_comeca_sem_link_nem_referencia(void)
{
    fsm_t f;
    inicia(&f, true);
    VERIFICA(f.estado == E1_INICIALIZACAO);
    VERIFICA(!f.link_ok && !f.referencia_ok && f.habilitado);
}

static void e1_espera_a_referencia(void)
{
    fsm_t f;
    inicia(&f, true);
    VERIFICA(fsm_processa(&f, EV_LINK_OK, 1) == E1_INICIALIZACAO);   /* link sem referencia: fica */
    VERIFICA(g_n_log == 0);
}

static void e1_link_ok_vai_para_e3(void)
{
    fsm_t f;
    inicia(&f, true);
    fsm_processa(&f, EV_LINK_OK, 1);
    VERIFICA(fsm_processa(&f, EV_REFERENCIA_OK, 3000) == E3_CONEXOES_TCP);
    VERIFICA(g_n_log == 1);
    VERIFICA(g_log[0].anterior == E1_INICIALIZACAO && g_log[0].novo == E3_CONEXOES_TCP);
    VERIFICA(g_log[0].evento == EV_REFERENCIA_OK && g_log[0].t_ms == 3000);
}

static void e1_sem_link_vai_para_e2(void)
{
    fsm_t f;
    inicia(&f, true);
    VERIFICA(fsm_processa(&f, EV_REFERENCIA_OK, 3000) == E2_ERRO_REDE);
}

/* ---------- E2 ---------- */

static void e2_link_ok_volta_por_e1_ate_e3(void)
{
    fsm_t f;
    inicia(&f, true);
    fsm_processa(&f, EV_REFERENCIA_OK, 1);
    g_n_log = 0;
    VERIFICA(fsm_processa(&f, EV_LINK_OK, 2) == E3_CONEXOES_TCP);
    /* Duas transicoes registradas: E2 -> E1 e E1 -> E3 */
    VERIFICA(g_n_log == 2);
    VERIFICA(g_log[0].anterior == E2_ERRO_REDE && g_log[0].novo == E1_INICIALIZACAO);
    VERIFICA(g_log[1].anterior == E1_INICIALIZACAO && g_log[1].novo == E3_CONEXOES_TCP);
}

static void e2_ignora_outros_eventos(void)
{
    fsm_t f;
    inicia(&f, true);
    fsm_processa(&f, EV_REFERENCIA_OK, 1);
    const evento_t outros[] = { EV_CONEXOES_ABERTAS, EV_QUADRO_PROCESSADO, EV_DELTA_ACIMA,
                                EV_PACOTE_PRONTO, EV_ENVIO_CONCLUIDO, EV_HABILITADO };
    for (size_t i = 0; i < sizeof(outros) / sizeof(outros[0]); i++) {
        VERIFICA(fsm_processa(&f, outros[i], 2) == E2_ERRO_REDE);
    }
}

/* ---------- E3 ---------- */

static void e3_conexoes_abertas_vai_para_e4(void)
{
    fsm_t f;
    inicia(&f, true);
    fsm_processa(&f, EV_LINK_OK, 1);
    fsm_processa(&f, EV_REFERENCIA_OK, 2);
    VERIFICA(fsm_processa(&f, EV_QUADRO_PROCESSADO, 3) == E3_CONEXOES_TCP);   /* nao se aplica */
    VERIFICA(fsm_processa(&f, EV_CONEXOES_ABERTAS, 4) == E4_MEDIDAS);
}

/* ---------- E4 ---------- */

static void e4_quadro_vai_para_e5(void)
{
    fsm_t f;
    ate_e4(&f);
    VERIFICA(fsm_processa(&f, EV_QUADRO_PROCESSADO, 10) == E5_AVALIA_EVENTO);
}

static void e4_link_caiu_vai_para_e2(void)
{
    fsm_t f;
    ate_e4(&f);
    VERIFICA(fsm_processa(&f, EV_LINK_CAIU, 10) == E2_ERRO_REDE);
}

static void e4_desabilitado_vai_para_e9(void)
{
    fsm_t f;
    ate_e4(&f);
    VERIFICA(fsm_processa(&f, EV_DESABILITADO, 10) == E9_DESABILITADO);
}

static void e4_aplica_condicoes_que_chegaram_em_outro_estado(void)
{
    fsm_t f;
    /* Link cai enquanto em E6: so a flag muda; em E4 o quadro leva a E2 */
    ate_estado(&f, E6_NORMAL);
    VERIFICA(fsm_processa(&f, EV_LINK_CAIU, 20) == E6_NORMAL);
    fsm_processa(&f, EV_PACOTE_PRONTO, 21);
    fsm_processa(&f, EV_ENVIO_CONCLUIDO, 22);
    VERIFICA(f.estado == E4_MEDIDAS);
    VERIFICA(fsm_processa(&f, EV_QUADRO_PROCESSADO, 23) == E2_ERRO_REDE);

    /* habilitado = 0 enquanto em E10: em E4 o quadro leva a E9 */
    ate_estado(&f, E10_ENVIO);
    VERIFICA(fsm_processa(&f, EV_DESABILITADO, 30) == E10_ENVIO);
    fsm_processa(&f, EV_ENVIO_CONCLUIDO, 31);
    VERIFICA(fsm_processa(&f, EV_QUADRO_PROCESSADO, 32) == E9_DESABILITADO);
}

/* ---------- E5 ---------- */

static void e5_decide_e6_e7_e8(void)
{
    fsm_t f;
    ate_estado(&f, E5_AVALIA_EVENTO);
    VERIFICA(fsm_processa(&f, EV_DELTA_NORMAL, 1) == E6_NORMAL);
    ate_estado(&f, E5_AVALIA_EVENTO);
    VERIFICA(fsm_processa(&f, EV_DELTA_ACIMA, 1) == E7_TRANSITORIO);
    ate_estado(&f, E5_AVALIA_EVENTO);
    VERIFICA(fsm_processa(&f, EV_DELTA_CONFIRMADO, 1) == E8_EVENTO);
    ate_estado(&f, E5_AVALIA_EVENTO);
    VERIFICA(fsm_processa(&f, EV_PACOTE_PRONTO, 1) == E5_AVALIA_EVENTO);   /* nao se aplica */
}

/* ---------- E6, E7, E8 ---------- */

static void e6_pacote_pronto_vai_para_e10(void)
{
    fsm_t f;
    ate_estado(&f, E6_NORMAL);
    VERIFICA(fsm_processa(&f, EV_DELTA_ACIMA, 1) == E6_NORMAL);   /* so E5 decide */
    VERIFICA(fsm_processa(&f, EV_PACOTE_PRONTO, 2) == E10_ENVIO);
}

static void e7_confirmado_estabilizou_e_envio(void)
{
    fsm_t f;
    ate_estado(&f, E7_TRANSITORIO);
    VERIFICA(fsm_processa(&f, EV_DELTA_CONFIRMADO, 1) == E8_EVENTO);
    ate_estado(&f, E7_TRANSITORIO);
    VERIFICA(fsm_processa(&f, EV_ESTABILIZOU, 1) == E6_NORMAL);
    ate_estado(&f, E7_TRANSITORIO);
    VERIFICA(fsm_processa(&f, EV_PACOTE_PRONTO, 1) == E10_ENVIO);
    ate_estado(&f, E7_TRANSITORIO);
    VERIFICA(fsm_processa(&f, EV_RECONHECIDO, 1) == E7_TRANSITORIO);   /* 100/10 so vale em E8 */
}

static void e8_saidas_para_e6(void)
{
    const evento_t saidas[] = { EV_RECONHECIDO, EV_M_ESTAVEIS, EV_TIMEOUT_EVENTO };
    for (size_t i = 0; i < sizeof(saidas) / sizeof(saidas[0]); i++) {
        fsm_t f;
        ate_estado(&f, E8_EVENTO);
        VERIFICA(fsm_processa(&f, saidas[i], 1) == E6_NORMAL);
    }
    fsm_t f;
    ate_estado(&f, E8_EVENTO);
    VERIFICA(fsm_processa(&f, EV_ESTABILIZOU, 1) == E8_EVENTO);   /* precisa de M quadros */
    VERIFICA(fsm_processa(&f, EV_PACOTE_PRONTO, 2) == E10_ENVIO);
}

/* ---------- E9, E10 ---------- */

static void e9_so_sai_com_habilitado(void)
{
    fsm_t f;
    ate_e4(&f);
    fsm_processa(&f, EV_DESABILITADO, 1);
    VERIFICA(fsm_processa(&f, EV_QUADRO_PROCESSADO, 2) == E9_DESABILITADO);
    VERIFICA(fsm_processa(&f, EV_PACOTE_PRONTO, 3) == E9_DESABILITADO);
    VERIFICA(fsm_processa(&f, EV_HABILITADO, 4) == E4_MEDIDAS);
}

static void e9_inicia_desabilitado_pela_nvs(void)
{
    fsm_t f;
    inicia(&f, false);
    fsm_processa(&f, EV_LINK_OK, 1);
    fsm_processa(&f, EV_REFERENCIA_OK, 2);
    fsm_processa(&f, EV_CONEXOES_ABERTAS, 3);
    VERIFICA(fsm_processa(&f, EV_QUADRO_PROCESSADO, 4) == E9_DESABILITADO);
}

static void e10_envio_volta_para_e4(void)
{
    fsm_t f;
    ate_estado(&f, E10_ENVIO);
    VERIFICA(fsm_processa(&f, EV_QUADRO_PROCESSADO, 1) == E10_ENVIO);
    VERIFICA(fsm_processa(&f, EV_ENVIO_CONCLUIDO, 2) == E4_MEDIDAS);
}

/* ---------- gerais ---------- */

static void evento_invalido_nao_muda_nada(void)
{
    fsm_t f;
    ate_e4(&f);
    VERIFICA(fsm_processa(&f, FSM_N_EVENTOS, 1) == E4_MEDIDAS);
    VERIFICA(fsm_processa(&f, (evento_t)-1, 1) == E4_MEDIDAS);
    VERIFICA(g_n_log == 0);
}

static void log_registra_cada_transicao(void)
{
    fsm_t f;
    ate_e4(&f);
    fsm_processa(&f, EV_QUADRO_PROCESSADO, 100);
    fsm_processa(&f, EV_DELTA_NORMAL, 101);
    fsm_processa(&f, EV_DELTA_NORMAL, 102);   /* sem transicao: sem log */
    VERIFICA(g_n_log == 2);
    VERIFICA(g_log[1].anterior == E5_AVALIA_EVENTO && g_log[1].novo == E6_NORMAL);
    VERIFICA(g_log[1].evento == EV_DELTA_NORMAL && g_log[1].t_ms == 101);
}

static void classifica_transicoes_ciclicas(void)
{
    transicao_t ciclo = { .anterior = E4_MEDIDAS, .novo = E5_AVALIA_EVENTO };
    transicao_t evento = { .anterior = E5_AVALIA_EVENTO, .novo = E8_EVENTO };
    transicao_t rede = { .anterior = E4_MEDIDAS, .novo = E2_ERRO_REDE };
    transicao_t desab = { .anterior = E4_MEDIDAS, .novo = E9_DESABILITADO };
    VERIFICA(fsm_transicao_ciclica(&ciclo));
    VERIFICA(fsm_transicao_ciclica(&evento));
    VERIFICA(!fsm_transicao_ciclica(&rede));
    VERIFICA(!fsm_transicao_ciclica(&desab));
}

static void nomes_definidos(void)
{
    for (int e = 0; e < FSM_N_ESTADOS; e++) {
        VERIFICA(strcmp(fsm_estado_nome((estado_t)e), "?") != 0);
    }
    for (int ev = 0; ev < FSM_N_EVENTOS; ev++) {
        VERIFICA(strcmp(fsm_evento_nome((evento_t)ev), "?") != 0);
    }
    VERIFICA(strcmp(fsm_estado_nome(FSM_N_ESTADOS), "?") == 0);
}

int main(void)
{
    RODA(e1_comeca_sem_link_nem_referencia);
    RODA(e1_espera_a_referencia);
    RODA(e1_link_ok_vai_para_e3);
    RODA(e1_sem_link_vai_para_e2);
    RODA(e2_link_ok_volta_por_e1_ate_e3);
    RODA(e2_ignora_outros_eventos);
    RODA(e3_conexoes_abertas_vai_para_e4);
    RODA(e4_quadro_vai_para_e5);
    RODA(e4_link_caiu_vai_para_e2);
    RODA(e4_desabilitado_vai_para_e9);
    RODA(e4_aplica_condicoes_que_chegaram_em_outro_estado);
    RODA(e5_decide_e6_e7_e8);
    RODA(e6_pacote_pronto_vai_para_e10);
    RODA(e7_confirmado_estabilizou_e_envio);
    RODA(e8_saidas_para_e6);
    RODA(e9_so_sai_com_habilitado);
    RODA(e9_inicia_desabilitado_pela_nvs);
    RODA(e10_envio_volta_para_e4);
    RODA(evento_invalido_nao_muda_nada);
    RODA(log_registra_cada_transicao);
    RODA(classifica_transicoes_ciclicas);
    RODA(nomes_definidos);
    return RESULTADO();
}
