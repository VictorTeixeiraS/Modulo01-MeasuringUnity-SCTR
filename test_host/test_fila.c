/*
 * test_fila.c - fila por conexao: limite e politica de descarte.
 * Fila cheia descarta o 99/1 mais antigo, nunca um 99/2.
 */
#include <stdio.h>
#include <string.h>

#include "fila_envio.h"
#include "teste.h"

static fila_envio_t g_f;   /* grande (16 x 512 B): fora da pilha */

/* Insere um pacote cujo texto identifica tipo e numero, ex. "99/1#3" */
static fila_resultado_t poe(fila_envio_t *f, pkt_tipo_t tipo, int n, pkt_tipo_t *saiu)
{
    static const char *const NOME[PKT_N_TIPOS] = { "1/1", "99/1", "99/2", "100/12" };
    char txt[32];
    int len = snprintf(txt, sizeof(txt), "%s#%d\n", NOME[tipo], n);
    return fila_insere(f, tipo, txt, (size_t)len, saiu);
}

/* Confere o conteudo da frente e remove */
static void tira(fila_envio_t *f, const char *esperado)
{
    const fila_item_t *it = fila_frente(f);
    VERIFICA(it != NULL);
    if (it == NULL) {
        return;
    }
    size_t n = strlen(esperado);
    VERIFICA(it->len == n && memcmp(it->dados, esperado, n) == 0);
    if (it->len != n || memcmp(it->dados, esperado, n) != 0) {
        printf("    frente: %.*s (esperado %s)", (int)it->len, it->dados, esperado);
    }
    fila_remove_frente(f);
}

static void fifo_simples(void)
{
    fila_init(&g_f);
    VERIFICA(fila_frente(&g_f) == NULL);
    VERIFICA(poe(&g_f, PKT_99_1, 1, NULL) == FILA_OK);
    VERIFICA(poe(&g_f, PKT_1_1, 2, NULL) == FILA_OK);
    VERIFICA(poe(&g_f, PKT_99_2, 3, NULL) == FILA_OK);
    VERIFICA(fila_tamanho(&g_f) == 3);
    tira(&g_f, "99/1#1\n");
    tira(&g_f, "1/1#2\n");
    tira(&g_f, "99/2#3\n");
    VERIFICA(fila_tamanho(&g_f) == 0);
    fila_remove_frente(&g_f);   /* vazia: nao faz nada */
    VERIFICA(fila_tamanho(&g_f) == 0);
}

static void cheia_de_99_1_descarta_o_mais_antigo(void)
{
    fila_init(&g_f);
    for (int i = 0; i < FILA_ENVIO_CAP; i++) {
        VERIFICA(poe(&g_f, PKT_99_1, i, NULL) == FILA_OK);
    }
    pkt_tipo_t saiu = PKT_N_TIPOS;
    VERIFICA(poe(&g_f, PKT_99_1, 100, &saiu) == FILA_DESCARTOU_ANTIGO);
    VERIFICA(saiu == PKT_99_1);
    VERIFICA(fila_tamanho(&g_f) == FILA_ENVIO_CAP);
    VERIFICA(g_f.descartes[PKT_99_1] == 1);
    tira(&g_f, "99/1#1\n");   /* o #0 saiu */
}

static void descarta_99_1_no_meio_e_preserva_ordem(void)
{
    fila_init(&g_f);
    /* 99/2, 99/1, depois so 99/2 ate encher */
    poe(&g_f, PKT_99_2, 0, NULL);
    poe(&g_f, PKT_99_1, 1, NULL);
    for (int i = 2; i < FILA_ENVIO_CAP; i++) {
        poe(&g_f, PKT_99_2, i, NULL);
    }
    pkt_tipo_t saiu;
    VERIFICA(poe(&g_f, PKT_99_2, 99, &saiu) == FILA_DESCARTOU_ANTIGO);
    VERIFICA(saiu == PKT_99_1);
    VERIFICA(g_f.descartes[PKT_99_2] == 0);
    tira(&g_f, "99/2#0\n");
    tira(&g_f, "99/2#2\n");   /* o 99/1#1 saiu; a ordem dos demais se mantem */
    tira(&g_f, "99/2#3\n");
}

static void nunca_descarta_99_2_por_99_1(void)
{
    fila_init(&g_f);
    for (int i = 0; i < FILA_ENVIO_CAP; i++) {
        poe(&g_f, PKT_99_2, i, NULL);
    }
    pkt_tipo_t saiu;
    VERIFICA(poe(&g_f, PKT_99_1, 50, &saiu) == FILA_DESCARTOU_NOVO);
    VERIFICA(saiu == PKT_99_1);
    VERIFICA(poe(&g_f, PKT_1_1, 51, &saiu) == FILA_DESCARTOU_NOVO);
    VERIFICA(saiu == PKT_1_1);
    VERIFICA(g_f.descartes[PKT_99_2] == 0);
    tira(&g_f, "99/2#0\n");   /* nenhum 99/2 saiu */
}

static void sem_99_1_descarta_1_1_antes_de_99_2(void)
{
    fila_init(&g_f);
    poe(&g_f, PKT_99_2, 0, NULL);
    poe(&g_f, PKT_1_1, 1, NULL);
    for (int i = 2; i < FILA_ENVIO_CAP; i++) {
        poe(&g_f, PKT_99_2, i, NULL);
    }
    pkt_tipo_t saiu;
    VERIFICA(poe(&g_f, PKT_99_2, 99, &saiu) == FILA_DESCARTOU_ANTIGO);
    VERIFICA(saiu == PKT_1_1);
    tira(&g_f, "99/2#0\n");
    tira(&g_f, "99/2#2\n");
}

static void so_99_2_e_chega_99_2_descarta_o_99_2_mais_antigo(void)
{
    fila_init(&g_f);
    for (int i = 0; i < FILA_ENVIO_CAP; i++) {
        poe(&g_f, PKT_99_2, i, NULL);
    }
    pkt_tipo_t saiu;
    VERIFICA(poe(&g_f, PKT_99_2, 99, &saiu) == FILA_DESCARTOU_ANTIGO);
    VERIFICA(saiu == PKT_99_2);
    VERIFICA(g_f.descartes[PKT_99_2] == 1);   /* contado como caso critico */
    tira(&g_f, "99/2#1\n");
}

static void preserva_100_12_quando_ha_99_2(void)
{
    fila_init(&g_f);
    poe(&g_f, PKT_100_12, 0, NULL);
    for (int i = 1; i < FILA_ENVIO_CAP; i++) {
        poe(&g_f, PKT_99_2, i, NULL);
    }
    pkt_tipo_t saiu;
    VERIFICA(poe(&g_f, PKT_99_2, 99, &saiu) == FILA_DESCARTOU_ANTIGO);
    VERIFICA(saiu == PKT_99_2);
    tira(&g_f, "100/12#0\n");   /* a resposta ao 100/11 ficou */
    tira(&g_f, "99/2#2\n");
}

static void circular_sem_perder_dados(void)
{
    fila_init(&g_f);
    for (int volta = 0; volta < 3 * FILA_ENVIO_CAP; volta++) {
        VERIFICA(poe(&g_f, PKT_99_1, volta, NULL) == FILA_OK);
        char esp[32];
        snprintf(esp, sizeof(esp), "99/1#%d\n", volta);
        tira(&g_f, esp);
    }
    VERIFICA(fila_tamanho(&g_f) == 0);
}

static void parametros_invalidos(void)
{
    fila_init(&g_f);
    char grande[PROTO_MAX_LINHA + 1];
    memset(grande, 'x', sizeof(grande));
    VERIFICA(fila_insere(&g_f, PKT_99_1, grande, sizeof(grande), NULL) == FILA_ERRO);
    VERIFICA(fila_insere(&g_f, PKT_99_1, "x", 0, NULL) == FILA_ERRO);
    VERIFICA(fila_insere(&g_f, PKT_99_1, NULL, 1, NULL) == FILA_ERRO);
    VERIFICA(fila_insere(&g_f, PKT_N_TIPOS, "x", 1, NULL) == FILA_ERRO);
    VERIFICA(fila_tamanho(&g_f) == 0);
}

int main(void)
{
    RODA(fifo_simples);
    RODA(cheia_de_99_1_descarta_o_mais_antigo);
    RODA(descarta_99_1_no_meio_e_preserva_ordem);
    RODA(nunca_descarta_99_2_por_99_1);
    RODA(sem_99_1_descarta_1_1_antes_de_99_2);
    RODA(so_99_2_e_chega_99_2_descarta_o_99_2_mais_antigo);
    RODA(preserva_100_12_quando_ha_99_2);
    RODA(circular_sem_perder_dados);
    RODA(parametros_invalidos);
    return RESULTADO();
}
