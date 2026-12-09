/*
 * mu_param.c - validacao dos parametros do 100/11 (C puro).
 */
#include "mu_param.h"

#include <math.h>

/* __builtin_isfinite evita a conversao double -> float do isfinite da MinGW */
#if defined(__GNUC__)
#define FINITO(x) __builtin_isfinite(x)
#else
#define FINITO(x) isfinite(x)
#endif
#include <stddef.h>
#include <string.h>

static bool inteiro(double v)
{
    return FINITO(v) && v == floor(v);
}

bool mu_param_aplica(mu_param_t *p, const char *nome, double valor, const char **motivo)
{
    const char *m = NULL;
    mu_param_t novo = *p;

    if (nome == NULL) {
        m = "parametro ausente";
    } else if (!FINITO(valor)) {
        m = "valor nao finito";
    } else if (strcmp(nome, "intervaloEnvioMs") == 0) {
        if (!inteiro(valor)) {
            m = "intervaloEnvioMs deve ser inteiro";
        } else if (valor < MU_PARAM_INTERVALO_MIN_MS || valor > MU_PARAM_INTERVALO_MAX_MS) {
            m = "intervaloEnvioMs fora de 1..100";
        } else {
            novo.intervalo_envio_ms = (int)valor;
        }
    } else if (strcmp(nome, "habilitado") == 0) {
        if (valor != 0.0 && valor != 1.0) {
            m = "habilitado deve ser 0 ou 1";
        } else {
            novo.habilitado = (valor == 1.0);
        }
    } else if (strcmp(nome, "canalA.ganho") == 0) {
        if (valor < (double)MU_PARAM_GANHO_MIN || valor > (double)MU_PARAM_GANHO_MAX) {
            m = "canalA.ganho fora de 0.01..10";
        } else {
            novo.canal_a_ganho = (float)valor;
        }
    } else if (strcmp(nome, "canalA.offset") == 0) {
        if (fabs(valor) > (double)MU_PARAM_OFFSET_MAX_A) {
            m = "canalA.offset fora de -100..100 A";
        } else {
            novo.canal_a_offset = (float)valor;
        }
    } else if (strcmp(nome, "limiarDeltaI") == 0) {
        if (valor < (double)MU_PARAM_LIMIAR_MIN_A || valor > (double)MU_PARAM_LIMIAR_MAX_A) {
            m = "limiarDeltaI fora de 0.1..100 A";
        } else {
            novo.limiar_delta_i = (float)valor;
        }
    } else {
        m = "parametro desconhecido";
    }

    if (motivo != NULL) {
        *motivo = (m != NULL) ? m : "";
    }
    if (m != NULL) {
        return false;
    }
    *p = novo;
    return true;
}

bool mu_param_valido(const mu_param_t *p)
{
    return p != NULL &&
           p->intervalo_envio_ms >= MU_PARAM_INTERVALO_MIN_MS &&
           p->intervalo_envio_ms <= MU_PARAM_INTERVALO_MAX_MS &&
           FINITO(p->canal_a_ganho) &&
           p->canal_a_ganho >= MU_PARAM_GANHO_MIN && p->canal_a_ganho <= MU_PARAM_GANHO_MAX &&
           FINITO(p->canal_a_offset) && fabsf(p->canal_a_offset) <= MU_PARAM_OFFSET_MAX_A &&
           FINITO(p->limiar_delta_i) &&
           p->limiar_delta_i >= MU_PARAM_LIMIAR_MIN_A && p->limiar_delta_i <= MU_PARAM_LIMIAR_MAX_A;
}
