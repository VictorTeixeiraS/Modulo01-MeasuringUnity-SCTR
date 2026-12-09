/*
 * test_rede.c - comandos "rede ..." da serial (configuracao de rede na NVS).
 */
#include <string.h>

#include "mu_rede.h"
#include "teste.h"

static void ip_valido(void)
{
    VERIFICA(mu_rede_ip_valido("192.168.0.10"));
    VERIFICA(mu_rede_ip_valido("0.0.0.0"));
    VERIFICA(mu_rede_ip_valido("255.255.255.255"));
    const char *ruins[] = { "", "192.168.0", "192.168.0.256", "192.168.0.1.5", "192.168.0.a",
                            "192..0.1", " 192.168.0.1", "192.168.0.1 ", "1234.1.1.1", "192.168.0.-1" };
    for (size_t i = 0; i < sizeof(ruins) / sizeof(ruins[0]); i++) {
        VERIFICA(!mu_rede_ip_valido(ruins[i]));
    }
    VERIFICA(!mu_rede_ip_valido(NULL));
}

static void altera_ips(void)
{
    mu_rede_nvs_t r;
    mu_rede_vazia(&r);
    const char *msg;
    VERIFICA(mu_rede_comando(&r, "rede ip5200 192.168.245.188", &msg) == MU_REDE_ALTEROU);
    VERIFICA(strcmp(r.ip[0], "192.168.245.188") == 0);
    VERIFICA(mu_rede_comando(&r, "REDE IP5300   10.0.0.2  ", &msg) == MU_REDE_ALTEROU);   /* maiusculas, espacos */
    VERIFICA(strcmp(r.ip[1], "10.0.0.2") == 0);
    VERIFICA(mu_rede_comando(&r, "rede ip5400 172.20.10.4", &msg) == MU_REDE_ALTEROU);
    VERIFICA(strcmp(r.ip[2], "172.20.10.4") == 0);
    VERIFICA(strstr(msg, "reinicia") != NULL);
    VERIFICA(mu_rede_valida(&r));
}

static void ssid_e_senha_preservam_maiusculas_e_espacos(void)
{
    mu_rede_nvs_t r;
    mu_rede_vazia(&r);
    const char *msg;
    VERIFICA(mu_rede_comando(&r, "rede ssid LEC_1E22 2", &msg) == MU_REDE_ALTEROU);
    VERIFICA(strcmp(r.ssid, "LEC_1E22 2") == 0);
    VERIFICA(mu_rede_comando(&r, "rede senha Abc 12345xY", &msg) == MU_REDE_ALTEROU);
    VERIFICA(strcmp(r.senha, "Abc 12345xY") == 0);
    VERIFICA(mu_rede_valida(&r));
}

static void invalido_nao_altera(void)
{
    mu_rede_nvs_t r;
    mu_rede_vazia(&r);
    (void)mu_rede_comando(&r, "rede ip5200 10.0.0.1", NULL);
    mu_rede_nvs_t antes = r;
    const char *msg = NULL;
    const char *ruins[] = {
        "rede ip5200 10.0.0", "rede ip5200", "rede ip5300 abc", "rede ssid", "rede ssid    ",
        "rede ssid 12345678901234567890123456789012", "rede senha curta", "rede senha",
        "rede senha 1234567890123456789012345678901234567890123456789012345678901234", "rede xyz 1", "rede",
    };
    for (size_t i = 0; i < sizeof(ruins) / sizeof(ruins[0]); i++) {
        VERIFICA(mu_rede_comando(&r, ruins[i], &msg) == MU_REDE_ERRO);
        VERIFICA(msg != NULL && msg[0] != '\0');
        VERIFICA(memcmp(&r, &antes, sizeof(r)) == 0);
    }
}

static void outros_comandos(void)
{
    mu_rede_nvs_t r;
    mu_rede_vazia(&r);
    VERIFICA(mu_rede_comando(&r, "rede mostra", NULL) == MU_REDE_MOSTRA);
    VERIFICA(mu_rede_comando(&r, "rede apaga", NULL) == MU_REDE_APAGA);
    VERIFICA(mu_rede_comando(&r, "mostra", NULL) == MU_REDE_NAO_E_REDE);
    VERIFICA(mu_rede_comando(&r, "redes mostra", NULL) == MU_REDE_NAO_E_REDE);
    VERIFICA(mu_rede_comando(&r, "", NULL) == MU_REDE_NAO_E_REDE);
}

static void mascara_da_senha(void)
{
    VERIFICA(mu_rede_linha_tem_senha("rede senha segredo123"));
    VERIFICA(mu_rede_linha_tem_senha("  REDE   Senha x"));
    VERIFICA(!mu_rede_linha_tem_senha("rede ssid senha"));
    VERIFICA(!mu_rede_linha_tem_senha("sint corrente 10"));
}

static void validacao_da_nvs(void)
{
    mu_rede_nvs_t r;
    mu_rede_vazia(&r);
    VERIFICA(mu_rede_valida(&r));   /* tudo vazio: usa o sdkconfig */
    mu_rede_nvs_t x = r;
    x.versao = 9u;
    VERIFICA(!mu_rede_valida(&x));
    x = r;
    memcpy(x.ip[1], "999.1.1.1", 10);
    VERIFICA(!mu_rede_valida(&x));
    x = r;
    memcpy(x.senha, "curta", 6);
    VERIFICA(!mu_rede_valida(&x));
    x = r;
    memset(x.ssid, 'a', sizeof(x.ssid));   /* sem '\0' */
    VERIFICA(!mu_rede_valida(&x));
}

int main(void)
{
    RODA(ip_valido);
    RODA(altera_ips);
    RODA(ssid_e_senha_preservam_maiusculas_e_espacos);
    RODA(invalido_nao_altera);
    RODA(outros_comandos);
    RODA(mascara_da_senha);
    RODA(validacao_da_nvs);
    return RESULTADO();
}
