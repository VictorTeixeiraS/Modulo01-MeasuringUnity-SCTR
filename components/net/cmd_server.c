/*
 * cmd_server.c - servidor TCP da porta 5100 (Core 0).
 *
 *   - aceita ate CMD_MAX_CLIENTES ao mesmo tempo (Modulos 2 e 3, ferramentas);
 *   - acumula bytes por cliente e so processa ao achar '\n' (TCP e fluxo);
 *   - valida com proto_le_linha; linha invalida e descartada com o motivo no log;
 *   - 100/10: comando 0 -> EV_RECONHECIDO na maquina de estados;
 *   - 100/11: mu_config_aplica (copia + NVS + troca atomica) e 100/12 pela 5300;
 *   - repassa o 1/1 da MU a cada cliente conectado.
 */
#include "net_priv.h"

#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <string.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include "acq.h"
#include "diag.h"
#include "mu_config.h"

static const char *TAG = "cmd";

#define CMD_MAX_CLIENTES  4
#define CMD_RX_MAX        1024      /* maior linha aceita (bytes) */
#define CMD_ESPERA_MS     100

typedef struct {
    int      sock;
    bool     descartando;           /* linha passou de CMD_RX_MAX: ignora ate o proximo '\n' */
    size_t   len;
    char     buf[CMD_RX_MAX];
    char     nome[32];              /* "ip:porta" para o log */
    uint32_t n_1_1;                 /* 1/1 recebidos desde o ultimo resumo */
    int64_t  ultimo_seq;            /* seq do ultimo 1/1 */
    char     modulo[8];             /* campo "modulo" do ultimo 1/1 */
} cliente_t;

#define CMD_RESUMO_MS  10000        /* resumo dos 1/1 recebidos por cliente */

static cliente_t   s_cli[CMD_MAX_CLIENTES];
static int         s_escuta = -1;
static atomic_bool s_pronto;
static atomic_int  s_n_clientes;

/* Caixa de correio do 1/1: a net_tx_task publica, o cmd_server envia */
static SemaphoreHandle_t s_hb_lock;
static char              s_hb[PROTO_MAX_LINHA];
static size_t            s_hb_len;
static atomic_bool       s_hb_novo;

bool net_cmd_pronto(void)
{
    return atomic_load(&s_pronto);
}

int net_cmd_n_clientes(void)
{
    return atomic_load(&s_n_clientes);
}

void net_cmd_publica_1_1(const char *dados, size_t len)
{
    if (s_hb_lock == NULL || len > sizeof(s_hb)) {
        return;
    }
    if (xSemaphoreTake(s_hb_lock, 0) == pdTRUE) {   /* nunca espera: e so um heartbeat */
        memcpy(s_hb, dados, len);
        s_hb_len = len;
        xSemaphoreGive(s_hb_lock);
        atomic_store(&s_hb_novo, true);
    }
}

static void nao_bloqueante(int s)
{
    int flags = fcntl(s, F_GETFL, 0);
    (void)fcntl(s, F_SETFL, flags | O_NONBLOCK);
}

static bool abre_escuta(void)
{
    int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) {
        ESP_LOGE(TAG, "socket: errno %d", errno);
        return false;
    }
    int um = 1;
    (void)setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &um, sizeof(um));
    struct sockaddr_in a = { 0 };
    a.sin_family = AF_INET;
    a.sin_port = htons(mu_config_rede()->porta_cmd);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(s, CMD_MAX_CLIENTES) != 0) {
        ESP_LOGE(TAG, "bind/listen na porta %u: errno %d", (unsigned)mu_config_rede()->porta_cmd, errno);
        close(s);
        return false;
    }
    nao_bloqueante(s);
    s_escuta = s;
    atomic_store(&s_pronto, true);
    ESP_LOGI(TAG, "servidor de comandos escutando na porta %u", (unsigned)mu_config_rede()->porta_cmd);
    return true;
}

static void fecha_cliente(cliente_t *c, const char *motivo)
{
    ESP_LOGI(TAG, "cliente %s desconectado (%s)", c->nome, motivo);
    close(c->sock);
    c->sock = -1;
    c->len = 0;
    c->descartando = false;
    atomic_fetch_sub(&s_n_clientes, 1);
}

static void aceita(void)
{
    for (;;) {
        struct sockaddr_in origem;
        socklen_t tam = sizeof(origem);
        int s = accept(s_escuta, (struct sockaddr *)&origem, &tam);
        if (s < 0) {
            return;   /* EAGAIN: nada mais na fila de conexoes */
        }
        char nome[32];
        char ip[16];
        inet_ntop(AF_INET, &origem.sin_addr, ip, sizeof(ip));
        snprintf(nome, sizeof(nome), "%s:%u", ip, (unsigned)ntohs(origem.sin_port));

        cliente_t *livre = NULL;
        for (int i = 0; i < CMD_MAX_CLIENTES; i++) {
            if (s_cli[i].sock < 0) {
                livre = &s_cli[i];
                break;
            }
        }
        if (livre == NULL) {
            ESP_LOGW(TAG, "recusado %s: limite de %d clientes", nome, CMD_MAX_CLIENTES);
            close(s);
            continue;
        }
        nao_bloqueante(s);
        int um = 1;
        (void)setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &um, sizeof(um));
        livre->sock = s;
        livre->len = 0;
        livre->descartando = false;
        livre->n_1_1 = 0;
        livre->ultimo_seq = -1;
        livre->modulo[0] = '\0';
        memcpy(livre->nome, nome, sizeof(livre->nome));
        atomic_fetch_add(&s_n_clientes, 1);
        ESP_LOGI(TAG, "cliente %s conectado", nome);
    }
}

/* ---------- 100/12 ---------- */

static void copia_texto(char *dst, size_t cap, const char *src)
{
    size_t n = strnlen(src, cap - 1);
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void responde_100_12(const proto_100_11_t *req, bool aceito, const char *motivo)
{
    if (!net_conectado(NET_DEST_M3)) {
        ESP_LOGW(TAG, "100/12 (idRequisicao %s) perdido: 5300 desconectado", req->id_requisicao);
        return;
    }
    static net_pedido_t p;   /* so o cmd_server usa; fora da pilha */
    memset(&p, 0, sizeof(p));
    p.tipo = PKT_100_12;
    p.destinos = NET_DEST_BIT(NET_DEST_M3);
    copia_texto(p.u.resposta.id_requisicao, sizeof(p.u.resposta.id_requisicao), req->id_requisicao);
    p.u.resposta.aceito = aceito;
    copia_texto(p.u.resposta.motivo, sizeof(p.u.resposta.motivo), motivo != NULL ? motivo : "");
    if (!net_pede(&p)) {
        ESP_LOGW(TAG, "100/12 (idRequisicao %s) nao enfileirado", req->id_requisicao);
    }
}

/* ---------- comandos ---------- */

static void trata_100_10(const cliente_t *c, const proto_100_10_t *p)
{
    if (p->id_mu != mu_config_rede()->id_mu) {
        ESP_LOGW(TAG, "100/10 de %s para idMU %d (esta MU e %d): ignorado",
                 c->nome, p->id_mu, mu_config_rede()->id_mu);
        return;
    }
    if (p->comando == 0) {
        ESP_LOGI(TAG, "100/10 de %s: evento %s reconhecido", c->nome, p->id_evento);
        (void)acq_envia_evento(EV_RECONHECIDO);
    } else {
        /* TODO: definir o efeito de parametro1 nos comandos 1 (aumenta) e 2 (reduz) */
        ESP_LOGW(TAG, "100/10 de %s: comando %d (parametro1=%g) recebido, sem efeito por enquanto",
                 c->nome, p->comando, p->parametro1);
    }
}

static void trata_100_11(const cliente_t *c, const proto_100_11_t *p)
{
    bool aceito;
    const char *motivo;
    if (p->id_mu != mu_config_rede()->id_mu) {
        aceito = false;
        motivo = "idMU diferente desta MU";
    } else {
        aceito = mu_config_aplica(p->parametro, p->valor, &motivo);
        if (aceito && strcmp(p->parametro, "habilitado") == 0) {
            (void)acq_envia_evento(p->valor == 1.0 ? EV_HABILITADO : EV_DESABILITADO);
        }
    }
    if (aceito) {
        ESP_LOGI(TAG, "100/11 de %s (req %s): %s = %g aceito",
                 c->nome, p->id_requisicao, p->parametro, p->valor);
    } else {
        ESP_LOGW(TAG, "100/11 de %s (req %s): %s = %g recusado: %s",
                 c->nome, p->id_requisicao, p->parametro, p->valor, motivo);
    }
    responde_100_12(p, aceito, motivo);
}

static void processa_linha(cliente_t *c, const char *linha, size_t len)
{
    /* Ignora '\r' de clientes que mandam CRLF */
    while (len > 0 && (linha[len - 1] == '\r' || linha[len - 1] == ' ')) {
        len--;
    }
    if (len == 0) {
        return;
    }
    static proto_rx_t rx;   /* static: fora da pilha */
    const char *motivo;
    if (proto_le_linha(linha, len, &rx, &motivo) != 0) {
        ESP_LOGW(TAG, "linha invalida de %s descartada: %s", c->nome, motivo);
        return;
    }
    switch (rx.tipo) {
    case PROTO_RX_1_1:
        c->n_1_1++;                       /* resumo a cada 10 s (resume_1_1) */
        c->ultimo_seq = rx.seq;
        memcpy(c->modulo, rx.modulo, sizeof(c->modulo));
        c->modulo[sizeof(c->modulo) - 1] = '\0';
        break;
    case PROTO_RX_100_10:
        trata_100_10(c, &rx.u.p100_10);
        break;
    case PROTO_RX_100_11:
        trata_100_11(c, &rx.u.p100_11);
        break;
    default:
        break;
    }
}

static void le_cliente(cliente_t *c)
{
    for (;;) {
        char tmp[256];
        ssize_t r = recv(c->sock, tmp, sizeof(tmp), MSG_DONTWAIT);
        if (r == 0) {
            fecha_cliente(c, "fechou");
            return;
        }
        if (r < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                fecha_cliente(c, strerror(errno));
            }
            return;
        }
        for (ssize_t i = 0; i < r; i++) {
            char ch = tmp[i];
            if (ch == '\n') {
                if (c->descartando) {
                    ESP_LOGW(TAG, "linha de %s maior que %d bytes descartada", c->nome, CMD_RX_MAX);
                    c->descartando = false;
                } else {
                    processa_linha(c, c->buf, c->len);
                }
                c->len = 0;
            } else if (!c->descartando) {
                if (c->len < sizeof(c->buf)) {
                    c->buf[c->len++] = ch;
                } else {
                    c->descartando = true;
                }
            }
        }
    }
}

/* Uma linha por cliente a cada 10 s: quantos 1/1 chegaram, de qual modulo, ultimo seq */
static void resume_1_1(void)
{
    static int64_t t_ultimo;
    int64_t agora = esp_timer_get_time() / 1000;
    if (agora - t_ultimo < CMD_RESUMO_MS) {
        return;
    }
    t_ultimo = agora;
    for (int i = 0; i < CMD_MAX_CLIENTES; i++) {
        cliente_t *c = &s_cli[i];
        if (c->sock < 0) {
            continue;
        }
        if (c->n_1_1 == 0u) {
            ESP_LOGW(TAG, "%s: nenhum 1/1 em %d s", c->nome, CMD_RESUMO_MS / 1000);
        } else {
            ESP_LOGI(TAG, "%s: %lu x 1/1 em %d s (modulo %s, ultimo seq %lld)", c->nome,
                     (unsigned long)c->n_1_1, CMD_RESUMO_MS / 1000, c->modulo, (long long)c->ultimo_seq);
        }
        c->n_1_1 = 0u;
    }
}

static void repassa_1_1(void)
{
    if (!atomic_exchange(&s_hb_novo, false)) {
        return;
    }
    static char copia[PROTO_MAX_LINHA];
    size_t len = 0;
    if (xSemaphoreTake(s_hb_lock, pdMS_TO_TICKS(5)) == pdTRUE) {
        memcpy(copia, s_hb, s_hb_len);
        len = s_hb_len;
        xSemaphoreGive(s_hb_lock);
    }
    for (int i = 0; i < CMD_MAX_CLIENTES && len > 0; i++) {
        if (s_cli[i].sock >= 0) {
            /* Heartbeat: se o socket estiver cheio, este 1/1 e perdido (sem bloquear) */
            (void)send(s_cli[i].sock, copia, len, MSG_DONTWAIT);
        }
    }
}

void cmd_server(void *arg)
{
    (void)arg;
    s_hb_lock = xSemaphoreCreateMutex();
    for (int i = 0; i < CMD_MAX_CLIENTES; i++) {
        s_cli[i].sock = -1;
    }

    for (;;) {
        diag_heartbeat(DIAG_T_CMD_SERVER);

        if (s_escuta < 0) {
            if (!net_link_ok() || !abre_escuta()) {
                vTaskDelay(pdMS_TO_TICKS(CMD_ESPERA_MS));
                continue;
            }
        }

        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(s_escuta, &rd);
        int maxfd = s_escuta;
        for (int i = 0; i < CMD_MAX_CLIENTES; i++) {
            if (s_cli[i].sock >= 0) {
                FD_SET(s_cli[i].sock, &rd);
                if (s_cli[i].sock > maxfd) {
                    maxfd = s_cli[i].sock;
                }
            }
        }
        struct timeval tv = { .tv_sec = 0, .tv_usec = CMD_ESPERA_MS * 1000 };
        int r = select(maxfd + 1, &rd, NULL, NULL, &tv);
        int64_t t0 = diag_ciclo_inicio();
        if (r > 0) {
            if (FD_ISSET(s_escuta, &rd)) {
                aceita();
            }
            for (int i = 0; i < CMD_MAX_CLIENTES; i++) {
                if (s_cli[i].sock >= 0 && FD_ISSET(s_cli[i].sock, &rd)) {
                    le_cliente(&s_cli[i]);
                }
            }
        } else if (r < 0 && errno != EINTR) {
            ESP_LOGW(TAG, "select: errno %d", errno);
            vTaskDelay(pdMS_TO_TICKS(CMD_ESPERA_MS));
        }
        repassa_1_1();
        resume_1_1();
        diag_ciclo_fim(DIAG_TEMPO_CMD_SERVER, t0);
    }
}
