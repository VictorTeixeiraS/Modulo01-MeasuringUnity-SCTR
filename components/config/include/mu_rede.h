/*
 * mu_rede.h - configuracao de rede pela serial, gravada na NVS (C puro).
 *
 * Comandos (console, main/console.c):
 *   rede mostra                 valores em uso e os da NVS (a senha nunca aparece)
 *   rede ssid <nome>            resto da linha, como digitado (maiusculas e espacos valem)
 *   rede senha <senha>          8 a 63 caracteres (WPA2), resto da linha
 *   rede ip5200 <ip>            IPv4 do Modulo 2 (idem ip5300, ip5400)
 *   rede apaga                  remove da NVS: volta ao sdkconfig.local
 * Cada alteracao vai para a NVS na hora e vale depois de "reinicia". Campo vazio
 * na NVS = usa o valor do sdkconfig (menu MU Configuration). A NVS tem prioridade.
 */
#ifndef MU_REDE_H
#define MU_REDE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MU_REDE_VERSAO     1u
#define MU_REDE_MAX_SSID   31    /* bytes, sem o '\0' (cabe no campo de 32 bytes do ESP-IDF) */
#define MU_REDE_MIN_SENHA  8     /* WPA2-PSK */
#define MU_REDE_MAX_SENHA  63
#define MU_REDE_MAX_IP     16    /* "255.255.255.255" + '\0' */
#define MU_REDE_N_IP       3     /* 0 = 5200, 1 = 5300, 2 = 5400 */

/* Formato gravado na NVS ("" = nao definido: usa o sdkconfig) */
typedef struct {
    uint32_t versao;
    char     ssid[MU_REDE_MAX_SSID + 1];
    char     senha[MU_REDE_MAX_SENHA + 1];
    char     ip[MU_REDE_N_IP][MU_REDE_MAX_IP];
} mu_rede_nvs_t;

typedef enum {
    MU_REDE_NAO_E_REDE = 0,  /* a linha nao comeca com "rede": outro interpretador */
    MU_REDE_ALTEROU,         /* *r alterado: gravar na NVS */
    MU_REDE_MOSTRA,
    MU_REDE_APAGA,           /* apagar da NVS */
    MU_REDE_ERRO             /* *r inalterado; msg explica */
} mu_rede_cmd_t;

void mu_rede_vazia(mu_rede_nvs_t *r);
bool mu_rede_valida(const mu_rede_nvs_t *r);

/* IPv4 em notacao decimal com pontos, 4 octetos de 0 a 255, sem espacos */
bool mu_rede_ip_valido(const char *ip);

mu_rede_cmd_t mu_rede_comando(mu_rede_nvs_t *r, const char *linha, const char **msg);

/* true se a linha e "rede senha ...": o console nao a ecoa no log */
bool mu_rede_linha_tem_senha(const char *linha);

#ifdef __cplusplus
}
#endif

#endif /* MU_REDE_H */
