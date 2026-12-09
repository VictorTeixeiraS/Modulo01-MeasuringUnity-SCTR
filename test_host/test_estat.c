/*
 * test_estat.c - minimo, mediana, p99 e maximo (posto mais proximo).
 */
#include "estat.h"
#include "teste.h"

static uint32_t g_v[1000];

static void um_elemento(void)
{
    uint32_t v[1] = { 42 };
    estat_resumo_t r;
    VERIFICA(estat_resume(v, 1, &r));
    VERIFICA(r.n == 1 && r.min == 42 && r.mediana == 42 && r.p99 == 42 && r.max == 42);
}

static void vazio_falha(void)
{
    estat_resumo_t r;
    uint32_t v[1] = { 1 };
    VERIFICA(!estat_resume(v, 0, &r));
    VERIFICA(!estat_resume(NULL, 3, &r));
    VERIFICA(estat_percentil(v, 0, 0.5) == 0);
}

static void cem_valores_fora_de_ordem(void)
{
    /* 1..100 embaralhado: mediana = 50, p99 = 99 */
    for (uint32_t i = 0; i < 100; i++) {
        g_v[i] = ((i * 37u) % 100u) + 1u;
    }
    estat_resumo_t r;
    VERIFICA(estat_resume(g_v, 100, &r));
    VERIFICA(r.min == 1 && r.max == 100);
    VERIFICA(r.mediana == 50);
    VERIFICA(r.p99 == 99);
    for (int i = 1; i < 100; i++) {
        VERIFICA(g_v[i - 1] <= g_v[i]);   /* ficou ordenado */
    }
}

static void mil_valores_com_cauda(void)
{
    /* 990 amostras de 2000 us e 10 de 50000 us: p99 ainda na massa, maximo na cauda */
    for (int i = 0; i < 1000; i++) {
        g_v[i] = (i % 100 == 7) ? 50000u : 2000u;
    }
    estat_resumo_t r;
    VERIFICA(estat_resume(g_v, 1000, &r));
    VERIFICA(r.mediana == 2000);
    VERIFICA(r.p99 == 2000);   /* posto 990 */
    VERIFICA(r.max == 50000);
    /* com 11 amostras na cauda o p99 cai nela */
    g_v[0] = 50000u;
    VERIFICA(estat_resume(g_v, 1000, &r));
    VERIFICA(r.p99 == 50000);
}

static void par_usa_posto_inferior(void)
{
    uint32_t v[4] = { 40, 10, 30, 20 };
    estat_resumo_t r;
    VERIFICA(estat_resume(v, 4, &r));
    VERIFICA(r.mediana == 20);   /* ceil(0.5 * 4) = 2 -> v[1] */
    VERIFICA(r.p99 == 40);
}

int main(void)
{
    RODA(um_elemento);
    RODA(vazio_falha);
    RODA(cem_valores_fora_de_ordem);
    RODA(mil_valores_com_cauda);
    RODA(par_usa_posto_inferior);
    return RESULTADO();
}
