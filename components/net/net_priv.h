/*
 * net_priv.h - estado compartilhado entre as tarefas de rede (todas no Core 0).
 *
 * Regras:
 *   - so o conn_manager abre e fecha os sockets dos receptores;
 *   - a net_tx_task so envia e, em erro, marca 'falhou' para o conn_manager fechar;
 *   - cada reconexao incrementa 'geracao': a net_tx_task descarta a fila antiga;
 *   - cada conexao tem o proprio lock; quem o pega faz so operacoes nao bloqueantes
 *     e o devolve logo. Um receptor lento nunca segura o lock dos outros.
 *   - o conn_manager tem prioridade um nivel acima da net_tx_task: quando ela
 *     devolve um lock que ele espera, ele assume na hora (sem yield manual), e a
 *     heranca de prioridade do mutex evita inversao enquanto ela o segura.
 */
#ifndef NET_PRIV_H
#define NET_PRIV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "net.h"

typedef enum {
    CONN_DESCONECTADO = 0,
    CONN_CONECTANDO,
    CONN_CONECTADO
} conn_estado_t;

typedef struct {
    SemaphoreHandle_t lock;                  /* protege todos os campos abaixo */
    const char   *nome;
    bool          ativo;
    char          ip[16];
    uint16_t      porta;
    int           sock;
    conn_estado_t estado;
    bool          falhou;                    /* marcado pela net_tx_task */
    uint32_t      geracao;                   /* +1 a cada conexao estabelecida */
    int64_t       t_tentativa_ms;
    int64_t       t_ultimo_rx_ms;            /* ultimo pacote ('\n') recebido do receptor */
    uint32_t      falhas_seguidas;
    /* estatisticas da conexao atual (zeradas ao conectar) */
    uint32_t      enviados;
    uint32_t      linhas_rx;
    uint32_t      descartes[PKT_N_TIPOS];
} net_conn_t;

extern net_conn_t g_conn[NET_N_DEST];

/* cmd_server.c: servidor 5100 */
bool net_cmd_pronto(void);                              /* socket de escuta aberto */
int  net_cmd_n_clientes(void);
void net_cmd_publica_1_1(const char *dados, size_t len); /* 1/1 para os clientes da 5100 */

#endif /* NET_PRIV_H */
