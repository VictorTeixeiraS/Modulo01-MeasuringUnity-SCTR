/*
 * mu_config.h - parametros da MU (NVS + padroes do menu "MU Configuration").
 * Parametros de execucao: copia completa com troca atomica de ponteiro.
 * Quem le (acq_task, tx) pega o ponteiro uma vez por ciclo e nao o guarda.
 */
#ifndef MU_CONFIG_H
#define MU_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "mu_param.h"
#include "mu_rede.h"
#include "mu_teste.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MU_CFG_MAX_IP       16
#define MU_CFG_MAX_ATIVO    32

/*
 * Identificacao, Wi-Fi e enderecos dos receptores (fixos apos a inicializacao).
 * SSID, senha e IPs: a NVS (comandos "rede ..." da serial) tem prioridade sobre o
 * sdkconfig (menu MU Configuration / sdkconfig.local).
 */
typedef struct {
    char     ssid[MU_REDE_MAX_SSID + 1];
    char     senha[MU_REDE_MAX_SENHA + 1];
    int      id_mu;
    char     id_ativo[MU_CFG_MAX_ATIVO];
    char     ip_m2[MU_CFG_MAX_IP];
    uint16_t porta_m2;
    char     ip_m3[MU_CFG_MAX_IP];
    uint16_t porta_m3;
    char     ip_m4[MU_CFG_MAX_IP];
    uint16_t porta_m4;
    uint16_t porta_cmd;
} mu_rede_cfg_t;

/* Carrega padroes do Kconfig e sobrescreve com a NVS. Chamar apos nvs_flash_init(). */
esp_err_t mu_config_init(void);

/* Ponteiro para a copia ativa dos parametros (leitura atomica, nunca NULL apos init) */
const mu_param_t *mu_config_param(void);

const mu_rede_cfg_t *mu_config_rede(void);

/*
 * Valida e aplica um parametro do 100/11: nova copia completa, gravacao na NVS
 * e troca atomica do ponteiro. Invalido ou falha na NVS: retorna false, preenche
 * 'motivo' e nao altera nada. Um so escritor (cmd_server).
 */
bool mu_config_aplica(const char *parametro, double valor, const char **motivo);

/*
 * Modos de teste em tempo de execucao (firmware unico; ver mu_teste.h).
 * Carregados da NVS no boot (padrao: ADC real). Comandos da serial alteram uma
 * copia completa e trocam o ponteiro (a acq_task le uma vez por quadro); 'salva'
 * grava na NVS. Um so escritor (tarefa console).
 */
/*
 * Rede pela serial (mu_rede.h): altera a copia da NVS e grava na hora; vale depois
 * de "reinicia". "rede apaga" remove da NVS. Um so escritor (tarefa console).
 * mu_config_rede_descreve: valores em uso e os gravados na NVS, sem a senha.
 */
mu_rede_cmd_t mu_config_rede_comando(const char *linha, const char **msg);
int           mu_config_rede_descreve(char *buf, size_t cap);

const mu_teste_t *mu_config_teste(void);
mu_cmd_t  mu_config_teste_comando(const char *linha, const char **msg);
esp_err_t mu_config_teste_salva(void);

#ifdef __cplusplus
}
#endif

#endif /* MU_CONFIG_H */
