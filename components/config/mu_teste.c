/*
 * mu_teste.c - configuracao dos modos de teste e interpretador de comandos (C puro).
 */
#include "mu_teste.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* __builtin_isfinite evita a conversao double -> float do isfinite da MinGW */
#if defined(__GNUC__)
#define FINITO(x) __builtin_isfinite(x)
#else
#define FINITO(x) isfinite(x)
#endif

#define MAX_TOKENS   6
#define MAX_LINHA    96
#define CORRENTE_MAX 100.0f
#define TEMPO_MAX_MS 3600000u

static const char *const NOMES_POS[3] = { "inicio", "meio", "fim" };

void mu_teste_padrao(mu_teste_t *t)
{
    memset(t, 0, sizeof(*t));
    t->versao = MU_TESTE_VERSAO;
    t->fonte = MU_FONTE_ADC;
    t->verifica_m2 = 1u;   /* contrato: receptor perdido apos 3 s sem linhas */
    (void)mu_teste_perfil(t, "padrao");
}

bool mu_teste_valido(const mu_teste_t *t)
{
    if (t == NULL || t->versao != MU_TESTE_VERSAO) {
        return false;
    }
    if (t->fonte != MU_FONTE_ADC && t->fonte != MU_FONTE_SINTETICA) {
        return false;
    }
    if (!(t->corrente_a >= 0.0f && t->corrente_a <= CORRENTE_MAX) ||
        !(t->final_a >= 0.0f && t->final_a <= CORRENTE_MAX)) {
        return false;
    }
    if (t->inicio_ms > TEMPO_MAX_MS || t->duracao_ms > TEMPO_MAX_MS || t->periodo_ms > TEMPO_MAX_MS) {
        return false;
    }
    for (int i = 0; i < 3; i++) {
        if (t->h_pct[i] > 100u) {
            return false;
        }
    }
    if (t->verifica_m2 > 1u || t->eco > 1u) {
        return false;
    }
    return t->posicao == MU_POS_INICIO || t->posicao == MU_POS_MEIO || t->posicao == MU_POS_FIM;
}

bool mu_teste_perfil(mu_teste_t *t, const char *nome)
{
    if (nome == NULL) {
        return false;
    }
    if (strcmp(nome, "padrao") == 0) {
        t->corrente_a = 10.0f;
        t->final_a = 34.0f;
        t->inicio_ms = 15000u;
        t->duracao_ms = 500u;
        t->periodo_ms = 10000u;
    } else if (strcmp(nome, "evento") == 0) {
        t->corrente_a = 10.0f;
        t->final_a = 34.0f;
        t->inicio_ms = 5000u;
        t->duracao_ms = 2000u;
        t->periodo_ms = 4000u;
    } else if (strcmp(nome, "regime") == 0) {
        t->corrente_a = 10.0f;
        t->final_a = 10.0f;
        t->inicio_ms = 0u;
        t->duracao_ms = 0u;
        t->periodo_ms = 0u;
    } else {
        return false;
    }
    t->h_pct[0] = 0u;
    t->h_pct[1] = 5u;
    t->h_pct[2] = 0u;
    t->posicao = MU_POS_INICIO;
    return true;
}

/* Separa a linha em palavras (minusculas), sem alocar */
static int separa(const char *linha, char buf[MAX_LINHA], char *tok[MAX_TOKENS])
{
    size_t n = 0;
    while (linha[n] != '\0' && n < MAX_LINHA - 1) {
        buf[n] = (char)tolower((unsigned char)linha[n]);
        n++;
    }
    buf[n] = '\0';
    int k = 0;
    char *p = buf;
    while (*p != '\0' && k < MAX_TOKENS) {
        while (*p != '\0' && isspace((unsigned char)*p)) {
            *p++ = '\0';
        }
        if (*p == '\0') {
            break;
        }
        tok[k++] = p;
        while (*p != '\0' && !isspace((unsigned char)*p)) {
            p++;
        }
    }
    return k;
}

static bool numero(const char *s, double *v)
{
    char *fim = NULL;
    double x = strtod(s, &fim);
    if (fim == s || *fim != '\0' || !FINITO(x)) {
        return false;
    }
    *v = x;
    return true;
}

static bool tempo_ms(const char *s, uint32_t *v)
{
    double x;
    if (!numero(s, &x) || x < 0.0 || x > (double)TEMPO_MAX_MS || x != floor(x)) {
        return false;
    }
    *v = (uint32_t)x;
    return true;
}

static bool corrente(const char *s, float *v)
{
    double x;
    if (!numero(s, &x) || x < 0.0 || x > (double)CORRENTE_MAX) {
        return false;
    }
    *v = (float)x;
    return true;
}

static mu_cmd_t erro(const char **msg, const char *texto)
{
    if (msg != NULL) {
        *msg = texto;
    }
    return MU_CMD_ERRO;
}

/* Comandos "sint ..." sobre uma copia; so grava em *t se tudo for valido */
static mu_cmd_t comando_sint(mu_teste_t *t, char *tok[], int n, const char **msg)
{
    mu_teste_t novo = *t;
    if (n < 3) {
        return erro(msg, "uso: sint <corrente|final|inicio|duracao|periodo|harmonicas|posicao> <valor>");
    }
    const char *p = tok[1];
    if (strcmp(p, "corrente") == 0) {
        if (n != 3 || !corrente(tok[2], &novo.corrente_a)) {
            return erro(msg, "sint corrente: valor em A RMS de 0 a 100");
        }
    } else if (strcmp(p, "final") == 0) {
        if (n != 3 || !corrente(tok[2], &novo.final_a)) {
            return erro(msg, "sint final: valor em A RMS de 0 a 100");
        }
    } else if (strcmp(p, "inicio") == 0) {
        if (n != 3 || !tempo_ms(tok[2], &novo.inicio_ms)) {
            return erro(msg, "sint inicio: ms inteiros de 0 (sem degrau) a 3600000");
        }
    } else if (strcmp(p, "duracao") == 0) {
        if (n != 3 || !tempo_ms(tok[2], &novo.duracao_ms)) {
            return erro(msg, "sint duracao: ms inteiros de 0 (permanente) a 3600000");
        }
    } else if (strcmp(p, "periodo") == 0) {
        if (n != 3 || !tempo_ms(tok[2], &novo.periodo_ms)) {
            return erro(msg, "sint periodo: ms inteiros de 0 (uma vez) a 3600000");
        }
    } else if (strcmp(p, "harmonicas") == 0) {
        if (n != 5) {
            return erro(msg, "sint harmonicas: tres valores (% da 2a, 3a e 4a), de 0 a 100");
        }
        for (int i = 0; i < 3; i++) {
            double x;
            if (!numero(tok[2 + i], &x) || x < 0.0 || x > 100.0 || x != floor(x)) {
                return erro(msg, "sint harmonicas: tres valores (% da 2a, 3a e 4a), de 0 a 100");
            }
            novo.h_pct[i] = (uint8_t)x;
        }
    } else if (strcmp(p, "posicao") == 0) {
        int pos = -1;
        for (int i = 0; i < 3 && n == 3; i++) {
            if (strcmp(tok[2], NOMES_POS[i]) == 0) {
                pos = i;
            }
        }
        if (pos < 0) {
            return erro(msg, "sint posicao: inicio, meio ou fim");
        }
        novo.posicao = (mu_posicao_t)pos;
    } else {
        return erro(msg, "sint: parametro desconhecido (use 'ajuda')");
    }
    *t = novo;
    if (msg != NULL) {
        *msg = (t->fonte == MU_FONTE_SINTETICA) ? "ok (vale no proximo quadro)"
                                               : "ok (vale quando a fonte for 'sintetica')";
    }
    return MU_CMD_ALTEROU;
}

mu_cmd_t mu_teste_comando(mu_teste_t *t, const char *linha, const char **msg)
{
    char buf[MAX_LINHA];
    char *tok[MAX_TOKENS];
    if (msg != NULL) {
        *msg = "";
    }
    if (t == NULL || linha == NULL) {
        return erro(msg, "comando invalido");
    }
    int n = separa(linha, buf, tok);
    if (n == 0) {
        return MU_CMD_VAZIO;
    }
    const char *c = tok[0];
    if (strcmp(c, "ajuda") == 0 || strcmp(c, "?") == 0) {
        return MU_CMD_AJUDA;
    }
    if (strcmp(c, "mostra") == 0) {
        return MU_CMD_MOSTRA;
    }
    if (strcmp(c, "salva") == 0) {
        return MU_CMD_SALVA;
    }
    if (strcmp(c, "reinicia") == 0) {
        return MU_CMD_REINICIA;
    }
    if (strcmp(c, "eco") == 0) {
        if (n == 2 && strcmp(tok[1], "on") == 0) {
            t->eco = 1u;
        } else if (n == 2 && strcmp(tok[1], "off") == 0) {
            t->eco = 0u;
        } else {
            return erro(msg, "uso: eco on | off");
        }
        if (msg != NULL) {
            *msg = t->eco ? "ok: eco da porta 5900 ligado (gravado na NVS)"
                          : "ok: eco da porta 5900 desligado (gravado na NVS)";
        }
        return MU_CMD_ALTEROU_NVS;
    }
    if (strcmp(c, "verifica_m2") == 0) {
        if (n == 2 && strcmp(tok[1], "on") == 0) {
            t->verifica_m2 = 1u;
        } else if (n == 2 && strcmp(tok[1], "off") == 0) {
            t->verifica_m2 = 0u;
        } else {
            return erro(msg, "uso: verifica_m2 on | off");
        }
        if (msg != NULL) {
            *msg = t->verifica_m2 ? "ok: a 5200 volta a ser derrubada apos 3 s sem linhas (gravado na NVS)"
                                  : "ok: a 5200 NAO sera derrubada sem 1/1 (so bancada; gravado na NVS)";
        }
        return MU_CMD_ALTEROU_NVS;
    }
    if (strcmp(c, "adc") == 0) {
        return MU_CMD_ADC;
    }
    if (strcmp(c, "fonte") == 0) {
        if (n != 2) {
            return erro(msg, "uso: fonte adc | sintetica");
        }
        if (strcmp(tok[1], "adc") == 0) {
            t->fonte = MU_FONTE_ADC;
        } else if (strcmp(tok[1], "sintetica") == 0) {
            t->fonte = MU_FONTE_SINTETICA;
        } else {
            return erro(msg, "uso: fonte adc | sintetica");
        }
        if (msg != NULL) {
            *msg = "ok (vale depois de 'salva' e 'reinicia')";
        }
        return MU_CMD_ALTEROU_BOOT;
    }
    if (strcmp(c, "perfil") == 0) {
        mu_teste_t novo = *t;
        if (n != 2 || !mu_teste_perfil(&novo, tok[1])) {
            return erro(msg, "uso: perfil padrao | evento | regime");
        }
        *t = novo;
        if (msg != NULL) {
            *msg = "ok (vale no proximo quadro)";
        }
        return MU_CMD_ALTEROU;
    }
    if (strcmp(c, "sint") == 0) {
        return comando_sint(t, tok, n, msg);
    }
    return erro(msg, "comando desconhecido (use 'ajuda')");
}

int mu_teste_descreve(const mu_teste_t *t, char *buf, size_t cap)
{
    unsigned pos = (unsigned)t->posicao < 3u ? (unsigned)t->posicao : 0u;
    return snprintf(buf, cap,
                    "fonte=%s | gerador: %.1f A -> %.1f A, inicio %lu ms, duracao %lu ms, periodo %lu ms, "
                    "harmonicas %u/%u/%u %%, degrau no %s do quadro | verifica_m2=%s eco=%s",
                    t->fonte == MU_FONTE_SINTETICA ? "sintetica" : "adc",
                    (double)t->corrente_a, (double)t->final_a, (unsigned long)t->inicio_ms,
                    (unsigned long)t->duracao_ms, (unsigned long)t->periodo_ms,
                    (unsigned)t->h_pct[0], (unsigned)t->h_pct[1], (unsigned)t->h_pct[2], NOMES_POS[pos],
                    t->verifica_m2 ? "on" : "off", t->eco ? "on" : "off");
}

const char *mu_teste_ajuda(void)
{
    return "comandos: mostra | fonte adc|sintetica | sint corrente|final <A> | "
           "sint inicio|duracao|periodo <ms> | sint harmonicas <h2> <h3> <h4> | "
           "sint posicao inicio|meio|fim | perfil padrao|evento|regime | salva | reinicia | "
           "verifica_m2 on|off (5200: receptor perdido apos 3 s) | eco on|off (porta 5900) | "
           "adc (liga/desliga o resumo do ADC em mV a cada 1 s)";
}
