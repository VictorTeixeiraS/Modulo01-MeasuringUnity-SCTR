/*
 * net_tx.c - net_pede e net_tx_task (Core 0): uma fila limitada por conexao.
 *
 * Produtores -> net_pede (fila de entrada, nao bloqueante, sem mutex) -> net_tx_task
 * atribui seq e ts, monta o JSON (proto) e distribui nas filas por conexao (fila_envio: descarta 99/1 antigo, nunca 99/2) e envia com
 * send() nao bloqueante. Um receptor lento so enche a propria fila: os outros
 * continuam recebendo no mesmo ciclo. Cada conexao tem o proprio lock (net_priv.h).
 */
#include "net_priv.h"

#include <errno.h>
#include <string.h>

#include "esp_log.h"
#include "esp_system.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include "diag.h"
#include "mu_config.h"

static const char *TAG = "net_tx";

#define NET_FILA_ENTRADA     32
#define NET_TX_OCIOSO_MS     100   /* nada pendente: acorda so para o heartbeat */
#define NET_TX_PENDENTE_MS   2     /* ha bytes esperando o socket: tenta de novo logo */
#define NET_LOCK_MS          5     /* lock de uma conexao: operacoes curtas */

net_conn_t g_conn[NET_N_DEST];

/*
 * Lote: pacotes que ja estao na fila sao concatenados (linhas inteiras) ate o MSS
 * do TCP e vao num unico send(). Sem espera extra: so junta o que ja esperava.
 * Um segmento por pacote limitava a vazao pelo numero de segmentos sem ACK do lwIP.
 */
#define NET_TX_LOTE_MAX      1436   /* MSS tipico (1500 - 40 - 24); cabe ao menos 1 linha */
_Static_assert(NET_TX_LOTE_MAX >= PROTO_MAX_LINHA, "lote menor que uma linha");

/* Estado de envio por conexao: so a net_tx_task acessa (sem lock) */
typedef struct {
    fila_envio_t fila;
    uint32_t     geracao;
    size_t       pend_len;     /* lote em envio (pode ter saido em parte) */
    size_t       pend_off;
    uint32_t     pend_pacotes; /* pacotes inteiros dentro do lote */
    bool         meas_na_fila; /* so 5200: primeiro 99/2 do evento ainda na fila */
    bool         meas_no_lote; /* so 5200: o lote em envio contem o primeiro 99/2 */
    char         pend[NET_TX_LOTE_MAX];
} tx_conn_t;

static tx_conn_t         s_tx[NET_N_DEST];
static QueueHandle_t     s_entrada;
static int64_t           s_seq;            /* so a net_tx_task escreve */
static int64_t           s_meas_ts_det;    /* tsDeteccao (epoch ms) do primeiro 99/2 pendente */

static void configura_conexao(net_dest_t d, const char *nome, const char *ip, uint16_t porta)
{
    net_conn_t *c = &g_conn[d];
    SemaphoreHandle_t lock = c->lock;   /* criado em net_init antes desta chamada */
    memset(c, 0, sizeof(*c));
    c->lock = lock;
    c->nome = nome;
    c->ativo = true;
    size_t n = strnlen(ip, sizeof(c->ip) - 1);   /* IPv4 cabe em 15 + '\0' */
    memcpy(c->ip, ip, n);
    c->ip[n] = '\0';
    c->porta = porta;
    c->sock = -1;
    c->estado = CONN_DESCONECTADO;
}

esp_err_t net_init(void)
{
    s_entrada = xQueueCreate(NET_FILA_ENTRADA, sizeof(net_pedido_t));
    bool ok = s_entrada != NULL;
    for (int d = 0; d < NET_N_DEST; d++) {
        g_conn[d].lock = xSemaphoreCreateMutex();
        ok = ok && g_conn[d].lock != NULL;
    }
    if (!ok) {
        ESP_LOGE(TAG, "sem memoria para fila/mutex");
        return ESP_ERR_NO_MEM;
    }
    for (int d = 0; d < NET_N_DEST; d++) {
        fila_init(&s_tx[d].fila);
    }
    const mu_rede_cfg_t *r = mu_config_rede();
    configura_conexao(NET_DEST_M2, "M2", r->ip_m2, r->porta_m2);
    configura_conexao(NET_DEST_M3, "M3", r->ip_m3, r->porta_m3);
    configura_conexao(NET_DEST_M4, "M4", r->ip_m4, r->porta_m4);
    return ESP_OK;
}

bool net_conectado(net_dest_t d)
{
    if ((unsigned)d >= NET_N_DEST) {
        return false;
    }
    /* Leitura de um enum alinhado: atomica no Xtensa; pode estar um ciclo atrasada */
    return g_conn[d].estado == CONN_CONECTADO;
}

uint8_t net_receptores_conectados(void)
{
    uint8_t m = 0;
    for (int d = 0; d < NET_N_DEST; d++) {
        if (net_conectado((net_dest_t)d)) {
            m |= NET_DEST_BIT(d);
        }
    }
    return m;
}

bool net_pede(const net_pedido_t *p)
{
    if (s_entrada == NULL || p == NULL || p->destinos == 0u) {
        return false;
    }
    if (xQueueSend(s_entrada, p, 0) != pdTRUE) {
        diag_conta(DIAG_C_ENTRADA_TX_CHEIA);
        return false;
    }
    return true;
}

/* Monta o JSON do pedido com o cabecalho dado. Retorna o tamanho ou -1. */
static int monta(const net_pedido_t *p, const proto_cab_t *cab, char *buf, size_t cap)
{
    switch (p->tipo) {
    case PKT_1_1:
        return proto_monta_1_1(buf, cap, cab);
    case PKT_99_1:
        return proto_monta_99_1(buf, cap, cab, &p->u.medida.m);
    case PKT_99_2:
        return proto_monta_99_2(buf, cap, cab, &p->u.medida.m, p->u.medida.fases,
                                p->u.medida.ts_deteccao_ms);
    case PKT_100_12:
        return proto_monta_100_12(buf, cap, cab, mu_config_rede()->id_mu, p->u.resposta.id_requisicao,
                                  p->u.resposta.aceito, p->u.resposta.motivo);
    default:
        return -1;
    }
}

/* Fila de uma conexao que reconectou (ou caiu) nao deve mandar dados velhos */
static void sincroniza_geracao(tx_conn_t *t, const net_conn_t *c)
{
    if (t->geracao != c->geracao) {
        fila_init(&t->fila);
        if (t->meas_na_fila || t->meas_no_lote) {
            diag_meas_sem_envio();   /* conexao caiu antes do send() do primeiro 99/2 */
        }
        t->meas_na_fila = false;
        t->meas_no_lote = false;
        t->pend_len = 0;
        t->pend_off = 0;
        t->pend_pacotes = 0;
        t->geracao = c->geracao;
    }
}

/*
 * Atribui seq e ts, monta a linha e a coloca na fila de cada destino conectado.
 * Sem relogio valido (antes do SNTP) o pedido e descartado sem consumir seq.
 */
static void distribui(const net_pedido_t *p)
{
    static char linha[PROTO_MAX_LINHA];   /* so a net_tx_task usa */
    if (!net_relogio_valido()) {
        diag_conta(DIAG_C_SEM_RELOGIO);
        return;
    }
    proto_cab_t cab = { .id_origem = mu_config_rede()->id_mu, .seq = s_seq + 1, .ts_ms = net_agora_ms() };
    int n = monta(p, &cab, linha, sizeof(linha));
    if (n <= 0) {
        diag_conta(DIAG_C_MONTAGEM_FALHOU);
        return;
    }
    s_seq = cab.seq;
    size_t len = (size_t)n;

    /*
     * GPIO 26 (DBG_MEAS): desce imediatamente antes do send() do lote da 5200 que
     * contem o primeiro 99/2 do evento (envia_com_lock). Se esse 99/2 nao entrar
     * na fila da 5200 (desconectada), desce ja, registrando "sem envio".
     */
    bool meas_enfileirado = false;
    if ((p->destinos & NET_DEST_CMD) != 0u && p->tipo == PKT_1_1) {
        net_cmd_publica_1_1(linha, len);
    }
    for (int d = 0; d < NET_N_DEST; d++) {
        net_conn_t *c = &g_conn[d];
        if ((p->destinos & NET_DEST_BIT(d)) == 0u) {
            continue;
        }
        if (xSemaphoreTake(c->lock, pdMS_TO_TICKS(NET_LOCK_MS)) != pdTRUE) {
            ESP_LOGW(TAG, "%s: lock ocupado, pacote perdido", c->nome);
            continue;
        }
        if (c->estado == CONN_CONECTADO) {   /* receptor ausente: nao acumula dados velhos */
            tx_conn_t *t = &s_tx[d];
            sincroniza_geracao(t, c);
            pkt_tipo_t saiu;
            fila_resultado_t r = fila_insere(&t->fila, p->tipo, linha, len, &saiu);
            if (r == FILA_DESCARTOU_ANTIGO || r == FILA_DESCARTOU_NOVO) {
                c->descartes[saiu]++;
            }
            if (p->primeiro_99_2 && d == NET_DEST_M2 && (r == FILA_OK || r == FILA_DESCARTOU_ANTIGO)) {
                /* se o do evento anterior ainda estava na fila, diag_meas_sobe ja o
                   registrou como "sem envio"; a marca passa para o evento novo */
                t->meas_no_lote = false;
                t->meas_na_fila = true;
                s_meas_ts_det = p->u.medida.ts_deteccao_ms;
                meas_enfileirado = true;
            }
        }
        xSemaphoreGive(c->lock);
    }
    if (p->primeiro_99_2 && !meas_enfileirado) {
        diag_meas_sem_envio();
    }
}

/* Envia o que der sem bloquear. Chamar com o lock da conexao. */
static void envia_com_lock(net_conn_t *c, tx_conn_t *t)
{
    if (c->estado != CONN_CONECTADO || c->falhou) {
        return;
    }
    sincroniza_geracao(t, c);

    for (;;) {
        if (t->pend_len == 0) {
            /* Monta um lote com as linhas inteiras que couberem, em ordem */
            t->pend_off = 0;
            t->pend_pacotes = 0;
            const fila_item_t *it;
            while ((it = fila_frente(&t->fila)) != NULL && t->pend_len + it->len <= sizeof(t->pend)) {
                if (t->meas_na_fila && it->tipo == PKT_99_2) {
                    t->meas_na_fila = false;   /* o primeiro 99/2 do evento vai neste lote */
                    t->meas_no_lote = true;
                }
                memcpy(t->pend + t->pend_len, it->dados, it->len);
                t->pend_len += it->len;
                t->pend_pacotes++;
                fila_remove_frente(&t->fila);
            }
            if (t->pend_len == 0) {
                return;
            }
        }
        if (t->meas_no_lote) {
            t->meas_no_lote = false;
            diag_meas_desce(s_meas_ts_det);   /* CLAUDE.md: logo antes do send() do primeiro 99/2 na 5200 */
        }
        ssize_t r = send(c->sock, t->pend + t->pend_off, t->pend_len - t->pend_off, MSG_DONTWAIT);
        if (r > 0) {
            t->pend_off += (size_t)r;
            if (t->pend_off == t->pend_len) {
                t->pend_len = 0;
                c->enviados += t->pend_pacotes;
            }
        } else if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;   /* buffer do socket cheio: o resto fica na fila desta conexao */
        } else {
            c->falhou = true;   /* o conn_manager fecha e reconecta */
            return;
        }
    }
}

/*
 * Protecao de memoria com prioridade para a 5200 (Modulo 2, Protecao).
 * Com rede lenta, os bytes entregues a lwIP (SND_BUF) e as copias nos buffers de TX do
 * Wi-Fi consomem o heap; em 29/11/2026, rajadas de 99/2 levaram o heap de 120 KB a
 * 1,8 KB e derrubaram o Wi-Fi. Dois niveis, com histerese:
 *   - abaixo de NET_HEAP_MIN_OUTROS (40 KB): 5300 e 5400 param de entregar a lwIP;
 *   - abaixo de NET_HEAP_MIN_5200 (24 KB): a 5200 tambem para (ultima reserva).
 * Os pacotes esperam na fila da conexao (16, com a politica de descarte) ate o heap
 * voltar acima do limite mais a histerese.
 * Limites subidos de 30/16 KB para 40/24 KB (29/11/2026): com enlace ruim o heap
 * ainda passou do limite e chegou a 13,2 KB (pacotes ja entregues a lwIP continuam
 * consumindo memoria depois da decisao); a margem extra absorve esse excesso.
 */
#define NET_HEAP_MIN_OUTROS     (40 * 1024)
#define NET_HEAP_MIN_5200       (24 * 1024)
#define NET_HEAP_HISTERESE      (8 * 1024)
static bool s_heap_baixo[2];   /* [0] = 5200, [1] = 5300/5400 */

static bool heap_permite_envio(net_dest_t d)
{
    int nivel = (d == NET_DEST_M2) ? 0 : 1;
    uint32_t limite = (nivel == 0) ? NET_HEAP_MIN_5200 : NET_HEAP_MIN_OUTROS;
    uint32_t livre = esp_get_free_heap_size();
    if (!s_heap_baixo[nivel] && livre < limite) {
        s_heap_baixo[nivel] = true;
        diag_conta(nivel == 0 ? DIAG_C_ENVIO_ADIADO_5200 : DIAG_C_ENVIO_ADIADO_HEAP);
    } else if (s_heap_baixo[nivel] && livre >= limite + NET_HEAP_HISTERESE) {
        s_heap_baixo[nivel] = false;
    }
    return !s_heap_baixo[nivel];
}

static void envia(net_dest_t d)
{
    net_conn_t *c = &g_conn[d];
    if (s_tx[d].pend_len == 0 && fila_tamanho(&s_tx[d].fila) == 0) {
        return;   /* nada a enviar: nem pega o lock */
    }
    if (!heap_permite_envio(d)) {
        return;   /* fica na fila da conexao; a politica de descarte limita o acumulo */
    }
    if (xSemaphoreTake(c->lock, pdMS_TO_TICKS(NET_LOCK_MS)) == pdTRUE) {
        envia_com_lock(c, &s_tx[d]);
        xSemaphoreGive(c->lock);
    }
}

static bool ha_pendencia(void)
{
    for (int d = 0; d < NET_N_DEST; d++) {
        if (s_tx[d].pend_len > 0 || fila_tamanho(&s_tx[d].fila) > 0) {
            return true;
        }
    }
    return false;
}

void net_tx_task(void *arg)
{
    (void)arg;
    static net_pedido_t pedido;   /* static: fora da pilha, sem malloc */

    for (;;) {
        diag_heartbeat(DIAG_T_NET_TX);
        if (diag_teste_trava(DIAG_T_NET_TX, esp_timer_get_time() / 1000)) {
            diag_trava_para_sempre();   /* teste T7 (menu, desligado por padrao) */
        }
        TickType_t espera = pdMS_TO_TICKS(ha_pendencia() ? NET_TX_PENDENTE_MS : NET_TX_OCIOSO_MS);
        bool tem = xQueueReceive(s_entrada, &pedido, espera) == pdTRUE;
        int64_t t0 = diag_ciclo_inicio();

        /* Esvazia a entrada inteira antes de enviar: a politica de descarte decide por conexao */
        while (tem) {
            distribui(&pedido);
            tem = xQueueReceive(s_entrada, &pedido, 0) == pdTRUE;
        }
        for (int d = 0; d < NET_N_DEST; d++) {
            envia((net_dest_t)d);
        }
        diag_ciclo_fim(DIAG_TEMPO_NET_TX, t0);
    }
}
