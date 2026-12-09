/*
 * proto.c - montagem dos pacotes com snprintf em buffer fixo e leitura com cJSON.
 */
#include "proto.h"

#include <inttypes.h>
#include <math.h>

/* __builtin_isfinite evita a conversao double -> float do isfinite da MinGW */
#if defined(__GNUC__)
#define FINITO(x) __builtin_isfinite(x)
#else
#define FINITO(x) isfinite(x)
#endif
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"

/* ======================= Montagem ======================= */

/* Acumula snprintf em buf; marca erro se nao couber */
typedef struct {
    char  *buf;
    size_t cap;
    size_t len;
    bool   erro;
} escritor_t;

static void escreve(escritor_t *w, const char *fmt, ...)
{
    if (w->erro) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(w->buf + w->len, w->cap - w->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= w->cap - w->len) {
        w->erro = true;
        return;
    }
    w->len += (size_t)n;
}

/* JSON nao aceita nan/inf: valor nao finito vira 0 */
static double finito(float v)
{
    return FINITO(v) ? (double)v : 0.0;
}

/* Strings sao copiadas sem escape: so aceita caracteres que nao precisam de escape */
static bool string_segura(const char *s)
{
    if (s == NULL) {
        return false;
    }
    for (; *s != '\0'; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20u || c == '"' || c == '\\') {
            return false;
        }
    }
    return true;
}

static void escreve_cabecalho(escritor_t *w, const char *tipo, const proto_cab_t *cab)
{
    escreve(w, "{\"tipo\":\"%s\",\"versao\":%d,\"modulo\":\"%s\",\"idOrigem\":%d,"
               "\"seq\":%" PRId64 ",\"ts\":%" PRId64,
            tipo, PROTO_VERSAO, PROTO_MODULO, cab->id_origem, cab->seq, cab->ts_ms);
}

static void escreve_medida(escritor_t *w, const proto_medida_t *m, const char *modo)
{
    escreve(w, ",\"idMU\":%d,\"idAtivo\":\"%s\",\"modo\":\"%s\",\"janelaMs\":%d,\"nPontos\":%d,"
               "\"ia\":%.1f,\"ib\":%.1f,\"ic\":%.1f",
            m->id_mu, m->id_ativo, modo, PROTO_JANELA_MS, PROTO_N_PONTOS,
            finito(m->ia), finito(m->ib), finito(m->ic));
    if (m->tem_freq) {
        escreve(w, ",\"freq\":%.1f", finito(m->freq));
    }
    if (m->tem_harm) {
        escreve(w, ",\"harmA\":[%.1f,%.1f,%.1f,%.1f]",
                finito(m->harm_a[0]), finito(m->harm_a[1]), finito(m->harm_a[2]), finito(m->harm_a[3]));
    }
}

static int finaliza(escritor_t *w)
{
    escreve(w, "}\n");
    if (w->erro) {
        if (w->cap > 0) {
            w->buf[0] = '\0';
        }
        return -1;
    }
    return (int)w->len;
}

static int falha(char *buf, size_t cap)
{
    if (buf != NULL && cap > 0) {
        buf[0] = '\0';
    }
    return -1;
}

int proto_monta_1_1(char *buf, size_t cap, const proto_cab_t *cab)
{
    if (buf == NULL || cap == 0 || cab == NULL) {
        return falha(buf, cap);
    }
    escritor_t w = { .buf = buf, .cap = cap };
    escreve_cabecalho(&w, "1/1", cab);
    escreve(&w, ",\"intervaloMs\":%d", PROTO_INTERVALO_1_1_MS);
    return finaliza(&w);
}

int proto_monta_99_1(char *buf, size_t cap, const proto_cab_t *cab, const proto_medida_t *m)
{
    if (buf == NULL || cap == 0 || cab == NULL || m == NULL || !string_segura(m->id_ativo)) {
        return falha(buf, cap);
    }
    escritor_t w = { .buf = buf, .cap = cap };
    escreve_cabecalho(&w, "99/1", cab);
    escreve_medida(&w, m, "NORMAL");
    return finaliza(&w);
}

static bool fases_validas(const char *fases)
{
    if (fases == NULL || fases[0] == '\0' || strlen(fases) > 3) {
        return false;
    }
    for (const char *p = fases; *p != '\0'; p++) {
        if (*p != 'A' && *p != 'B' && *p != 'C') {
            return false;
        }
    }
    return true;
}

int proto_monta_99_2(char *buf, size_t cap, const proto_cab_t *cab, const proto_medida_t *m,
                     const char *fases, int64_t ts_deteccao_ms)
{
    if (buf == NULL || cap == 0 || cab == NULL || m == NULL || !string_segura(m->id_ativo) ||
        !fases_validas(fases)) {
        return falha(buf, cap);
    }
    escritor_t w = { .buf = buf, .cap = cap };
    escreve_cabecalho(&w, "99/2", cab);
    escreve_medida(&w, m, "EVENTO");
    escreve(&w, ",\"fasesDiscrepantes\":[");
    for (const char *p = fases; *p != '\0'; p++) {
        escreve(&w, "%s\"%c\"", (p == fases) ? "" : ",", *p);
    }
    escreve(&w, "],\"tsDeteccao\":%" PRId64, ts_deteccao_ms);
    return finaliza(&w);
}

/* Aceita um numero JSON simples ou uma string JSON segura entre aspas */
static bool id_json_valido(const char *s)
{
    if (s == NULL || s[0] == '\0') {
        return false;
    }
    size_t n = strlen(s);
    if (s[0] == '"') {
        if (n < 2 || s[n - 1] != '"') {
            return false;
        }
        for (size_t i = 1; i + 1 < n; i++) {
            unsigned char c = (unsigned char)s[i];
            if (c < 0x20u || c == '"' || c == '\\') {
                return false;
            }
        }
        return true;
    }
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        bool ok = (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E';
        if (!ok) {
            return false;
        }
    }
    return true;
}

int proto_monta_100_12(char *buf, size_t cap, const proto_cab_t *cab, int id_mu,
                       const char *id_requisicao_json, bool aceito, const char *motivo)
{
    if (motivo == NULL) {
        motivo = "";
    }
    if (buf == NULL || cap == 0 || cab == NULL || !id_json_valido(id_requisicao_json) ||
        !string_segura(motivo)) {
        return falha(buf, cap);
    }
    escritor_t w = { .buf = buf, .cap = cap };
    escreve_cabecalho(&w, "100/12", cab);
    escreve(&w, ",\"idRequisicao\":%s,\"idMU\":%d,\"aceito\":%s,\"motivo\":\"%s\"",
            id_requisicao_json, id_mu, aceito ? "true" : "false", motivo);
    return finaliza(&w);
}

/* ======================= Leitura ======================= */

/* Numero JSON inteiro que cabe em int64 (ts em ms cabe exatamente em double) */
static bool le_inteiro(const cJSON *obj, const char *campo, int64_t *out)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, campo);
    if (!cJSON_IsNumber(it)) {
        return false;
    }
    double v = it->valuedouble;
    if (!FINITO(v) || v != floor(v) || v < -9.0e15 || v > 9.0e15) {
        return false;
    }
    *out = (int64_t)v;
    return true;
}

static bool le_int(const cJSON *obj, const char *campo, int *out)
{
    int64_t v;
    if (!le_inteiro(obj, campo, &v) || v < INT32_MIN || v > INT32_MAX) {
        return false;
    }
    *out = (int)v;
    return true;
}

static bool le_numero(const cJSON *obj, const char *campo, double *out)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, campo);
    if (!cJSON_IsNumber(it) || !FINITO(it->valuedouble)) {
        return false;
    }
    *out = it->valuedouble;
    return true;
}

static bool le_texto(const cJSON *obj, const char *campo, char *dst, size_t cap)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, campo);
    if (!cJSON_IsString(it) || it->valuestring == NULL) {
        return false;
    }
    size_t n = strlen(it->valuestring);
    if (n == 0 || n >= cap) {
        return false;
    }
    memcpy(dst, it->valuestring, n + 1);
    return true;
}

/* Guarda um id (numero inteiro ou string segura) como texto JSON para ecoar */
static bool le_id_json(const cJSON *obj, const char *campo, char *dst, size_t cap)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, campo);
    int n;
    if (cJSON_IsNumber(it)) {
        double v = it->valuedouble;
        if (!FINITO(v) || v != floor(v) || v < -9.0e15 || v > 9.0e15) {
            return false;
        }
        n = snprintf(dst, cap, "%" PRId64, (int64_t)v);
    } else if (cJSON_IsString(it) && it->valuestring != NULL && string_segura(it->valuestring)) {
        n = snprintf(dst, cap, "\"%s\"", it->valuestring);
    } else {
        return false;
    }
    return n > 0 && (size_t)n < cap;
}

int proto_le_linha(const char *linha, size_t len, proto_rx_t *out, const char **motivo)
{
    const char *m = NULL;
    memset(out, 0, sizeof(*out));
    out->tipo = PROTO_RX_INVALIDO;

    if (linha == NULL || len == 0) {
        m = "linha vazia";
        goto fim;
    }
    if (len >= PROTO_MAX_LINHA * 2) {
        m = "linha longa demais";
        goto fim;
    }

    cJSON *raiz = cJSON_ParseWithLength(linha, len);
    if (raiz == NULL) {
        m = "JSON malformado";
        goto fim;
    }
    if (!cJSON_IsObject(raiz)) {
        m = "JSON nao e objeto";
        goto libera;
    }

    /* Cabecalho comum */
    char tipo[16];
    double versao;
    if (!le_texto(raiz, "tipo", tipo, sizeof(tipo))) {
        m = "campo 'tipo' ausente ou nao e string";
        goto libera;
    }
    if (!le_numero(raiz, "versao", &versao)) {
        m = "campo 'versao' ausente ou nao e numero";
        goto libera;
    }
    if (versao != (double)PROTO_VERSAO) {
        m = "versao nao suportada";
        goto libera;
    }
    if (!le_texto(raiz, "modulo", out->modulo, sizeof(out->modulo))) {
        m = "campo 'modulo' ausente ou nao e string";
        goto libera;
    }
    if (!le_int(raiz, "idOrigem", &out->id_origem)) {
        m = "campo 'idOrigem' ausente ou nao e inteiro";
        goto libera;
    }
    if (!le_inteiro(raiz, "seq", &out->seq)) {
        m = "campo 'seq' ausente ou nao e inteiro";
        goto libera;
    }
    if (!le_inteiro(raiz, "ts", &out->ts_ms)) {
        m = "campo 'ts' ausente ou nao e inteiro";
        goto libera;
    }

    if (strcmp(tipo, "1/1") == 0) {
        int intervalo;
        if (!le_int(raiz, "intervaloMs", &intervalo)) {
            m = "1/1: 'intervaloMs' ausente ou nao e inteiro";
            goto libera;
        }
        out->tipo = PROTO_RX_1_1;
    } else if (strcmp(tipo, "100/10") == 0) {
        proto_100_10_t *p = &out->u.p100_10;
        if (!le_int(raiz, "idMU", &p->id_mu)) {
            m = "100/10: 'idMU' ausente ou nao e inteiro";
        } else if (!le_int(raiz, "comando", &p->comando)) {
            m = "100/10: 'comando' ausente ou nao e inteiro";
        } else if (p->comando < 0 || p->comando > 2) {
            m = "100/10: 'comando' fora de 0..2";
        } else if (!le_numero(raiz, "parametro1", &p->parametro1)) {
            m = "100/10: 'parametro1' ausente ou nao e numero";
        } else if (!le_id_json(raiz, "idEvento", p->id_evento, sizeof(p->id_evento))) {
            m = "100/10: 'idEvento' ausente ou invalido";
        } else {
            out->tipo = PROTO_RX_100_10;
        }
    } else if (strcmp(tipo, "100/11") == 0) {
        proto_100_11_t *p = &out->u.p100_11;
        if (!le_id_json(raiz, "idRequisicao", p->id_requisicao, sizeof(p->id_requisicao))) {
            m = "100/11: 'idRequisicao' ausente ou invalido";
        } else if (!le_int(raiz, "idMU", &p->id_mu)) {
            m = "100/11: 'idMU' ausente ou nao e inteiro";
        } else if (!le_texto(raiz, "parametro", p->parametro, sizeof(p->parametro))) {
            m = "100/11: 'parametro' ausente, vazio ou longo demais";
        } else if (!le_numero(raiz, "valor", &p->valor)) {
            m = "100/11: 'valor' ausente ou nao e numero";
        } else {
            out->tipo = PROTO_RX_100_11;
        }
    } else {
        m = "tipo nao aceito pela MU";
    }

libera:
    cJSON_Delete(raiz);
fim:
    if (motivo != NULL) {
        *motivo = (m != NULL) ? m : "";
    }
    if (m != NULL) {
        out->tipo = PROTO_RX_INVALIDO;
        return -1;
    }
    return 0;
}
