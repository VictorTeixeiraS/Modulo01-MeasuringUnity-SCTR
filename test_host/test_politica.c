/*
 * test_politica.c - prazos de envio por destino (99/2 do modo evento).
 */
#include "politica_envio.h"
#include "teste.h"

/* Conta quantas vezes cada destino saiu em 'duracao' ms, um tick por ms */
static void conta_envios(politica_envio_t *p, int64_t t0, int duracao, int n[POL_N_DEST])
{
    for (int d = 0; d < POL_N_DEST; d++) {
        n[d] = 0;
    }
    for (int t = 0; t < duracao; t++) {
        uint8_t m = politica_vencidos(p, t0 + t);
        for (int d = 0; d < POL_N_DEST; d++) {
            if (m & (1u << d)) {
                n[d]++;
            }
        }
    }
}

static void padrao_do_contrato_1_ms_para_todos(void)
{
    uint16_t per[POL_N_DEST];
    politica_periodos_evento(false, 1, 10, per);
    VERIFICA(per[0] == 1 && per[1] == 1 && per[2] == 1);   /* opcao desligada ignora os valores */

    politica_envio_t p;
    politica_init(&p, per);
    int n[POL_N_DEST];
    conta_envios(&p, 1000, 100, n);
    VERIFICA(n[0] == 100 && n[1] == 100 && n[2] == 100);
}

static void opcao_por_destino_1_ms_e_10_ms(void)
{
    uint16_t per[POL_N_DEST];
    politica_periodos_evento(true, 1, 10, per);
    VERIFICA(per[0] == 1 && per[1] == 10 && per[2] == 10);

    politica_envio_t p;
    politica_init(&p, per);
    int n[POL_N_DEST];
    conta_envios(&p, 5000, 100, n);
    VERIFICA(n[0] == 100);   /* 5200: todo ms */
    VERIFICA(n[1] == 10);    /* 5300: t = 0, 10, ..., 90 */
    VERIFICA(n[2] == 10);
}

static void primeiro_tick_sai_para_todos(void)
{
    uint16_t per[POL_N_DEST] = { 1, 10, 10 };
    politica_envio_t p;
    politica_init(&p, per);
    VERIFICA(politica_vencidos(&p, 700) == 0x7);
    VERIFICA(politica_vencidos(&p, 701) == 0x1);
    VERIFICA(politica_vencidos(&p, 709) == 0x1);
    VERIFICA(politica_vencidos(&p, 710) == 0x7);
}

static void reinicia_no_inicio_do_evento(void)
{
    uint16_t per[POL_N_DEST] = { 1, 10, 10 };
    politica_envio_t p;
    politica_init(&p, per);
    (void)politica_vencidos(&p, 100);
    (void)politica_vencidos(&p, 103);
    politica_reinicia(&p);   /* novo evento: o primeiro 99/2 sai para todos ja */
    VERIFICA(politica_vencidos(&p, 104) == 0x7);
    VERIFICA(politica_vencidos(&p, 105) == 0x1);
}

static void atraso_longo_nao_gera_rajada(void)
{
    uint16_t per[POL_N_DEST] = { 1, 10, 10 };
    politica_envio_t p;
    politica_init(&p, per);
    (void)politica_vencidos(&p, 0);
    /* Tarefa atrasou 50 ms: sai uma vez e recomeca, sem 50 envios seguidos */
    VERIFICA(politica_vencidos(&p, 50) == 0x7);
    VERIFICA(politica_vencidos(&p, 50) == 0x0);
    VERIFICA(politica_vencidos(&p, 51) == 0x1);
    VERIFICA(politica_vencidos(&p, 60) == 0x7);
}

static void sem_deriva_com_tick_irregular(void)
{
    /* Ticks em 0, 11, 20, 31, 40: periodo 10 mantem a grade 0, 10, 20, 30, 40 */
    uint16_t per[POL_N_DEST] = { 10, 10, 10 };
    politica_envio_t p;
    politica_init(&p, per);
    VERIFICA(politica_vencidos(&p, 0) == 0x7);
    VERIFICA(politica_vencidos(&p, 11) == 0x7);
    VERIFICA(politica_vencidos(&p, 20) == 0x7);
    VERIFICA(politica_vencidos(&p, 29) == 0x0);
    VERIFICA(politica_vencidos(&p, 31) == 0x7);
    VERIFICA(politica_vencidos(&p, 40) == 0x7);
}

static void periodo_zero_vira_1_ms(void)
{
    uint16_t per[POL_N_DEST];
    politica_periodos_evento(true, 0, 0, per);
    VERIFICA(per[0] == 1 && per[1] == 1 && per[2] == 1);
    uint16_t zeros[POL_N_DEST] = { 0, 0, 0 };
    politica_envio_t p;
    politica_init(&p, zeros);
    VERIFICA(p.periodo_ms[0] == 1 && p.periodo_ms[2] == 1);
}

int main(void)
{
    RODA(padrao_do_contrato_1_ms_para_todos);
    RODA(opcao_por_destino_1_ms_e_10_ms);
    RODA(primeiro_tick_sai_para_todos);
    RODA(reinicia_no_inicio_do_evento);
    RODA(atraso_longo_nao_gera_rajada);
    RODA(sem_deriva_com_tick_irregular);
    RODA(periodo_zero_vira_1_ms);
    return RESULTADO();
}
