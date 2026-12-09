/*
 * mu_config.c - padroes do Kconfig, persistencia na NVS e troca atomica de ponteiro.
 *
 * Tres buffers em rodizio: o escritor monta a copia nova num buffer que nao e o
 * ativo nem o anterior, entao um leitor que pegou o ponteiro antigo ha pouco
 * (no maximo um quadro de 2,08 ms) nunca ve o buffer sendo reescrito.
 * Comandos 100/11 chegam com intervalos de segundos.
 */
#include "mu_config.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "sdkconfig.h"

static const char *TAG = "config";

#define NVS_NAMESPACE    "mu"
#define NVS_CHAVE_PARAM  "param"
#define NVS_CHAVE_TESTE  "teste"
#define NVS_CHAVE_REDE   "rede"
#define NVS_VERSAO       1u

/* Formato gravado na NVS (versionado para mudancas futuras da struct) */
typedef struct {
    uint32_t   versao;
    mu_param_t p;
} param_nvs_t;

static mu_param_t s_param[3];
static unsigned   s_idx_ativo;
static _Atomic(const mu_param_t *) s_param_ativo;
static mu_rede_cfg_t s_rede;

/* Rede gravada pela serial (copia da NVS; so a tarefa console altera depois do boot) */
static mu_rede_nvs_t s_rede_nvs;

static void copia_str(char *dst, size_t cap, const char *src);

static void carrega_rede_nvs(void)
{
    mu_rede_vazia(&s_rede_nvs);
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    mu_rede_nvs_t lido;
    size_t tam = sizeof(lido);
    if (nvs_get_blob(h, NVS_CHAVE_REDE, &lido, &tam) == ESP_OK) {
        if (tam == sizeof(lido) && mu_rede_valida(&lido)) {
            s_rede_nvs = lido;
        } else {
            ESP_LOGW(TAG, "rede na NVS invalida ou de outra versao: usando o sdkconfig");
        }
    }
    nvs_close(h);
}

/* Campo da NVS, se definido, senao o do sdkconfig */
static const char *prefere(const char *nvs, const char *kconfig, bool *da_nvs)
{
    if (nvs[0] != '\0') {
        *da_nvs = true;
        return nvs;
    }
    return kconfig;
}

static void aplica_rede(mu_rede_cfg_t *r)
{
    bool nvs_ssid = false;
    bool nvs_senha = false;
    bool nvs_ip[MU_REDE_N_IP] = { false, false, false };
    copia_str(r->ssid, sizeof(r->ssid), prefere(s_rede_nvs.ssid, CONFIG_MU_WIFI_SSID, &nvs_ssid));
    copia_str(r->senha, sizeof(r->senha), prefere(s_rede_nvs.senha, CONFIG_MU_WIFI_PASSWORD, &nvs_senha));
    copia_str(r->ip_m2, sizeof(r->ip_m2), prefere(s_rede_nvs.ip[0], CONFIG_MU_M2_IP, &nvs_ip[0]));
    copia_str(r->ip_m3, sizeof(r->ip_m3), prefere(s_rede_nvs.ip[1], CONFIG_MU_M3_IP, &nvs_ip[1]));
    copia_str(r->ip_m4, sizeof(r->ip_m4), prefere(s_rede_nvs.ip[2], CONFIG_MU_M4_IP, &nvs_ip[2]));
    if (nvs_ssid || nvs_senha || nvs_ip[0] || nvs_ip[1] || nvs_ip[2]) {
        ESP_LOGW(TAG, "rede da NVS (comandos 'rede' da serial):%s%s%s%s%s",
                 nvs_ssid ? " ssid" : "", nvs_senha ? " senha" : "", nvs_ip[0] ? " ip5200" : "",
                 nvs_ip[1] ? " ip5300" : "", nvs_ip[2] ? " ip5400" : "");
    }
}

static esp_err_t grava_rede_nvs(bool apaga)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    if (apaga) {
        err = nvs_erase_key(h, NVS_CHAVE_REDE);
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            err = ESP_OK;
        }
    } else {
        err = nvs_set_blob(h, NVS_CHAVE_REDE, &s_rede_nvs, sizeof(s_rede_nvs));
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

mu_rede_cmd_t mu_config_rede_comando(const char *linha, const char **msg)
{
    mu_rede_nvs_t novo = s_rede_nvs;
    mu_rede_cmd_t r = mu_rede_comando(&novo, linha, msg);
    if (r == MU_REDE_ALTEROU || r == MU_REDE_APAGA) {
        mu_rede_nvs_t antes = s_rede_nvs;
        if (r == MU_REDE_APAGA) {
            mu_rede_vazia(&s_rede_nvs);
        } else {
            s_rede_nvs = novo;
        }
        esp_err_t err = grava_rede_nvs(r == MU_REDE_APAGA);
        if (err != ESP_OK) {
            s_rede_nvs = antes;
            ESP_LOGE(TAG, "falha ao gravar a rede na NVS: %s", esp_err_to_name(err));
            if (msg != NULL) {
                *msg = "falha ao gravar na NVS";
            }
            return MU_REDE_ERRO;
        }
        if (r == MU_REDE_APAGA && msg != NULL) {
            *msg = "rede removida da NVS; depois de 'reinicia' vale o sdkconfig";
        }
    }
    return r;
}

static const char *ou_padrao(const char *s)
{
    return (s[0] != '\0') ? s : "(sdkconfig)";
}

int mu_config_rede_descreve(char *buf, size_t cap)
{
    const mu_rede_cfg_t *r = &s_rede;
    size_t ns = strlen(s_rede_nvs.senha);
    return snprintf(buf, cap,
                    "em uso: ssid=\"%s\" senha=%s ip5200=%s ip5300=%s ip5400=%s | "
                    "na NVS (vale apos reinicia): ssid=%s%s%s senha=%s ip5200=%s ip5300=%s ip5400=%s",
                    r->ssid, (r->senha[0] != '\0') ? "(definida)" : "(vazia)", r->ip_m2, r->ip_m3, r->ip_m4,
                    s_rede_nvs.ssid[0] != '\0' ? "\"" : "", ou_padrao(s_rede_nvs.ssid),
                    s_rede_nvs.ssid[0] != '\0' ? "\"" : "",
                    (ns != 0u) ? "(definida)" : "(sdkconfig)", ou_padrao(s_rede_nvs.ip[0]),
                    ou_padrao(s_rede_nvs.ip[1]), ou_padrao(s_rede_nvs.ip[2]));
}

/* Modos de teste: tres buffers em rodizio, como os parametros */
static mu_teste_t s_teste[3];
static unsigned   s_idx_teste;
static _Atomic(const mu_teste_t *) s_teste_ativo;

static void carrega_teste(void)
{
    mu_teste_t *t = &s_teste[0];
    mu_teste_padrao(t);
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        mu_teste_t lido;
        size_t tam = sizeof(lido);
        if (nvs_get_blob(h, NVS_CHAVE_TESTE, &lido, &tam) == ESP_OK) {
            if (tam == sizeof(lido) && mu_teste_valido(&lido)) {
                *t = lido;
            } else {
                ESP_LOGW(TAG, "modos de teste na NVS invalidos ou de outra versao: usando o padrao");
            }
        }
        nvs_close(h);
    }
    s_idx_teste = 0;
    atomic_store(&s_teste_ativo, t);
    char desc[300];
    mu_teste_descreve(t, desc, sizeof(desc));
    if (t->fonte == MU_FONTE_SINTETICA) {
        ESP_LOGW(TAG, "MODO DE TESTE: %s", desc);
    } else {
        ESP_LOGI(TAG, "modos de teste: %s", desc);
    }
}

const mu_teste_t *mu_config_teste(void)
{
    return atomic_load(&s_teste_ativo);
}

mu_cmd_t mu_config_teste_comando(const char *linha, const char **msg)
{
    unsigned prox = (s_idx_teste + 1u) % 3u;
    mu_teste_t *novo = &s_teste[prox];
    *novo = *atomic_load(&s_teste_ativo);   /* copia completa */
    mu_cmd_t r = mu_teste_comando(novo, linha, msg);
    if (r == MU_CMD_ALTEROU || r == MU_CMD_ALTEROU_BOOT || r == MU_CMD_ALTEROU_NVS) {
        s_idx_teste = prox;
        atomic_store(&s_teste_ativo, novo);   /* troca atomica: a acq_task ve no proximo quadro */
    }
    return r;
}

esp_err_t mu_config_teste_salva(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_blob(h, NVS_CHAVE_TESTE, atomic_load(&s_teste_ativo), sizeof(mu_teste_t));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

static void copia_str(char *dst, size_t cap, const char *src)
{
    size_t n = strnlen(src, cap - 1);
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void carrega_padroes(mu_param_t *p)
{
    p->intervalo_envio_ms = CONFIG_MU_INTERVALO_ENVIO_MS;
    p->habilitado = true;
    p->canal_a_ganho = (float)CONFIG_MU_CANAL_A_GANHO_MILLI / 1000.0f;
    p->canal_a_offset = (float)CONFIG_MU_CANAL_A_OFFSET_MA / 1000.0f;
    p->limiar_delta_i = (float)CONFIG_MU_LIMIAR_DELTA_I_DA / 10.0f;
}

static bool carrega_nvs(mu_param_t *p)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return false;   /* namespace ainda nao existe: primeira execucao */
    }
    param_nvs_t lido;
    size_t tam = sizeof(lido);
    esp_err_t err = nvs_get_blob(h, NVS_CHAVE_PARAM, &lido, &tam);
    nvs_close(h);
    if (err != ESP_OK) {
        return false;
    }
    if (tam != sizeof(lido) || lido.versao != NVS_VERSAO || !mu_param_valido(&lido.p)) {
        ESP_LOGW(TAG, "parametros na NVS invalidos ou de outra versao: usando padroes");
        return false;
    }
    *p = lido.p;
    return true;
}

static esp_err_t grava_nvs(const mu_param_t *p)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    param_nvs_t g = { .versao = NVS_VERSAO, .p = *p };
    err = nvs_set_blob(h, NVS_CHAVE_PARAM, &g, sizeof(g));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t mu_config_init(void)
{
    mu_param_t *p = &s_param[0];
    carrega_padroes(p);
    if (!mu_param_valido(p)) {
        ESP_LOGE(TAG, "padroes do menu MU Configuration fora das faixas de mu_param.h");
        return ESP_ERR_INVALID_ARG;
    }
    bool da_nvs = carrega_nvs(p);
    s_idx_ativo = 0;
    atomic_store(&s_param_ativo, p);

    s_rede.id_mu = CONFIG_MU_ID;
    copia_str(s_rede.id_ativo, sizeof(s_rede.id_ativo), CONFIG_MU_ID_ATIVO);
    carrega_rede_nvs();
    aplica_rede(&s_rede);   /* ssid, senha e IPs: NVS > sdkconfig */
    s_rede.porta_m2 = CONFIG_MU_M2_PORT;
    s_rede.porta_m3 = CONFIG_MU_M3_PORT;
    s_rede.porta_m4 = CONFIG_MU_M4_PORT;
    s_rede.porta_cmd = CONFIG_MU_CMD_PORT;

    ESP_LOGI(TAG, "idMU=%d idAtivo=%s (parametros %s)", s_rede.id_mu, s_rede.id_ativo,
             da_nvs ? "da NVS" : "padrao");
    ESP_LOGI(TAG, "intervaloEnvioMs=%d habilitado=%d ganho=%.3f offset=%.3f A limiarDeltaI=%.1f A",
             p->intervalo_envio_ms, p->habilitado, (double)p->canal_a_ganho,
             (double)p->canal_a_offset, (double)p->limiar_delta_i);
    carrega_teste();
    return ESP_OK;
}

const mu_param_t *mu_config_param(void)
{
    return atomic_load(&s_param_ativo);
}

const mu_rede_cfg_t *mu_config_rede(void)
{
    return &s_rede;
}

bool mu_config_aplica(const char *parametro, double valor, const char **motivo)
{
    const char *m = NULL;
    unsigned prox = (s_idx_ativo + 1u) % 3u;
    mu_param_t *novo = &s_param[prox];

    *novo = *atomic_load(&s_param_ativo);          /* copia completa */
    if (!mu_param_aplica(novo, parametro, valor, &m)) {
        if (motivo != NULL) {
            *motivo = m;
        }
        return false;
    }
    esp_err_t err = grava_nvs(novo);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "falha ao gravar na NVS: %s", esp_err_to_name(err));
        if (motivo != NULL) {
            *motivo = "falha ao gravar na NVS";
        }
        return false;
    }
    s_idx_ativo = prox;
    atomic_store(&s_param_ativo, novo);            /* troca atomica */
    if (motivo != NULL) {
        *motivo = "";
    }
    return true;
}
