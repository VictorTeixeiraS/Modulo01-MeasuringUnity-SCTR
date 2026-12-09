/*
 * fila_envio.h - fila limitada de pacotes de UMA conexao, com politica de descarte.
 * C puro (testado em test_host/). Usada so pela net_tx_task (sem lock).
 *
 * Fila cheia ao inserir:
 *   1. descarta o 99/1 mais antigo;
 *   2. se nao houver 99/1, descarta o 1/1 mais antigo;
 *   3. se o novo for 99/1 ou 1/1 e so houver 99/2/100/12, descarta o novo;
 *   4. se o novo for 99/2 ou 100/12 e a fila so tiver 99/2/100/12, descarta o
 *      99/2 mais antigo e conta em 'descartes_99_2' (receptor parado ha muito
 *      tempo; o contrato nao tem saida melhor sem memoria infinita).
 * Um 99/2 nunca e descartado em favor de um 99/1 ou 1/1.
 */
#ifndef FILA_ENVIO_H
#define FILA_ENVIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "proto.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FILA_ENVIO_CAP  16

typedef enum {
    PKT_1_1 = 0,
    PKT_99_1,
    PKT_99_2,
    PKT_100_12,
    PKT_N_TIPOS
} pkt_tipo_t;

typedef struct {
    pkt_tipo_t tipo;
    uint16_t   len;
    char       dados[PROTO_MAX_LINHA];
} fila_item_t;

typedef struct {
    fila_item_t item[FILA_ENVIO_CAP];
    size_t      ini;     /* indice do mais antigo */
    size_t      n;
    uint32_t    descartes[PKT_N_TIPOS];
} fila_envio_t;

typedef enum {
    FILA_OK = 0,             /* inserido sem descarte */
    FILA_DESCARTOU_ANTIGO,   /* inserido; um item antigo saiu */
    FILA_DESCARTOU_NOVO,     /* novo nao inserido */
    FILA_ERRO                /* parametros invalidos */
} fila_resultado_t;

void fila_init(fila_envio_t *f);

/* Copia o pacote para a fila; 'descartado' (opcional) recebe o tipo que saiu */
fila_resultado_t fila_insere(fila_envio_t *f, pkt_tipo_t tipo, const char *dados, size_t len,
                             pkt_tipo_t *descartado);

/* Mais antigo, ou NULL se vazia */
const fila_item_t *fila_frente(const fila_envio_t *f);
void fila_remove_frente(fila_envio_t *f);

static inline size_t fila_tamanho(const fila_envio_t *f) { return f->n; }

#ifdef __cplusplus
}
#endif

#endif /* FILA_ENVIO_H */
