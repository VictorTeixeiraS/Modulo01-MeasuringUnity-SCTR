/*
 * mu_param.h - parametros alteraveis pelo 100/11 e sua validacao.
 * C puro (testado em test_host/). A persistencia e a troca atomica ficam em mu_config.
 */
#ifndef MU_PARAM_H
#define MU_PARAM_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Faixas aceitas. intervaloEnvioMs <= 100 vem do contrato; as demais sao provisorias. */
#define MU_PARAM_INTERVALO_MIN_MS   1
#define MU_PARAM_INTERVALO_MAX_MS   100
#define MU_PARAM_GANHO_MIN          0.01f
#define MU_PARAM_GANHO_MAX          10.0f
#define MU_PARAM_OFFSET_MAX_A       100.0f    /* |offset| */
#define MU_PARAM_LIMIAR_MIN_A       0.1f
#define MU_PARAM_LIMIAR_MAX_A       100.0f    /* fundo de escala do TC */

typedef struct {
    int   intervalo_envio_ms;   /* ms, modo normal */
    bool  habilitado;
    float canal_a_ganho;        /* adimensional */
    float canal_a_offset;       /* A */
    float limiar_delta_i;       /* A */
} mu_param_t;

/*
 * Valida e aplica 'valor' ao parametro 'nome' (nomes do 100/11:
 * intervaloEnvioMs, habilitado, canalA.ganho, canalA.offset, limiarDeltaI).
 * Invalido: retorna false, preenche 'motivo' e NAO altera *p.
 */
bool mu_param_aplica(mu_param_t *p, const char *nome, double valor, const char **motivo);

/* Confere todos os campos (usado ao carregar da NVS) */
bool mu_param_valido(const mu_param_t *p);

#ifdef __cplusplus
}
#endif

#endif /* MU_PARAM_H */
