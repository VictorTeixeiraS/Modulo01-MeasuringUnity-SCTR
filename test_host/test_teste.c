/*
 * test_teste.c - modos de teste em tempo de execucao: perfis e comandos da serial.
 */
#include <string.h>

#include "mu_teste.h"
#include "teste.h"

static void padrao_e_adc_com_perfil_padrao(void)
{
    mu_teste_t t;
    mu_teste_padrao(&t);
    VERIFICA(mu_teste_valido(&t));
    VERIFICA(t.fonte == MU_FONTE_ADC);
    VERIFICA_PERTO(t.corrente_a, 10.0f, 1e-6);
    VERIFICA_PERTO(t.final_a, 34.0f, 1e-6);
    VERIFICA(t.inicio_ms == 15000u && t.duracao_ms == 500u && t.periodo_ms == 10000u);
    VERIFICA(t.h_pct[1] == 5u && t.posicao == MU_POS_INICIO);
    VERIFICA(t.verifica_m2 == 1u);   /* contrato: ligado por padrao */
    VERIFICA(t.eco == 0u);           /* eco desligado por padrao */
}

static void verifica_m2_liga_e_desliga(void)
{
    mu_teste_t t;
    mu_teste_padrao(&t);
    const char *msg;
    VERIFICA(mu_teste_comando(&t, "verifica_m2 off", &msg) == MU_CMD_ALTEROU_NVS);
    VERIFICA(t.verifica_m2 == 0u && mu_teste_valido(&t));
    VERIFICA(strstr(msg, "NAO") != NULL);
    VERIFICA(mu_teste_comando(&t, "VERIFICA_M2 ON", &msg) == MU_CMD_ALTEROU_NVS);
    VERIFICA(t.verifica_m2 == 1u);
    VERIFICA(mu_teste_comando(&t, "perfil evento", &msg) == MU_CMD_ALTEROU);
    VERIFICA(t.verifica_m2 == 1u);   /* perfil nao mexe */
    mu_teste_t antes = t;
    VERIFICA(mu_teste_comando(&t, "verifica_m2", &msg) == MU_CMD_ERRO);
    VERIFICA(mu_teste_comando(&t, "verifica_m2 talvez", &msg) == MU_CMD_ERRO);
    VERIFICA(memcmp(&t, &antes, sizeof(t)) == 0);
    mu_teste_t r = t;
    r.verifica_m2 = 2u;
    VERIFICA(!mu_teste_valido(&r));
    char buf[300];
    mu_teste_descreve(&t, buf, sizeof(buf));
    VERIFICA(strstr(buf, "verifica_m2=on") != NULL);
}

static void fonte_so_vale_no_boot(void)
{
    mu_teste_t t;
    mu_teste_padrao(&t);
    const char *msg;
    VERIFICA(mu_teste_comando(&t, "fonte sintetica", &msg) == MU_CMD_ALTEROU_BOOT);
    VERIFICA(t.fonte == MU_FONTE_SINTETICA);
    VERIFICA(strstr(msg, "reinicia") != NULL);
    VERIFICA(mu_teste_comando(&t, "FONTE ADC", &msg) == MU_CMD_ALTEROU_BOOT);   /* maiusculas */
    VERIFICA(t.fonte == MU_FONTE_ADC);
    VERIFICA(mu_teste_comando(&t, "fonte xyz", &msg) == MU_CMD_ERRO);
    VERIFICA(t.fonte == MU_FONTE_ADC);
}

static void sint_altera_cada_parametro(void)
{
    mu_teste_t t;
    mu_teste_padrao(&t);
    const char *msg;
    VERIFICA(mu_teste_comando(&t, "sint corrente 12.5", &msg) == MU_CMD_ALTEROU);
    VERIFICA_PERTO(t.corrente_a, 12.5f, 1e-6);
    VERIFICA(mu_teste_comando(&t, "  sint   final   40  ", &msg) == MU_CMD_ALTEROU);   /* espacos */
    VERIFICA_PERTO(t.final_a, 40.0f, 1e-6);
    VERIFICA(mu_teste_comando(&t, "sint inicio 0", &msg) == MU_CMD_ALTEROU && t.inicio_ms == 0u);
    VERIFICA(mu_teste_comando(&t, "sint duracao 2000", &msg) == MU_CMD_ALTEROU && t.duracao_ms == 2000u);
    VERIFICA(mu_teste_comando(&t, "sint periodo 4000", &msg) == MU_CMD_ALTEROU && t.periodo_ms == 4000u);
    VERIFICA(mu_teste_comando(&t, "sint harmonicas 1 10 3", &msg) == MU_CMD_ALTEROU);
    VERIFICA(t.h_pct[0] == 1u && t.h_pct[1] == 10u && t.h_pct[2] == 3u);
    VERIFICA(mu_teste_comando(&t, "sint posicao fim", &msg) == MU_CMD_ALTEROU && t.posicao == MU_POS_FIM);
    VERIFICA(mu_teste_comando(&t, "sint posicao meio", &msg) == MU_CMD_ALTEROU && t.posicao == MU_POS_MEIO);
    VERIFICA(mu_teste_valido(&t));
}

static void valor_invalido_nao_altera_nada(void)
{
    mu_teste_t t;
    mu_teste_padrao(&t);
    mu_teste_t antes = t;
    const char *msg = NULL;
    const char *invalidos[] = {
        "sint corrente -1", "sint corrente 101", "sint corrente abc", "sint final",
        "sint inicio 1.5", "sint inicio -10", "sint duracao 3600001", "sint periodo x",
        "sint harmonicas 1 2", "sint harmonicas 1 2 101", "sint harmonicas 1 2.5 3",
        "sint posicao lado", "sint nada 1", "sint", "perfil xyz", "perfil", "voa",
    };
    for (size_t i = 0; i < sizeof(invalidos) / sizeof(invalidos[0]); i++) {
        VERIFICA(mu_teste_comando(&t, invalidos[i], &msg) == MU_CMD_ERRO);
        VERIFICA(msg != NULL && msg[0] != '\0');
        VERIFICA(memcmp(&t, &antes, sizeof(t)) == 0);
    }
}

static void perfis_prontos(void)
{
    mu_teste_t t;
    mu_teste_padrao(&t);
    t.fonte = MU_FONTE_SINTETICA;
    const char *msg;
    VERIFICA(mu_teste_comando(&t, "perfil evento", &msg) == MU_CMD_ALTEROU);
    VERIFICA(t.inicio_ms == 5000u && t.duracao_ms == 2000u && t.periodo_ms == 4000u);
    VERIFICA(t.fonte == MU_FONTE_SINTETICA);   /* perfil nao muda a fonte */
    VERIFICA(mu_teste_comando(&t, "perfil regime", &msg) == MU_CMD_ALTEROU);
    VERIFICA(t.inicio_ms == 0u);
    VERIFICA_PERTO(t.final_a, t.corrente_a, 1e-6);
    VERIFICA(mu_teste_comando(&t, "perfil padrao", &msg) == MU_CMD_ALTEROU);
    VERIFICA(t.periodo_ms == 10000u);
}

static void comandos_de_controle(void)
{
    mu_teste_t t;
    mu_teste_padrao(&t);
    const char *msg;
    VERIFICA(mu_teste_comando(&t, "", &msg) == MU_CMD_VAZIO);
    VERIFICA(mu_teste_comando(&t, "   ", &msg) == MU_CMD_VAZIO);
    VERIFICA(mu_teste_comando(&t, "ajuda", &msg) == MU_CMD_AJUDA);
    VERIFICA(mu_teste_comando(&t, "?", &msg) == MU_CMD_AJUDA);
    VERIFICA(mu_teste_comando(&t, "mostra", &msg) == MU_CMD_MOSTRA);
    VERIFICA(mu_teste_comando(&t, "salva", &msg) == MU_CMD_SALVA);
    VERIFICA(mu_teste_comando(&t, "reinicia", &msg) == MU_CMD_REINICIA);
    VERIFICA(mu_teste_comando(&t, "ADC", &msg) == MU_CMD_ADC);
    VERIFICA(strstr(mu_teste_ajuda(), "adc") != NULL);
    VERIFICA(mu_teste_comando(NULL, "mostra", &msg) == MU_CMD_ERRO);
    VERIFICA(strstr(mu_teste_ajuda(), "sint posicao") != NULL);
}

static void validacao_da_nvs(void)
{
    mu_teste_t t;
    mu_teste_padrao(&t);
    VERIFICA(mu_teste_valido(&t));
    mu_teste_t r = t;
    r.versao = 99u;
    VERIFICA(!mu_teste_valido(&r));
    r = t;
    r.fonte = (mu_fonte_t)7;
    VERIFICA(!mu_teste_valido(&r));
    r = t;
    r.h_pct[2] = 150u;
    VERIFICA(!mu_teste_valido(&r));
    r = t;
    r.corrente_a = -2.0f;
    VERIFICA(!mu_teste_valido(&r));
    VERIFICA(!mu_teste_valido(NULL));
}

static void descricao(void)
{
    mu_teste_t t;
    mu_teste_padrao(&t);
    char buf[256];
    VERIFICA(mu_teste_descreve(&t, buf, sizeof(buf)) > 0);
    VERIFICA(strstr(buf, "fonte=adc") != NULL);
    VERIFICA(strstr(buf, "10.0 A -> 34.0 A") != NULL);
    VERIFICA(strstr(buf, "inicio do quadro") != NULL);
}

static void eco_liga_e_desliga(void)
{
    mu_teste_t t;
    mu_teste_padrao(&t);
    const char *msg;
    VERIFICA(mu_teste_comando(&t, "eco on", &msg) == MU_CMD_ALTEROU_NVS && t.eco == 1u);
    VERIFICA(mu_teste_comando(&t, "Eco OFF", &msg) == MU_CMD_ALTEROU_NVS && t.eco == 0u);
    mu_teste_t antes = t;
    VERIFICA(mu_teste_comando(&t, "eco", &msg) == MU_CMD_ERRO);
    VERIFICA(mu_teste_comando(&t, "eco 1", &msg) == MU_CMD_ERRO);
    VERIFICA(memcmp(&t, &antes, sizeof(t)) == 0);
    mu_teste_t r = t;
    r.eco = 5u;
    VERIFICA(!mu_teste_valido(&r));
    char buf[300];
    mu_teste_descreve(&t, buf, sizeof(buf));
    VERIFICA(strstr(buf, "eco=off") != NULL);
}

int main(void)
{
    RODA(padrao_e_adc_com_perfil_padrao);
    RODA(fonte_so_vale_no_boot);
    RODA(sint_altera_cada_parametro);
    RODA(valor_invalido_nao_altera_nada);
    RODA(perfis_prontos);
    RODA(comandos_de_controle);
    RODA(validacao_da_nvs);
    RODA(descricao);
    RODA(verifica_m2_liga_e_desliga);
    RODA(eco_liga_e_desliga);
    return RESULTADO();
}
