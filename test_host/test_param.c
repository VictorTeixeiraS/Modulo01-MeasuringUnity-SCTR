/*
 * test_param.c - validacao dos parametros do 100/11 (mu_param).
 * Valor invalido: retorna false com motivo e nao altera nada.
 */
#include <math.h>
#include <string.h>

#include "mu_param.h"
#include "teste.h"

static mu_param_t padrao(void)
{
    mu_param_t p = {
        .intervalo_envio_ms = 100, .habilitado = true,
        .canal_a_ganho = 1.0f, .canal_a_offset = 0.0f, .limiar_delta_i = 6.0f,
    };
    return p;
}

/* Aplica e confere que falhou sem alterar a struct */
static void rejeita(const char *nome, double valor, const char *trecho)
{
    mu_param_t p = padrao();
    mu_param_t antes = p;
    const char *motivo = NULL;
    VERIFICA(!mu_param_aplica(&p, nome, valor, &motivo));
    VERIFICA(memcmp(&p, &antes, sizeof(p)) == 0);
    VERIFICA(motivo != NULL && strstr(motivo, trecho) != NULL);
}

static void aceita_valores_validos(void)
{
    mu_param_t p = padrao();
    const char *motivo = NULL;
    VERIFICA(mu_param_aplica(&p, "intervaloEnvioMs", 50, &motivo) && p.intervalo_envio_ms == 50);
    VERIFICA(strcmp(motivo, "") == 0);
    VERIFICA(mu_param_aplica(&p, "intervaloEnvioMs", 1, &motivo) && p.intervalo_envio_ms == 1);
    VERIFICA(mu_param_aplica(&p, "intervaloEnvioMs", 100, &motivo) && p.intervalo_envio_ms == 100);
    VERIFICA(mu_param_aplica(&p, "habilitado", 0, &motivo) && !p.habilitado);
    VERIFICA(mu_param_aplica(&p, "habilitado", 1, &motivo) && p.habilitado);
    VERIFICA(mu_param_aplica(&p, "canalA.ganho", 1.05, &motivo));
    VERIFICA_PERTO(p.canal_a_ganho, 1.05f, 1e-6);
    VERIFICA(mu_param_aplica(&p, "canalA.offset", -0.3, &motivo));
    VERIFICA_PERTO(p.canal_a_offset, -0.3f, 1e-6);
    VERIFICA(mu_param_aplica(&p, "limiarDeltaI", 8.0, &motivo));
    VERIFICA_PERTO(p.limiar_delta_i, 8.0f, 1e-6);
    VERIFICA(mu_param_valido(&p));
}

static void intervalo_fora_da_faixa(void)
{
    rejeita("intervaloEnvioMs", 0, "fora de 1..100");
    rejeita("intervaloEnvioMs", 101, "fora de 1..100");
    rejeita("intervaloEnvioMs", -5, "fora de 1..100");
    rejeita("intervaloEnvioMs", 10.5, "inteiro");
}

static void habilitado_so_0_ou_1(void)
{
    rejeita("habilitado", 2, "0 ou 1");
    rejeita("habilitado", 0.5, "0 ou 1");
    rejeita("habilitado", -1, "0 ou 1");
}

static void ganho_offset_limiar_fora_da_faixa(void)
{
    rejeita("canalA.ganho", 0, "canalA.ganho");
    rejeita("canalA.ganho", -1, "canalA.ganho");
    rejeita("canalA.ganho", 11, "canalA.ganho");
    rejeita("canalA.offset", 100.5, "canalA.offset");
    rejeita("canalA.offset", -101, "canalA.offset");
    rejeita("limiarDeltaI", 0, "limiarDeltaI");
    rejeita("limiarDeltaI", 0.05, "limiarDeltaI");
    rejeita("limiarDeltaI", 150, "limiarDeltaI");
}

static void nome_desconhecido_ou_valor_nao_finito(void)
{
    rejeita("canalB.ganho", 1, "desconhecido");
    rejeita("IntervaloEnvioMs", 50, "desconhecido");   /* diferencia maiusculas */
    rejeita("", 1, "desconhecido");
    rejeita("limiarDeltaI", NAN, "nao finito");
    rejeita("limiarDeltaI", INFINITY, "nao finito");

    mu_param_t p = padrao();
    const char *motivo;
    VERIFICA(!mu_param_aplica(&p, NULL, 1, &motivo));
}

static void valida_struct_inteira(void)
{
    mu_param_t p = padrao();
    VERIFICA(mu_param_valido(&p));
    p.intervalo_envio_ms = 0;
    VERIFICA(!mu_param_valido(&p));
    p = padrao();
    p.limiar_delta_i = NAN;
    VERIFICA(!mu_param_valido(&p));
    VERIFICA(!mu_param_valido(NULL));
}

int main(void)
{
    RODA(aceita_valores_validos);
    RODA(intervalo_fora_da_faixa);
    RODA(habilitado_so_0_ou_1);
    RODA(ganho_offset_limiar_fora_da_faixa);
    RODA(nome_desconhecido_ou_valor_nao_finito);
    RODA(valida_struct_inteira);
    return RESULTADO();
}
