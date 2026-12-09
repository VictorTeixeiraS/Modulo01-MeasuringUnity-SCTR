/*
 * mu_rede.c - comandos "rede ..." da serial (C puro, testado em test_host/test_rede.c).
 */
#include "mu_rede.h"

#include <ctype.h>
#include <string.h>

static const char *const CHAVE_IP[MU_REDE_N_IP] = { "ip5200", "ip5300", "ip5400" };

void mu_rede_vazia(mu_rede_nvs_t *r)
{
    memset(r, 0, sizeof(*r));
    r->versao = MU_REDE_VERSAO;
}

/* Campo terminado em '\0' dentro do tamanho do array */
static bool terminado(const char *s, size_t cap)
{
    return memchr(s, '\0', cap) != NULL;
}

bool mu_rede_ip_valido(const char *ip)
{
    if (ip == NULL || *ip == '\0') {
        return false;
    }
    int octetos = 0;
    const char *p = ip;
    while (octetos < 4) {
        int valor = 0;
        int digitos = 0;
        while (isdigit((unsigned char)*p)) {
            valor = valor * 10 + (*p - '0');
            digitos++;
            p++;
            if (digitos > 3 || valor > 255) {
                return false;
            }
        }
        if (digitos == 0) {
            return false;
        }
        octetos++;
        if (octetos < 4) {
            if (*p != '.') {
                return false;
            }
            p++;
        }
    }
    return *p == '\0';
}

bool mu_rede_valida(const mu_rede_nvs_t *r)
{
    if (r == NULL || r->versao != MU_REDE_VERSAO || !terminado(r->ssid, sizeof(r->ssid)) ||
        !terminado(r->senha, sizeof(r->senha))) {
        return false;
    }
    size_t ns = strlen(r->senha);
    if (ns != 0u && (ns < MU_REDE_MIN_SENHA || ns > MU_REDE_MAX_SENHA)) {
        return false;
    }
    for (int i = 0; i < MU_REDE_N_IP; i++) {
        if (!terminado(r->ip[i], sizeof(r->ip[i])) || (r->ip[i][0] != '\0' && !mu_rede_ip_valido(r->ip[i]))) {
            return false;
        }
    }
    return true;
}

/* Compara a palavra (ate espaco ou fim) com 'chave', sem diferenciar maiusculas */
static bool palavra_igual(const char *p, size_t n, const char *chave)
{
    if (strlen(chave) != n) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (tolower((unsigned char)p[i]) != chave[i]) {
            return false;
        }
    }
    return true;
}

/* Proxima palavra a partir de *p; devolve o inicio e o tamanho, avanca *p */
static const char *palavra(const char **p, size_t *n)
{
    const char *s = *p;
    while (*s != '\0' && isspace((unsigned char)*s)) {
        s++;
    }
    const char *ini = s;
    while (*s != '\0' && !isspace((unsigned char)*s)) {
        s++;
    }
    *n = (size_t)(s - ini);
    *p = s;
    return ini;
}

/* Resto da linha sem os espacos das pontas (copia em buf); false se nao couber */
static bool resto(const char *p, char *buf, size_t cap, size_t *len)
{
    while (*p != '\0' && isspace((unsigned char)*p)) {
        p++;
    }
    size_t n = strlen(p);
    while (n > 0u && isspace((unsigned char)p[n - 1u])) {
        n--;
    }
    if (n >= cap) {
        return false;
    }
    memcpy(buf, p, n);
    buf[n] = '\0';
    *len = n;
    return true;
}

static mu_rede_cmd_t erro(const char **msg, const char *texto)
{
    if (msg != NULL) {
        *msg = texto;
    }
    return MU_REDE_ERRO;
}

static mu_rede_cmd_t ok(const char **msg)
{
    if (msg != NULL) {
        *msg = "gravado na NVS; vale depois de 'reinicia'";
    }
    return MU_REDE_ALTEROU;
}

mu_rede_cmd_t mu_rede_comando(mu_rede_nvs_t *r, const char *linha, const char **msg)
{
    if (msg != NULL) {
        *msg = "";
    }
    if (linha == NULL) {
        return MU_REDE_NAO_E_REDE;
    }
    const char *p = linha;
    size_t n;
    const char *w = palavra(&p, &n);
    if (!palavra_igual(w, n, "rede")) {
        return MU_REDE_NAO_E_REDE;
    }
    if (r == NULL) {
        return erro(msg, "comando invalido");
    }
    w = palavra(&p, &n);
    if (n == 0u) {
        return erro(msg, "uso: rede mostra | ssid <nome> | senha <senha> | ip5200|ip5300|ip5400 <ip> | apaga");
    }
    if (palavra_igual(w, n, "mostra")) {
        return MU_REDE_MOSTRA;
    }
    if (palavra_igual(w, n, "apaga")) {
        return MU_REDE_APAGA;
    }
    if (palavra_igual(w, n, "ssid")) {
        char v[MU_REDE_MAX_SSID + 1];
        size_t len;
        if (!resto(p, v, sizeof(v), &len) || len == 0u) {
            return erro(msg, "rede ssid: nome de 1 a 31 caracteres");
        }
        memcpy(r->ssid, v, len + 1u);
        return ok(msg);
    }
    if (palavra_igual(w, n, "senha")) {
        char v[MU_REDE_MAX_SENHA + 1];
        size_t len;
        if (!resto(p, v, sizeof(v), &len) || len < MU_REDE_MIN_SENHA) {
            return erro(msg, "rede senha: de 8 a 63 caracteres (WPA2)");
        }
        memcpy(r->senha, v, len + 1u);
        return ok(msg);
    }
    for (int i = 0; i < MU_REDE_N_IP; i++) {
        if (palavra_igual(w, n, CHAVE_IP[i])) {
            char v[MU_REDE_MAX_IP];
            size_t len;
            if (!resto(p, v, sizeof(v), &len) || !mu_rede_ip_valido(v)) {
                return erro(msg, "rede ipNNNN: IPv4 como 192.168.0.10");
            }
            memcpy(r->ip[i], v, len + 1u);
            return ok(msg);
        }
    }
    return erro(msg, "rede: subcomando desconhecido (mostra, ssid, senha, ip5200, ip5300, ip5400, apaga)");
}

bool mu_rede_linha_tem_senha(const char *linha)
{
    if (linha == NULL) {
        return false;
    }
    const char *p = linha;
    size_t n;
    const char *w = palavra(&p, &n);
    if (!palavra_igual(w, n, "rede")) {
        return false;
    }
    w = palavra(&p, &n);
    return palavra_igual(w, n, "senha");
}
