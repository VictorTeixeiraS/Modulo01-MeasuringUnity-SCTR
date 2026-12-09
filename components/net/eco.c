/*
 * eco.c - TESTE DE BANCADA (F3), FORA DO CONTRATO: tempo de ida e volta pela rede.
 *
 * Cliente TCP de MU_ECO_IP:MU_ECO_PORTA (tools/eco.py devolve cada byte recebido).
 * A cada MU_ECO_PERIODO_MS envia uma linha de MU_ECO_TAMANHO bytes:
 *     {"eco":<n>,"t":<us>,"pad":"xxxx..."}\n
 * e mede o RTT com esp_timer_get_time() quando a mesma linha volta. Entre envios,
 * espera em select() ate o proximo prazo, entao o retorno e marcado assim que chega
 * (nao no proximo periodo). A cada MU_ECO_N_AMOSTRAS registra minimo, mediana, p99
 * e maximo, linhas sem eco (perdidas) e linhas nao enviadas (socket cheio).
 *
 * Desligado por padrao: compilado com MU_TESTE_ECO (menu) e ligado em execucao pelo
 * comando "eco on" da serial (NVS). "eco off" encerra a sessao em ate um periodo.
 *
 * O RTT inclui a pilha TCP/IP e o escalonamento do Core 0 dos dois lados; a
 * latencia de ida e aproximada por RTT / 2.
 */
#include "net.h"

#if CONFIG_MU_TESTE_ECO

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include "estat.h"
#include "mu_config.h"

static const char *TAG = "eco";

#define ECO_SLOTS           256    /* linhas em voo identificadas por n % ECO_SLOTS */
#define ECO_RX_MAX          1024
#define ECO_RECONEXAO_MS    2000
#define ECO_CONNECT_MS      2000

typedef struct {
    uint32_t n;
    int64_t  t_us;
    bool     em_voo;
} slot_t;

static slot_t   s_slot[ECO_SLOTS];
static uint32_t s_amostras[CONFIG_MU_ECO_N_AMOSTRAS];   /* RTT em us */
static char     s_tx[CONFIG_MU_ECO_TAMANHO + 1];
static char     s_rx[ECO_RX_MAX];

static int conecta(void)
{
    struct sockaddr_in dst = { 0 };
    dst.sin_family = AF_INET;
    dst.sin_port = htons(CONFIG_MU_ECO_PORTA);
    if (inet_pton(AF_INET, CONFIG_MU_ECO_IP, &dst.sin_addr) != 1) {
        ESP_LOGE(TAG, "IP invalido \"%s\"", CONFIG_MU_ECO_IP);
        return -1;
    }
    int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) {
        return -1;
    }
    int um = 1;
    (void)setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &um, sizeof(um));
    int flags = fcntl(s, F_GETFL, 0);
    (void)fcntl(s, F_SETFL, flags | O_NONBLOCK);

    if (connect(s, (struct sockaddr *)&dst, sizeof(dst)) != 0 && errno != EINPROGRESS) {
        close(s);
        return -1;
    }
    fd_set wr;
    FD_ZERO(&wr);
    FD_SET(s, &wr);
    struct timeval tv = { .tv_sec = ECO_CONNECT_MS / 1000, .tv_usec = 0 };
    int err = 0;
    socklen_t len = sizeof(err);
    if (select(s + 1, NULL, &wr, NULL, &tv) <= 0 ||
        getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
        close(s);
        return -1;
    }
    return s;
}

/* Monta a linha de eco com exatamente CONFIG_MU_ECO_TAMANHO bytes (com o '\n') */
static size_t monta_linha(uint32_t n, int64_t t_us)
{
    int k = snprintf(s_tx, sizeof(s_tx), "{\"eco\":%" PRIu32 ",\"t\":%" PRId64 ",\"pad\":\"", n, t_us);
    if (k < 0 || (size_t)k + 3 > (size_t)CONFIG_MU_ECO_TAMANHO) {
        return 0;
    }
    size_t pos = (size_t)k;
    while (pos < (size_t)CONFIG_MU_ECO_TAMANHO - 3) {
        s_tx[pos++] = 'x';
    }
    s_tx[pos++] = '"';
    s_tx[pos++] = '}';
    s_tx[pos++] = '\n';
    return pos;
}

typedef struct {
    size_t   n_amostras;
    uint32_t perdidas;       /* slot reutilizado sem eco */
    uint32_t nao_enviadas;   /* EAGAIN: socket cheio */
    uint32_t invalidas;      /* linha recebida que nao bate com nenhuma enviada */
} eco_contagem_t;

static void registra_resumo(eco_contagem_t *c)
{
    estat_resumo_t r;
    if (estat_resume(s_amostras, c->n_amostras, &r)) {
        ESP_LOGI(TAG, "RTT n=%u: min=%.2f mediana=%.2f p99=%.2f max=%.2f ms | perdidas=%lu "
                      "nao_enviadas=%lu invalidas=%lu (periodo %d ms, %d bytes)",
                 (unsigned)r.n, r.min / 1000.0, r.mediana / 1000.0, r.p99 / 1000.0, r.max / 1000.0,
                 (unsigned long)c->perdidas, (unsigned long)c->nao_enviadas,
                 (unsigned long)c->invalidas, CONFIG_MU_ECO_PERIODO_MS, CONFIG_MU_ECO_TAMANHO);
    }
    memset(c, 0, sizeof(*c));
}

/* Processa as linhas completas recebidas; marca o RTT de cada uma */
static void processa_rx(size_t *len, int64_t agora_us, eco_contagem_t *c)
{
    size_t ini = 0;
    for (size_t i = 0; i < *len; i++) {
        if (s_rx[i] != '\n') {
            continue;
        }
        s_rx[i] = '\0';
        const char *p = strstr(s_rx + ini, "\"eco\":");
        bool ok = false;
        if (p != NULL) {
            uint32_t n = (uint32_t)strtoul(p + 6, NULL, 10);
            slot_t *sl = &s_slot[n % ECO_SLOTS];
            if (sl->em_voo && sl->n == n) {
                sl->em_voo = false;
                int64_t rtt = agora_us - sl->t_us;
                if (c->n_amostras < CONFIG_MU_ECO_N_AMOSTRAS) {
                    s_amostras[c->n_amostras++] = (rtt > 0 && rtt < UINT32_MAX) ? (uint32_t)rtt : 0u;
                }
                ok = true;
            }
        }
        if (!ok) {
            c->invalidas++;
        }
        ini = i + 1;
    }
    /* Guarda a linha incompleta no inicio do buffer */
    if (ini > 0) {
        memmove(s_rx, s_rx + ini, *len - ini);
        *len -= ini;
    }
    if (*len == sizeof(s_rx)) {
        *len = 0;   /* linha maior que o buffer: descarta */
        c->invalidas++;
    }
}

static void sessao(int s)
{
    eco_contagem_t c = { 0 };
    memset(s_slot, 0, sizeof(s_slot));
    size_t rx_len = 0;
    uint32_t n = 0;
    const int64_t periodo_us = (int64_t)CONFIG_MU_ECO_PERIODO_MS * 1000;
    int64_t proximo = esp_timer_get_time();

    ESP_LOGI(TAG, "conectado a %s:%d; linha de %d bytes a cada %d ms",
             CONFIG_MU_ECO_IP, CONFIG_MU_ECO_PORTA, CONFIG_MU_ECO_TAMANHO, CONFIG_MU_ECO_PERIODO_MS);
    for (;;) {
        if (mu_config_teste()->eco == 0u) {
            ESP_LOGI(TAG, "eco desligado pela serial: encerrando a sessao");
            return;
        }
        int64_t agora = esp_timer_get_time();
        if (agora >= proximo) {
            n++;
            slot_t *sl = &s_slot[n % ECO_SLOTS];
            if (sl->em_voo) {
                c.perdidas++;   /* ECO_SLOTS periodos sem resposta */
            }
            size_t len = monta_linha(n, agora);
            int64_t t_envio = esp_timer_get_time();
            ssize_t r = send(s, s_tx, len, MSG_DONTWAIT);
            if (r == (ssize_t)len) {
                sl->n = n;
                sl->t_us = t_envio;
                sl->em_voo = true;
            } else if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                sl->em_voo = false;
                c.nao_enviadas++;
            } else {
                ESP_LOGW(TAG, "send falhou (r=%d errno %d): reconectando", (int)r, errno);
                return;   /* envio parcial quebraria a linha */
            }
            proximo += periodo_us;
            if (proximo < agora) {
                proximo = agora + periodo_us;   /* atrasou mais de um periodo: nao acumula */
            }
        }

        /* Espera dados ate o proximo envio */
        int64_t falta = proximo - esp_timer_get_time();
        if (falta < 0) {
            falta = 0;
        }
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(s, &rd);
        struct timeval tv = { .tv_sec = (long)(falta / 1000000), .tv_usec = (long)(falta % 1000000) };
        int sel = select(s + 1, &rd, NULL, NULL, &tv);
        if (sel > 0) {
            ssize_t r = recv(s, s_rx + rx_len, sizeof(s_rx) - rx_len, MSG_DONTWAIT);
            int64_t t_rx = esp_timer_get_time();
            if (r == 0) {
                ESP_LOGW(TAG, "eco.py fechou a conexao");
                return;
            }
            if (r < 0) {
                if (errno != EAGAIN && errno != EWOULDBLOCK) {
                    ESP_LOGW(TAG, "recv: errno %d", errno);
                    return;
                }
            } else {
                rx_len += (size_t)r;
                processa_rx(&rx_len, t_rx, &c);
            }
        }
        if (c.n_amostras >= CONFIG_MU_ECO_N_AMOSTRAS) {
            registra_resumo(&c);
        }
    }
}

void eco_task(void *arg)
{
    (void)arg;
    uint32_t falhas = 0;
    bool avisou = false;
    for (;;) {
        if (mu_config_teste()->eco == 0u) {
            if (!avisou) {
                ESP_LOGI(TAG, "eco desligado (padrao); 'eco on' na serial liga");
                avisou = true;
            }
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        avisou = false;
        if (!net_link_ok()) {
            vTaskDelay(pdMS_TO_TICKS(ECO_RECONEXAO_MS));
            continue;
        }
        int s = conecta();
        if (s < 0) {
            if ((falhas++ % 30u) == 0u) {
                ESP_LOGI(TAG, "sem eco.py em %s:%d (tentando a cada %d s)",
                         CONFIG_MU_ECO_IP, CONFIG_MU_ECO_PORTA, ECO_RECONEXAO_MS / 1000);
            }
            vTaskDelay(pdMS_TO_TICKS(ECO_RECONEXAO_MS));
            continue;
        }
        falhas = 0;
        sessao(s);
        close(s);
        vTaskDelay(pdMS_TO_TICKS(ECO_RECONEXAO_MS));
    }
}

#endif /* CONFIG_MU_TESTE_ECO */
