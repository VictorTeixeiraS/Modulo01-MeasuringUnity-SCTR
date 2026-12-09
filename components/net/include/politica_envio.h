/*
 * politica_envio.h - prazos de envio por destino (C puro, testado em test_host/).
 *
 * Usado pelo tx_scheduler (Core 1) para decidir, a cada 1 ms, para quais
 * conexoes o pacote do modo atual deve sair. Sem lock, sem malloc.
 *
 * Regra do contrato desde 29/11/2026 (CLAUDE.md, secao 7): no modo evento, 99/2 a
 * cada 1 ms para a 5200 e a cada 10 ms para a 5300 e a 5400 (MU_EVENTO_TAXA_POR_DESTINO,
 * ligada por padrao). Ver docs/taxa_99_2_por_destino.md.
 */
#ifndef POLITICA_ENVIO_H
#define POLITICA_ENVIO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define POL_N_DEST  3   /* 0 = 5200, 1 = 5300, 2 = 5400 (mesma ordem de net_dest_t) */

typedef struct {
    uint16_t periodo_ms[POL_N_DEST];
    int64_t  ultimo_ms[POL_N_DEST];
    bool     pendente[POL_N_DEST];   /* envia no proximo tick (inicio do modo) */
} politica_envio_t;

/* Periodos em ms (>= 1); todos os destinos saem no primeiro tick */
void politica_init(politica_envio_t *p, const uint16_t periodo_ms[POL_N_DEST]);

/* Ao entrar no modo (ex.: primeiro 99/2): todos os destinos saem no proximo tick */
void politica_reinicia(politica_envio_t *p);

/*
 * Mascara (bit d = destino d) dos destinos cujo prazo venceu em agora_ms; marca o
 * envio. O proximo prazo e ultimo + periodo (sem deriva); se atrasou mais de um
 * periodo, recomeca de agora_ms (sem rajada para recuperar).
 */
uint8_t politica_vencidos(politica_envio_t *p, int64_t agora_ms);

/* Periodos do modo evento conforme a configuracao (C puro: recebe os valores) */
void politica_periodos_evento(bool por_destino, uint16_t periodo_5200_ms,
                              uint16_t periodo_outros_ms, uint16_t out[POL_N_DEST]);

#ifdef __cplusplus
}
#endif

#endif /* POLITICA_ENVIO_H */
