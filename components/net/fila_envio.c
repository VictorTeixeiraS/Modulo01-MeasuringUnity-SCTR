/*
 * fila_envio.c - fila circular limitada com descarte por tipo (C puro).
 */
#include "fila_envio.h"

#include <string.h>

void fila_init(fila_envio_t *f)
{
    f->ini = 0;
    f->n = 0;
    memset(f->descartes, 0, sizeof(f->descartes));
}

static size_t pos(const fila_envio_t *f, size_t i)
{
    return (f->ini + i) % FILA_ENVIO_CAP;
}

/* Indice logico (0 = mais antigo) do primeiro item do tipo, ou FILA_ENVIO_CAP */
static size_t procura(const fila_envio_t *f, pkt_tipo_t tipo)
{
    for (size_t i = 0; i < f->n; i++) {
        if (f->item[pos(f, i)].tipo == tipo) {
            return i;
        }
    }
    return FILA_ENVIO_CAP;
}

/* Remove o item de indice logico i, preservando a ordem dos demais */
static void remove_em(fila_envio_t *f, size_t i)
{
    for (size_t k = i; k + 1 < f->n; k++) {
        f->item[pos(f, k)] = f->item[pos(f, k + 1)];
    }
    f->n--;
}

fila_resultado_t fila_insere(fila_envio_t *f, pkt_tipo_t tipo, const char *dados, size_t len,
                             pkt_tipo_t *descartado)
{
    if (f == NULL || dados == NULL || len == 0 || len > PROTO_MAX_LINHA || (unsigned)tipo >= PKT_N_TIPOS) {
        return FILA_ERRO;
    }

    fila_resultado_t r = FILA_OK;
    if (f->n == FILA_ENVIO_CAP) {
        size_t i = procura(f, PKT_99_1);
        if (i == FILA_ENVIO_CAP) {
            i = procura(f, PKT_1_1);
        }
        if (i == FILA_ENVIO_CAP) {
            if (tipo == PKT_99_1 || tipo == PKT_1_1) {
                f->descartes[tipo]++;
                if (descartado != NULL) {
                    *descartado = tipo;
                }
                return FILA_DESCARTOU_NOVO;
            }
            i = procura(f, PKT_99_2);
            if (i == FILA_ENVIO_CAP) {
                i = 0;   /* so 100/12: descarta o mais antigo */
            }
        }
        pkt_tipo_t saiu = f->item[pos(f, i)].tipo;
        f->descartes[saiu]++;
        if (descartado != NULL) {
            *descartado = saiu;
        }
        remove_em(f, i);
        r = FILA_DESCARTOU_ANTIGO;
    }

    fila_item_t *it = &f->item[pos(f, f->n)];
    it->tipo = tipo;
    it->len = (uint16_t)len;
    memcpy(it->dados, dados, len);
    f->n++;
    return r;
}

const fila_item_t *fila_frente(const fila_envio_t *f)
{
    return (f->n > 0) ? &f->item[f->ini] : NULL;
}

void fila_remove_frente(fila_envio_t *f)
{
    if (f->n > 0) {
        f->ini = (f->ini + 1) % FILA_ENVIO_CAP;
        f->n--;
    }
}
