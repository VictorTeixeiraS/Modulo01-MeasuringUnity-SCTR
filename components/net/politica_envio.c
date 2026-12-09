/*
 * politica_envio.c - prazos de envio por destino (C puro).
 */
#include "politica_envio.h"

#include <stddef.h>

#define PERIODO_CONTRATO_EVENTO_MS  1

void politica_init(politica_envio_t *p, const uint16_t periodo_ms[POL_N_DEST])
{
    for (size_t d = 0; d < POL_N_DEST; d++) {
        p->periodo_ms[d] = (periodo_ms[d] == 0u) ? 1u : periodo_ms[d];
        p->ultimo_ms[d] = 0;
        p->pendente[d] = true;
    }
}

void politica_reinicia(politica_envio_t *p)
{
    for (size_t d = 0; d < POL_N_DEST; d++) {
        p->pendente[d] = true;
    }
}

uint8_t politica_vencidos(politica_envio_t *p, int64_t agora_ms)
{
    uint8_t mascara = 0;
    for (size_t d = 0; d < POL_N_DEST; d++) {
        int64_t periodo = p->periodo_ms[d];
        if (p->pendente[d]) {
            p->pendente[d] = false;
            p->ultimo_ms[d] = agora_ms;
            mascara |= (uint8_t)(1u << d);
            continue;
        }
        if (agora_ms - p->ultimo_ms[d] >= periodo) {
            p->ultimo_ms[d] += periodo;
            if (agora_ms - p->ultimo_ms[d] >= periodo) {
                p->ultimo_ms[d] = agora_ms;   /* atraso de mais de um periodo: sem rajada */
            }
            mascara |= (uint8_t)(1u << d);
        }
    }
    return mascara;
}

void politica_periodos_evento(bool por_destino, uint16_t periodo_5200_ms,
                              uint16_t periodo_outros_ms, uint16_t out[POL_N_DEST])
{
    if (!por_destino) {
        for (size_t d = 0; d < POL_N_DEST; d++) {
            out[d] = PERIODO_CONTRATO_EVENTO_MS;
        }
        return;
    }
    out[0] = (periodo_5200_ms == 0u) ? 1u : periodo_5200_ms;
    out[1] = (periodo_outros_ms == 0u) ? 1u : periodo_outros_ms;
    out[2] = out[1];
}
