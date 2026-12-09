/*
 * conn_manager.c - conexoes com os receptores 5200/5300/5400 (Core 0, periodo 100 ms).
 *
 *   - connect nao bloqueante com TCP_NODELAY; nova tentativa a cada 500 ms;
 *   - receptores nao precisam responder (contrato; decisao 12.3 revista em 07/12):
 *     queda detectada por erro no send/recv, fechamento pelo outro lado ou keepalive
 *     do TCP (~4 s sem resposta as sondas); entao fecha o socket e reconecta;
 *   - 1/1 a cada 1 s em todas as conexoes (receptores e clientes da 5100);
 *   - so abre conexoes a partir de E3 (E1 e E2: envio suspenso); em E3, avisa a
 *     maquina (EV_CONEXOES_ABERTAS) quando servidor e clientes foram iniciados;
 *   - a cada 10 s registra pacotes enviados por segundo e descartes de cada conexao.
 * Prioridade um nivel acima da net_tx_task (ver net_priv.h).
 */
#include "net_priv.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include "acq.h"
#include "diag.h"
#include "mu_config.h"

static const char *TAG = "conn";

#define CONN_PERIODO_MS       100
#define CONN_RECONEXAO_MS     500
#define CONN_TIMEOUT_MS       2000   /* connect em andamento por mais que isso: desiste */
#define CONN_LOG_A_CADA       20     /* falhas seguidas: loga a 1a e depois a cada 20 */
#define CONN_LOCK_MS          50
#define CONN_ESTAT_MS         10000  /* periodo do resumo de vazao no log */
#define CONN_KEEPALIVE_IDLE_S  2     /* keepalive: sem trafego por 2 s, comeca a sondar */
#define CONN_KEEPALIVE_INTVL_S 1     /* uma sonda por segundo */
#define CONN_KEEPALIVE_CNT     2     /* 2 sondas sem resposta: conexao caiu */

/* Totais no ultimo resumo, para calcular a taxa do periodo */
static uint32_t s_estat_env[NET_N_DEST];
static uint32_t s_estat_desc[NET_N_DEST];
static uint32_t s_estat_geracao[NET_N_DEST];

static int64_t agora_mono_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void loga_falha(net_conn_t *c, const char *etapa, int err)
{
    c->falhas_seguidas++;
    if (c->falhas_seguidas == 1u || (c->falhas_seguidas % CONN_LOG_A_CADA) == 0u) {
        ESP_LOGW(TAG, "%s %s:%u: %s falhou (errno %d, %s), tentativa %lu",
                 c->nome, c->ip, (unsigned)c->porta, etapa, err, strerror(err),
                 (unsigned long)c->falhas_seguidas);
    }
}

static void fecha(net_conn_t *c, int64_t agora, const char *motivo)
{
    if (c->sock >= 0) {
        close(c->sock);
    }
    if (c->estado == CONN_CONECTADO) {
        ESP_LOGW(TAG, "%s desconectado (%s): enviados=%lu recebidos=%lu "
                      "descartes 99/1=%lu 1/1=%lu 99/2=%lu 100/12=%lu",
                 c->nome, motivo, (unsigned long)c->enviados, (unsigned long)c->linhas_rx,
                 (unsigned long)c->descartes[PKT_99_1], (unsigned long)c->descartes[PKT_1_1],
                 (unsigned long)c->descartes[PKT_99_2], (unsigned long)c->descartes[PKT_100_12]);
    }
    c->sock = -1;
    c->estado = CONN_DESCONECTADO;
    c->falhou = false;
    c->t_tentativa_ms = agora;   /* proxima tentativa em CONN_RECONEXAO_MS */
}

static void marca_conectado(net_conn_t *c, int64_t agora)
{
    c->estado = CONN_CONECTADO;
    c->geracao++;
    c->falhas_seguidas = 0;
    c->t_ultimo_rx_ms = agora;   /* o prazo de 3 s comeca agora */
    c->enviados = 0;
    c->linhas_rx = 0;
    memset(c->descartes, 0, sizeof(c->descartes));
    ESP_LOGI(TAG, "%s conectado a %s:%u", c->nome, c->ip, (unsigned)c->porta);
}

static void abre(net_conn_t *c, int64_t agora)
{
    c->t_tentativa_ms = agora;

    struct sockaddr_in dst = { 0 };
    dst.sin_family = AF_INET;
    dst.sin_port = htons(c->porta);
    if (inet_pton(AF_INET, c->ip, &dst.sin_addr) != 1) {
        ESP_LOGE(TAG, "%s: IP invalido \"%s\", conexao desativada", c->nome, c->ip);
        c->ativo = false;
        return;
    }

    int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) {
        loga_falha(c, "socket", errno);
        return;
    }
    int um = 1;
    (void)setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &um, sizeof(um));
    /* Keepalive: sem trafego por 2 s, sonda a cada 1 s; 2 sondas sem resposta = receptor caiu */
    int idle = CONN_KEEPALIVE_IDLE_S;
    int intvl = CONN_KEEPALIVE_INTVL_S;
    int cnt = CONN_KEEPALIVE_CNT;
    (void)setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &um, sizeof(um));
    (void)setsockopt(s, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
    (void)setsockopt(s, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof(intvl));
    (void)setsockopt(s, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt));
    int flags = fcntl(s, F_GETFL, 0);
    (void)fcntl(s, F_SETFL, flags | O_NONBLOCK);

    c->sock = s;
    if (connect(s, (struct sockaddr *)&dst, sizeof(dst)) == 0) {
        marca_conectado(c, agora);
    } else if (errno == EINPROGRESS) {
        c->estado = CONN_CONECTANDO;
    } else {
        loga_falha(c, "connect", errno);
        fecha(c, agora, "connect");
    }
}

static void verifica_conectando(net_conn_t *c, int64_t agora)
{
    fd_set wr;
    FD_ZERO(&wr);
    FD_SET(c->sock, &wr);
    struct timeval tv = { 0 };
    int r = select(c->sock + 1, NULL, &wr, NULL, &tv);
    if (r > 0) {
        int err = 0;
        socklen_t len = sizeof(err);
        (void)getsockopt(c->sock, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err == 0) {
            marca_conectado(c, agora);
        } else {
            loga_falha(c, "connect", err);
            fecha(c, agora, "connect");
        }
    } else if (agora - c->t_tentativa_ms > CONN_TIMEOUT_MS) {
        loga_falha(c, "connect (timeout)", ETIMEDOUT);
        fecha(c, agora, "timeout");
    }
}

static void verifica_conectado(net_conn_t *c, int64_t agora)
{
    if (c->falhou) {
        fecha(c, agora, "erro no send");
        return;
    }
    /* Le tudo o que chegou; cada '\n' e um pacote (o conteudo, 1/1, nao e usado) */
    char buf[256];
    for (;;) {
        ssize_t r = recv(c->sock, buf, sizeof(buf), MSG_DONTWAIT);
        if (r > 0) {
            for (ssize_t i = 0; i < r; i++) {
                if (buf[i] == '\n') {
                    c->linhas_rx++;
                    c->t_ultimo_rx_ms = agora;
                }
            }
            continue;
        }
        if (r == 0) {
            fecha(c, agora, "receptor fechou");
            return;
        }
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            fecha(c, agora, strerror(errno));
            return;
        }
        break;
    }
    /*
     * Sem exigencia de resposta (decisao 12.3, revista em 07/12/2026): pelo contrato,
     * os receptores so recebem nesta conexao; a regra dos 3 s vale para eles em
     * relacao a MU. Receptor que some sem fechar e detectado pelo keepalive do TCP
     * (abre()): o recv acima devolve ETIMEDOUT e a conexao e fechada.
     */
    (void)agora;
}

/* Resumo de vazao por conexao no periodo (le os contadores com o lock de cada uma) */
static void registra_estatisticas(int64_t periodo_ms)
{
    for (int d = 0; d < NET_N_DEST; d++) {
        net_conn_t *c = &g_conn[d];
        if (xSemaphoreTake(c->lock, pdMS_TO_TICKS(CONN_LOCK_MS)) != pdTRUE) {
            continue;
        }
        bool conectado = c->estado == CONN_CONECTADO;
        uint32_t env = c->enviados;
        uint32_t desc = c->descartes[PKT_99_1] + c->descartes[PKT_1_1] +
                        c->descartes[PKT_99_2] + c->descartes[PKT_100_12];
        uint32_t desc_99_2 = c->descartes[PKT_99_2];
        uint32_t ger = c->geracao;
        xSemaphoreGive(c->lock);

        if (ger != s_estat_geracao[d]) {   /* reconectou: contadores zerados */
            s_estat_env[d] = 0;
            s_estat_desc[d] = 0;
            s_estat_geracao[d] = ger;
        }
        if (conectado) {
            uint32_t de = env - s_estat_env[d];
            uint32_t dd = desc - s_estat_desc[d];
            ESP_LOGI(TAG, "%s: %.1f pacotes/s enviados, %lu descartes no periodo (99/2: %lu no total)",
                     c->nome, (double)de * 1000.0 / (double)periodo_ms, (unsigned long)dd,
                     (unsigned long)desc_99_2);
        }
        s_estat_env[d] = env;
        s_estat_desc[d] = desc;
    }
}

void conn_manager(void *arg)
{
    (void)arg;
    TickType_t ultimo = xTaskGetTickCount();
    int64_t t_1_1 = 0;
    int64_t t_estat = agora_mono_ms();
    bool aguardando_relogio_logado = false;

    for (;;) {
        vTaskDelayUntil(&ultimo, pdMS_TO_TICKS(CONN_PERIODO_MS));
        int64_t t0 = diag_ciclo_inicio();
        diag_heartbeat(DIAG_T_CONN_MANAGER);
        int64_t agora = agora_mono_ms();
        bool link = net_link_ok();
        estado_t estado = acq_estado();
        /* E1/E2: envio suspenso, nao abre conexoes novas */
        bool pode_abrir = link && estado != E1_INICIALIZACAO && estado != E2_ERRO_REDE;
        uint8_t conectados = 0;
        bool todos_iniciados = true;

        for (int d = 0; d < NET_N_DEST; d++) {
            net_conn_t *c = &g_conn[d];
            if (xSemaphoreTake(c->lock, pdMS_TO_TICKS(CONN_LOCK_MS)) != pdTRUE) {
                todos_iniciados = false;
                continue;
            }
            if (!c->ativo) {
                xSemaphoreGive(c->lock);
                continue;
            }
            if (!link) {
                if (c->sock >= 0) {
                    fecha(c, agora, "Wi-Fi caiu");
                }
                xSemaphoreGive(c->lock);
                continue;
            }
            switch (c->estado) {
            case CONN_DESCONECTADO:
                if (pode_abrir && agora - c->t_tentativa_ms >= CONN_RECONEXAO_MS) {
                    abre(c, agora);
                }
                break;
            case CONN_CONECTANDO:
                verifica_conectando(c, agora);
                break;
            case CONN_CONECTADO:
                verifica_conectado(c, agora);
                break;
            }
            if (c->estado == CONN_CONECTADO) {
                conectados |= NET_DEST_BIT(d);
            }
            if (c->t_tentativa_ms == 0 && c->estado == CONN_DESCONECTADO) {
                todos_iniciados = false;   /* ainda nao tentou nenhuma vez */
            }
            xSemaphoreGive(c->lock);
        }

        if (agora - t_estat >= CONN_ESTAT_MS) {
            registra_estatisticas(agora - t_estat);
            t_estat = agora;
        }

        /* E3: servidor 5100 aberto e todos os clientes iniciados -> E4 */
        if (estado == E3_CONEXOES_TCP && todos_iniciados && net_cmd_pronto()) {
            (void)acq_envia_evento(EV_CONEXOES_ABERTAS);
        }

        /* 1/1 a cada 1 s em todas as conexoes abertas */
        uint8_t destinos = conectados;
        if (net_cmd_n_clientes() > 0) {
            destinos |= NET_DEST_CMD;
        }
        if (destinos != 0u && agora - t_1_1 >= PROTO_INTERVALO_1_1_MS) {
            if (net_relogio_valido()) {
                t_1_1 = agora;
                net_pedido_t p = { .tipo = PKT_1_1, .destinos = destinos };
                if (!net_pede(&p)) {
                    ESP_LOGW(TAG, "1/1 nao enfileirado");
                }
            } else if (!aguardando_relogio_logado) {
                ESP_LOGW(TAG, "aguardando SNTP para enviar pacotes (ts invalido)");
                aguardando_relogio_logado = true;
            }
        }
        diag_ciclo_fim(DIAG_TEMPO_CONN_MANAGER, t0);
    }
}
