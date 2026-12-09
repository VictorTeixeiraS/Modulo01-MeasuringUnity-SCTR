/*
 * console.c - comandos dos modos de teste pela serial (UART0, a mesma do monitor).
 *
 * Firmware unico: o gerador sintetico, o degrau periodico e a posicao do degrau
 * sao escolhidos em tempo de execucao (mu_teste.h). Digite 'ajuda' no
 * 'idf.py monitor' e Enter. 'salva' grava na NVS; 'reinicia' aplica a troca de
 * fonte (ADC <-> sintetica), que so vale no boot.
 *
 * Ferramenta de bancada: Core 0, prioridade baixa, fora da supervisao do diag
 * (passa a maior parte do tempo bloqueada na UART). O monitor nao ecoa o que e
 * digitado; a linha recebida aparece no log ao apertar Enter.
 */
#include "console.h"

#include <stdbool.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "acq.h"
#include "mu_config.h"

static const char *TAG = "console";

#define CONSOLE_UART      UART_NUM_0
#define CONSOLE_BUF_RX    256
#define CONSOLE_MAX_LINHA 96

static bool s_mostra_adc;   /* comando "adc": resumo a cada 1 s */

static void mostra_adc(void)
{
    acq_estat_adc_t e;
    if (!acq_estat_adc(&e)) {
        ESP_LOGI(TAG, "adc: sem dados ainda (aquisicao parada?)");
        return;
    }
    /* Tensao AC no burden -> corrente no primario: (V / 33 ohm) x 2000 */
    float ia_a = e.ia_rms_mv / 1000.0f / 33.0f * 2000.0f;
    ESP_LOGI(TAG, "adc: GPIO36 IA min=%.0f max=%.0f media=%.0f rms=%.1f mV | GPIO35 VREF min=%.0f max=%.0f "
                  "media=%.0f rms=%.1f mV | IA-VREF rms=%.1f mV (~%.1f A no primario, sem calibracao)",
             (double)e.ia_min_mv, (double)e.ia_max_mv, (double)e.ia_media_mv, (double)e.ia_ac_rms_mv,
             (double)e.ref_min_mv, (double)e.ref_max_mv, (double)e.ref_media_mv, (double)e.ref_ac_rms_mv,
             (double)e.ia_rms_mv, (double)ia_a);
}

static void responde(mu_cmd_t r, const char *msg)
{
    char desc[300];
    switch (r) {
    case MU_CMD_VAZIO:
        break;
    case MU_CMD_AJUDA:
        ESP_LOGI(TAG, "%s", mu_teste_ajuda());
        ESP_LOGI(TAG, "rede: rede mostra | rede ssid <nome> | rede senha <senha> | rede ip5200|ip5300|ip5400 <ip> | "
                      "rede apaga (gravado na NVS na hora; vale depois de 'reinicia')");
        break;
    case MU_CMD_MOSTRA:
        mu_teste_descreve(mu_config_teste(), desc, sizeof(desc));
        ESP_LOGI(TAG, "%s", desc);
        break;
    case MU_CMD_SALVA: {
        esp_err_t err = mu_config_teste_salva();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "modos de teste gravados na NVS");
        } else {
            ESP_LOGE(TAG, "falha ao gravar na NVS: %s", esp_err_to_name(err));
        }
        break;
    }
    case MU_CMD_REINICIA:
        ESP_LOGW(TAG, "reiniciando a pedido da serial");
        vTaskDelay(pdMS_TO_TICKS(100));   /* deixa o log sair */
        esp_restart();
        break;
    case MU_CMD_ADC:
        s_mostra_adc = !s_mostra_adc;
        ESP_LOGI(TAG, "resumo do ADC a cada 1 s: %s", s_mostra_adc ? "ligado ('adc' desliga)" : "desligado");
        break;
    case MU_CMD_ALTEROU_NVS: {
        esp_err_t err = mu_config_teste_salva();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "%s", msg);
#if !CONFIG_MU_TESTE_ECO
            if (mu_config_teste()->eco != 0u) {
                ESP_LOGW(TAG, "eco ligado na NVS, mas este firmware foi compilado sem MU_TESTE_ECO");
            }
#endif
        } else {
            ESP_LOGE(TAG, "falha ao gravar na NVS: %s", esp_err_to_name(err));
        }
        break;
    }
    case MU_CMD_ALTEROU:
    case MU_CMD_ALTEROU_BOOT:
        mu_teste_descreve(mu_config_teste(), desc, sizeof(desc));
        ESP_LOGI(TAG, "%s; %s", msg, desc);
        break;
    case MU_CMD_ERRO:
    default:
        ESP_LOGW(TAG, "%s", msg);
        break;
    }
}

/* Comandos "rede ..." (mu_rede.h): ja gravados na NVS por mu_config_rede_comando */
static void responde_rede(mu_rede_cmd_t r, const char *msg)
{
    char desc[400];
    switch (r) {
    case MU_REDE_MOSTRA:
        mu_config_rede_descreve(desc, sizeof(desc));
        ESP_LOGI(TAG, "%s", desc);
        break;
    case MU_REDE_ALTEROU:
    case MU_REDE_APAGA:
        ESP_LOGI(TAG, "%s", msg);
        break;
    case MU_REDE_ERRO:
    default:
        ESP_LOGW(TAG, "%s", msg);
        break;
    }
}

void console_task(void *arg)
{
    (void)arg;
    char linha[CONSOLE_MAX_LINHA];
    size_t n = 0;
    bool longa = false;

    for (;;) {
        uint8_t c;
        if (uart_read_bytes(CONSOLE_UART, &c, 1, pdMS_TO_TICKS(1000)) != 1) {
            if (s_mostra_adc) {
                mostra_adc();   /* sem tecla em 1 s: imprime o resumo */
            }
            continue;
        }
        if (c == '\r' || c == '\n') {
            if (longa) {
                ESP_LOGW(TAG, "linha longa demais (max %d caracteres): ignorada", CONSOLE_MAX_LINHA - 1);
            } else if (n > 0) {
                linha[n] = '\0';
                if (mu_rede_linha_tem_senha(linha)) {
                    ESP_LOGI(TAG, "> rede senha ********");   /* a senha nunca vai para o log */
                } else {
                    ESP_LOGI(TAG, "> %s", linha);
                }
                const char *msg = "";
                mu_rede_cmd_t rr = mu_config_rede_comando(linha, &msg);
                if (rr == MU_REDE_NAO_E_REDE) {
                    responde(mu_config_teste_comando(linha, &msg), msg);
                } else {
                    responde_rede(rr, msg);
                }
            }
            n = 0;
            longa = false;
        } else if (c == 0x08 || c == 0x7f) {   /* backspace */
            if (n > 0) {
                n--;
            }
        } else if (c >= 0x20 && c < 0x7f) {
            if (n < sizeof(linha) - 1) {
                linha[n++] = (char)c;
            } else {
                longa = true;
            }
        }
    }
}

esp_err_t console_init(void)
{
    if (uart_is_driver_installed(CONSOLE_UART)) {
        return ESP_OK;
    }
    esp_err_t err = uart_driver_install(CONSOLE_UART, CONSOLE_BUF_RX, 0, 0, NULL, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_driver_install: %s (sem comandos pela serial)", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "comandos dos modos de teste pela serial: digite 'ajuda' e Enter");
    return ESP_OK;
}
