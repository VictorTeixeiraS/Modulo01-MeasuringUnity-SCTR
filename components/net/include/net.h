/*
 * net.h - Wi-Fi, SNTP, clientes TCP (5200/5300/5400), servidor 5100 e envio.
 * Regra: tudo aqui roda no Core 0, exceto tx_scheduler (Core 1, nao bloqueante).
 */
#ifndef NET_H
#define NET_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "fila_envio.h"
#include "politica_envio.h"
#include "proto.h"
#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NET_DEST_M2 = 0,   /* 5200 Protecao */
    NET_DEST_M3,       /* 5300 Supervisorio */
    NET_DEST_M4,       /* 5400 Filtros */
    NET_N_DEST
} net_dest_t;

#define NET_DEST_BIT(d)       ((uint8_t)(1u << (d)))
#define NET_DEST_RECEPTORES   ((uint8_t)(NET_DEST_BIT(NET_DEST_M2) | NET_DEST_BIT(NET_DEST_M3) | NET_DEST_BIT(NET_DEST_M4)))
#define NET_DEST_CMD          ((uint8_t)(1u << 3))   /* clientes da porta 5100 (so 1/1) */

#define NET_RECEPTOR_PERDIDO_MS  3000   /* sem nenhum pacote recebido: fecha e reconecta */

/*
 * Pedido de envio. Os produtores (tx_scheduler no Core 1; conn_manager e cmd_server
 * no Core 0) so descrevem o pacote; a net_tx_task (Core 0, unico consumidor)
 * atribui seq e ts, monta o JSON e distribui nas filas por conexao. Assim:
 *   - nenhum produtor usa mutex (regra do Core 1);
 *   - o seq sai estritamente crescente em todas as conexoes, sem inversao entre nucleos;
 *   - um pedido descartado (fila cheia, relogio invalido) nao consome seq.
 */
typedef struct {
    pkt_tipo_t tipo;
    uint8_t    destinos;      /* mascara de NET_DEST_BIT / NET_DEST_CMD */
    bool       primeiro_99_2; /* baixa DBG_MEAS antes do envio */
    union {
        struct {
            proto_medida_t m;               /* 99/1 e 99/2 */
            int64_t        ts_deteccao_ms;  /* 99/2: epoch ms UTC */
            char           fases[4];        /* 99/2: ex. "A" */
        } medida;
        struct {
            char id_requisicao[PROTO_MAX_ID_JSON];   /* 100/12: como veio no 100/11 */
            bool aceito;
            char motivo[PROTO_MAX_MOTIVO];
        } resposta;
    } u;
} net_pedido_t;

/* Cria filas e estruturas. Chamar antes das tarefas. */
esp_err_t net_init(void);

/* Wi-Fi em modo estacao, WIFI_PS_NONE, reconexao automatica */
esp_err_t net_wifi_init(void);
bool      net_link_ok(void);

/* SNTP; o relogio so e valido apos a primeira sincronizacao */
esp_err_t net_sntp_init(void);
bool      net_relogio_valido(void);
int64_t   net_agora_ms(void);   /* epoch ms UTC */

/* true se a conexao com o receptor esta estabelecida */
bool net_conectado(net_dest_t d);

/* Mascara NET_DEST_BIT dos receptores conectados */
uint8_t net_receptores_conectados(void);

/*
 * Entrega um pedido a net_tx_task. Nao bloqueia, nao usa mutex: pode ser chamada
 * de qualquer tarefa, inclusive no Core 1. Retorna false se a entrada estiver cheia.
 */
bool net_pede(const net_pedido_t *p);

/*
 * Periodos do 99/2 por destino (ms), na ordem de net_dest_t. Regra do contrato desde
 * 29/11/2026 (MU_EVENTO_TAXA_POR_DESTINO, ligada por padrao): 1 ms para a 5200 e 10 ms
 * para a 5300 e a 5400. Desligada, volta a 1 ms para todos (so para comparacao).
 */
static inline void net_periodos_evento(uint16_t out[NET_N_DEST])
{
#if CONFIG_MU_EVENTO_TAXA_POR_DESTINO
    politica_periodos_evento(true, CONFIG_MU_EVENTO_PERIODO_5200_MS, CONFIG_MU_EVENTO_PERIODO_OUTROS_MS, out);
#else
    politica_periodos_evento(false, 1, 1, out);
#endif
}

/* Tarefas */
void tx_scheduler(void *arg);   /* Core 1, periodo 1 ms */
void net_tx_task(void *arg);    /* Core 0, filas por conexao */
void conn_manager(void *arg);   /* Core 0, periodo 100 ms */
void cmd_server(void *arg);     /* Core 0, porta 5100 */

#if CONFIG_MU_TESTE_ECO
/* BANCADA (F3, fora do contrato): RTT pela porta de teste 5900 */
void eco_task(void *arg);
#endif

#ifdef __cplusplus
}
#endif

#endif /* NET_H */
