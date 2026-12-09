/*
 * wifi.c - Wi-Fi em modo estacao e SNTP.
 * Reconexao: a cada queda, nova tentativa apos 500 ms (timer one-shot, nao bloqueia).
 */
#include "mu_config.h"
#include "net.h"

#include <stdatomic.h>
#include <string.h>
#include <sys/time.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"

#include "acq.h"

static const char *TAG = "net";

#define WIFI_RECONEXAO_MS  500

static atomic_bool        s_link_ok;
static atomic_bool        s_relogio_ok;
static esp_timer_handle_t s_timer_reconexao;

static void reconecta(void *arg)
{
    (void)arg;
    esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_connect: %s", esp_err_to_name(err));
    }
}

static void agenda_reconexao(void)
{
    /* ESP_ERR_INVALID_STATE = ja agendada; ignorar */
    esp_err_t err = esp_timer_start_once(s_timer_reconexao, (uint64_t)WIFI_RECONEXAO_MS * 1000u);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "falha ao agendar reconexao: %s", esp_err_to_name(err));
    }
}

static void trata_evento(void *arg, esp_event_base_t base, int32_t id, void *dados)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        reconecta(NULL);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = dados;
        bool estava = atomic_exchange(&s_link_ok, false);
        if (estava) {
            ESP_LOGW(TAG, "Wi-Fi caiu (motivo %d, RSSI %d dBm)", d->reason, d->rssi);
            (void)acq_envia_evento(EV_LINK_CAIU);
        } else {
            ESP_LOGD(TAG, "tentativa falhou (motivo %d)", d->reason);
        }
        agenda_reconexao();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = dados;
        wifi_ap_record_t ap;
        int rssi = 0;
        int canal = 0;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            rssi = ap.rssi;
            canal = ap.primary;
        }
        ESP_LOGI(TAG, "Wi-Fi conectado: IP " IPSTR ", RSSI %d dBm, canal %d",
                 IP2STR(&e->ip_info.ip), rssi, canal);
        atomic_store(&s_link_ok, true);
        (void)acq_envia_evento(EV_LINK_OK);
        /* O SNTP comeca antes do link e so tentaria de novo muito depois:
         * reinicia agora para sincronizar em ~1 s (nao faz nada se o SNTP nao foi iniciado) */
        if (esp_sntp_restart()) {
            ESP_LOGI(TAG, "SNTP reiniciado apos obter IP");
        }
    }
}

static bool copia_campo(uint8_t *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) {
        return false;
    }
    memcpy(dst, src, n + 1);
    return true;
}

esp_err_t net_wifi_init(void)
{
    atomic_store(&s_link_ok, false);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg_init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg_init));

    const esp_timer_create_args_t targs = { .callback = reconecta, .name = "wifi_reconn" };
    ESP_ERROR_CHECK(esp_timer_create(&targs, &s_timer_reconexao));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, trata_evento, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, trata_evento, NULL, NULL));

    /* SSID e senha: NVS (comandos "rede" da serial) ou sdkconfig (mu_config) */
    const mu_rede_cfg_t *rede = mu_config_rede();
    wifi_config_t wcfg = { 0 };
    if (!copia_campo(wcfg.sta.ssid, sizeof(wcfg.sta.ssid), rede->ssid) ||
        !copia_campo(wcfg.sta.password, sizeof(wcfg.sta.password), rede->senha)) {
        ESP_LOGE(TAG, "SSID ou senha longos demais");
        return ESP_ERR_INVALID_ARG;
    }
    if (wcfg.sta.ssid[0] == '\0') {
        /* Sem SSID: a medicao continua, envio suspenso (E2) */
        ESP_LOGE(TAG, "SSID vazio: use 'rede ssid <nome>' na serial ou menuconfig > MU Configuration > Wi-Fi");
        return ESP_OK;
    }
    wcfg.sta.threshold.authmode = (wcfg.sta.password[0] != '\0') ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wcfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wcfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wcfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    /* Sem economia de energia: latencia minima no radio */
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    ESP_LOGI(TAG, "Wi-Fi iniciado, conectando a \"%s\"", rede->ssid);
    return ESP_OK;
}

bool net_link_ok(void)
{
    return atomic_load(&s_link_ok);
}

#define MU_SNTP_INTERVALO_MS  60000   /* nova sincronizacao a cada 60 s (minimo do ESP-IDF: 15 s) */

/* Relogio na ultima sincronizacao: epoch (us) e esp_timer (us), para estimar o offset */
static int64_t s_sinc_epoch_us;
static int64_t s_sinc_mono_us;
static uint32_t s_n_sinc;

/*
 * Chamada pela tarefa do SNTP (Core 0) depois de ajustar o relogio. O offset e a
 * correcao aplicada: hora do servidor menos a hora que o relogio local marcaria
 * (ultima sincronizacao + tempo do esp_timer desde entao). Inclui a deriva do
 * cristal no intervalo e o erro de rede da consulta.
 */
static void sntp_sincronizou(struct timeval *tv)
{
    int64_t mono = esp_timer_get_time();
    int64_t epoch = (int64_t)tv->tv_sec * 1000000 + (int64_t)tv->tv_usec;
    bool primeira = !atomic_exchange(&s_relogio_ok, true);
    s_n_sinc++;
    if (primeira) {
        ESP_LOGI(TAG, "relogio sincronizado por SNTP: %lld ms (epoch UTC)", (long long)(epoch / 1000));
    } else {
        int64_t estimado = s_sinc_epoch_us + (mono - s_sinc_mono_us);
        double offset_ms = (double)(epoch - estimado) / 1000.0;
        double intervalo_s = (double)(mono - s_sinc_mono_us) / 1e6;
        ESP_LOGI(TAG, "SNTP #%lu: offset %+.3f ms em %.1f s (%+.1f ppm)", (unsigned long)s_n_sinc,
                 offset_ms, intervalo_s, intervalo_s > 0.0 ? offset_ms * 1000.0 / intervalo_s : 0.0);
    }
    s_sinc_epoch_us = epoch;
    s_sinc_mono_us = mono;
}

esp_err_t net_sntp_init(void)
{
    atomic_store(&s_relogio_ok, false);
    esp_sntp_set_sync_interval(MU_SNTP_INTERVALO_MS);
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(CONFIG_MU_SNTP_SERVER);
    cfg.sync_cb = sntp_sincronizou;
    cfg.wait_for_sync = false;
    esp_err_t err = esp_netif_sntp_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_netif_sntp_init: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "SNTP iniciado com servidor %s, nova sincronizacao a cada %d s", CONFIG_MU_SNTP_SERVER,
             MU_SNTP_INTERVALO_MS / 1000);
    return ESP_OK;
}

bool net_relogio_valido(void)
{
    return atomic_load(&s_relogio_ok);
}

int64_t net_agora_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000 + (int64_t)tv.tv_usec / 1000;
}
