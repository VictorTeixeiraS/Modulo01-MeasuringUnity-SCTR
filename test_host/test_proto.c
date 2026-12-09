/*
 * test_proto.c - montagem (1/1, 99/1, 99/2, 100/12) e leitura (1/1, 100/10, 100/11).
 * Leitura: JSON malformado, campos faltando, tipo errado e valores fora da faixa.
 */
#include <math.h>
#include <string.h>

#include "proto.h"
#include "teste.h"

static const proto_cab_t CAB = { .id_origem = 3, .seq = 4529, .ts_ms = 1792790360300LL };

static const proto_medida_t MED = {
    .id_mu = 3, .id_ativo = "ALIM-03", .ia = 12.4f, .ib = 0.0f, .ic = 0.0f,
    .tem_freq = true, .freq = 60.0f,
    .tem_harm = true, .harm_a = { 12.4f, 0.1f, 0.4f, 0.2f },
};

/* ======================= montagem ======================= */

static void constantes_do_contrato(void)
{
    VERIFICA(PROTO_VERSAO == 1);
    VERIFICA(PROTO_JANELA_MS == 17);
    VERIFICA(PROTO_N_PONTOS == 80);
    VERIFICA(PROTO_N_HARM == 4);
}

static void monta_1_1(void)
{
    char buf[PROTO_MAX_LINHA];
    int n = proto_monta_1_1(buf, sizeof(buf), &CAB);
    const char *esperado =
        "{\"tipo\":\"1/1\",\"versao\":1,\"modulo\":\"1\",\"idOrigem\":3,\"seq\":4529,"
        "\"ts\":1792790360300,\"intervaloMs\":1000}\n";
    VERIFICA(n == (int)strlen(esperado));
    VERIFICA(strcmp(buf, esperado) == 0);
}

/* Mesmo exemplo de 99/1 do CLAUDE.md (secao 7) */
static void monta_99_1_exemplo_do_contrato(void)
{
    char buf[PROTO_MAX_LINHA];
    int n = proto_monta_99_1(buf, sizeof(buf), &CAB, &MED);
    const char *esperado =
        "{\"tipo\":\"99/1\",\"versao\":1,\"modulo\":\"1\",\"idOrigem\":3,\"seq\":4529,"
        "\"ts\":1792790360300,\"idMU\":3,\"idAtivo\":\"ALIM-03\",\"modo\":\"NORMAL\","
        "\"janelaMs\":17,\"nPontos\":80,\"ia\":12.4,\"ib\":0.0,\"ic\":0.0,\"freq\":60.0,"
        "\"harmA\":[12.4,0.1,0.4,0.2]}\n";
    VERIFICA(n == (int)strlen(esperado));
    VERIFICA(strcmp(buf, esperado) == 0);
}

static void monta_99_1_sem_opcionais(void)
{
    proto_medida_t m = { .id_mu = 3, .id_ativo = "ALIM-03", .ia = 10.0f };
    char buf[PROTO_MAX_LINHA];
    VERIFICA(proto_monta_99_1(buf, sizeof(buf), &CAB, &m) > 0);
    VERIFICA(strstr(buf, "\"ia\":10.0,\"ib\":0.0,\"ic\":0.0}\n") != NULL);
    VERIFICA(strstr(buf, "freq") == NULL);
    VERIFICA(strstr(buf, "harmA") == NULL);
}

static void monta_99_2(void)
{
    char buf[PROTO_MAX_LINHA];
    int n = proto_monta_99_2(buf, sizeof(buf), &CAB, &MED, "A", 1792790360290LL);
    const char *esperado =
        "{\"tipo\":\"99/2\",\"versao\":1,\"modulo\":\"1\",\"idOrigem\":3,\"seq\":4529,"
        "\"ts\":1792790360300,\"idMU\":3,\"idAtivo\":\"ALIM-03\",\"modo\":\"EVENTO\","
        "\"janelaMs\":17,\"nPontos\":80,\"ia\":12.4,\"ib\":0.0,\"ic\":0.0,\"freq\":60.0,"
        "\"harmA\":[12.4,0.1,0.4,0.2],\"fasesDiscrepantes\":[\"A\"],\"tsDeteccao\":1792790360290}\n";
    VERIFICA(n == (int)strlen(esperado));
    VERIFICA(strcmp(buf, esperado) == 0);
}

static void monta_99_2_varias_fases_e_invalidas(void)
{
    char buf[PROTO_MAX_LINHA];
    VERIFICA(proto_monta_99_2(buf, sizeof(buf), &CAB, &MED, "AC", 1) > 0);
    VERIFICA(strstr(buf, "\"fasesDiscrepantes\":[\"A\",\"C\"]") != NULL);
    VERIFICA(proto_monta_99_2(buf, sizeof(buf), &CAB, &MED, "", 1) == -1);
    VERIFICA(proto_monta_99_2(buf, sizeof(buf), &CAB, &MED, "D", 1) == -1);
    VERIFICA(proto_monta_99_2(buf, sizeof(buf), &CAB, &MED, NULL, 1) == -1);
}

static void monta_100_12(void)
{
    char buf[PROTO_MAX_LINHA];
    int n = proto_monta_100_12(buf, sizeof(buf), &CAB, 3, "77", true, "");
    const char *esperado =
        "{\"tipo\":\"100/12\",\"versao\":1,\"modulo\":\"1\",\"idOrigem\":3,\"seq\":4529,"
        "\"ts\":1792790360300,\"idRequisicao\":77,\"idMU\":3,\"aceito\":true,\"motivo\":\"\"}\n";
    VERIFICA(n == (int)strlen(esperado));
    VERIFICA(strcmp(buf, esperado) == 0);

    /* idRequisicao em string e rejeicao com motivo */
    VERIFICA(proto_monta_100_12(buf, sizeof(buf), &CAB, 3, "\"req-9\"", false, "habilitado deve ser 0 ou 1") > 0);
    VERIFICA(strstr(buf, "\"idRequisicao\":\"req-9\"") != NULL);
    VERIFICA(strstr(buf, "\"aceito\":false,\"motivo\":\"habilitado deve ser 0 ou 1\"}") != NULL);
}

static void monta_100_12_rejeita_campos_inseguros(void)
{
    char buf[PROTO_MAX_LINHA];
    VERIFICA(proto_monta_100_12(buf, sizeof(buf), &CAB, 3, "", true, "") == -1);
    VERIFICA(proto_monta_100_12(buf, sizeof(buf), &CAB, 3, "77}", true, "") == -1);
    VERIFICA(proto_monta_100_12(buf, sizeof(buf), &CAB, 3, "\"a\"b\"", true, "") == -1);
    VERIFICA(proto_monta_100_12(buf, sizeof(buf), &CAB, 3, "77", false, "com \"aspas\"") == -1);
}

static void buffer_pequeno_falha(void)
{
    char buf[40];
    VERIFICA(proto_monta_1_1(buf, sizeof(buf), &CAB) == -1);
    VERIFICA(buf[0] == '\0');
    VERIFICA(proto_monta_99_2(buf, sizeof(buf), &CAB, &MED, "A", 1) == -1);
}

static void nan_vira_zero(void)
{
    proto_medida_t m = { .id_mu = 3, .id_ativo = "ALIM-03", .ia = NAN };
    char buf[PROTO_MAX_LINHA];
    VERIFICA(proto_monta_99_1(buf, sizeof(buf), &CAB, &m) > 0);
    VERIFICA(strstr(buf, "\"ia\":0.0") != NULL);
    VERIFICA(strstr(buf, "nan") == NULL);
}

static void id_ativo_com_aspas_rejeitado(void)
{
    proto_medida_t m = { .id_mu = 3, .id_ativo = "AL\"IM" };
    char buf[PROTO_MAX_LINHA];
    VERIFICA(proto_monta_99_1(buf, sizeof(buf), &CAB, &m) == -1);
}

/* ======================= leitura ======================= */

#define CAB_M3 "\"versao\":1,\"modulo\":\"3\",\"idOrigem\":3,\"seq\":10,\"ts\":1792790360300"
#define CAB_M2 "\"versao\":1,\"modulo\":\"2\",\"idOrigem\":2,\"seq\":11,\"ts\":1792790360300"

static int le(const char *s, proto_rx_t *rx, const char **motivo)
{
    return proto_le_linha(s, strlen(s), rx, motivo);
}

/* A linha deve ser rejeitada com um motivo que contenha 'trecho' */
static void rejeita(const char *linha, const char *trecho)
{
    proto_rx_t rx;
    const char *motivo = NULL;
    int r = le(linha, &rx, &motivo);
    VERIFICA(r == -1);
    VERIFICA(rx.tipo == PROTO_RX_INVALIDO);
    VERIFICA(motivo != NULL && strstr(motivo, trecho) != NULL);
    if (motivo == NULL || strstr(motivo, trecho) == NULL) {
        printf("    linha: %s\n    motivo: %s (esperado conter '%s')\n", linha,
               motivo ? motivo : "(null)", trecho);
    }
}

static void le_1_1(void)
{
    proto_rx_t rx;
    const char *motivo;
    VERIFICA(le("{\"tipo\":\"1/1\"," CAB_M2 ",\"intervaloMs\":1000}", &rx, &motivo) == 0);
    VERIFICA(rx.tipo == PROTO_RX_1_1);
    VERIFICA(strcmp(rx.modulo, "2") == 0 && rx.id_origem == 2 && rx.seq == 11);
    VERIFICA(rx.ts_ms == 1792790360300LL);
    VERIFICA(strcmp(motivo, "") == 0);
}

static void le_100_10(void)
{
    proto_rx_t rx;
    const char *motivo;
    const char *s = "{\"tipo\":\"100/10\"," CAB_M2
                    ",\"idMU\":3,\"comando\":0,\"parametro1\":0,\"idEvento\":42}";
    VERIFICA(le(s, &rx, &motivo) == 0);
    VERIFICA(rx.tipo == PROTO_RX_100_10);
    VERIFICA(rx.u.p100_10.id_mu == 3);
    VERIFICA(rx.u.p100_10.comando == 0);
    VERIFICA(strcmp(rx.u.p100_10.id_evento, "42") == 0);

    s = "{\"tipo\":\"100/10\"," CAB_M2 ",\"idMU\":3,\"comando\":2,\"parametro1\":2.5,\"idEvento\":\"ev-1\"}";
    VERIFICA(le(s, &rx, &motivo) == 0);
    VERIFICA(rx.u.p100_10.comando == 2);
    VERIFICA_PERTO(rx.u.p100_10.parametro1, 2.5, 1e-12);
    VERIFICA(strcmp(rx.u.p100_10.id_evento, "\"ev-1\"") == 0);
}

static void le_100_10_invalidos(void)
{
    rejeita("{\"tipo\":\"100/10\"," CAB_M2 ",\"comando\":0,\"parametro1\":0,\"idEvento\":1}", "idMU");
    rejeita("{\"tipo\":\"100/10\"," CAB_M2 ",\"idMU\":3,\"comando\":3,\"parametro1\":0,\"idEvento\":1}", "fora de 0..2");
    rejeita("{\"tipo\":\"100/10\"," CAB_M2 ",\"idMU\":3,\"comando\":\"0\",\"parametro1\":0,\"idEvento\":1}", "comando");
    rejeita("{\"tipo\":\"100/10\"," CAB_M2 ",\"idMU\":3,\"comando\":0.5,\"parametro1\":0,\"idEvento\":1}", "comando");
    rejeita("{\"tipo\":\"100/10\"," CAB_M2 ",\"idMU\":3,\"comando\":0,\"idEvento\":1}", "parametro1");
    rejeita("{\"tipo\":\"100/10\"," CAB_M2 ",\"idMU\":3,\"comando\":0,\"parametro1\":0}", "idEvento");
    rejeita("{\"tipo\":\"100/10\"," CAB_M2 ",\"idMU\":3,\"comando\":0,\"parametro1\":0,\"idEvento\":true}", "idEvento");
}

static void le_100_11(void)
{
    proto_rx_t rx;
    const char *motivo;
    const char *s = "{\"tipo\":\"100/11\"," CAB_M3
                    ",\"idRequisicao\":77,\"idMU\":3,\"parametro\":\"limiarDeltaI\",\"valor\":8.5}";
    VERIFICA(le(s, &rx, &motivo) == 0);
    VERIFICA(rx.tipo == PROTO_RX_100_11);
    VERIFICA(strcmp(rx.u.p100_11.id_requisicao, "77") == 0);
    VERIFICA(rx.u.p100_11.id_mu == 3);
    VERIFICA(strcmp(rx.u.p100_11.parametro, "limiarDeltaI") == 0);
    VERIFICA_PERTO(rx.u.p100_11.valor, 8.5, 1e-12);

    /* idRequisicao em string e ecoada com aspas */
    s = "{\"tipo\":\"100/11\"," CAB_M3 ",\"idRequisicao\":\"r-1\",\"idMU\":3,\"parametro\":\"habilitado\",\"valor\":0}";
    VERIFICA(le(s, &rx, &motivo) == 0);
    VERIFICA(strcmp(rx.u.p100_11.id_requisicao, "\"r-1\"") == 0);
}

static void le_100_11_invalidos(void)
{
    rejeita("{\"tipo\":\"100/11\"," CAB_M3 ",\"idMU\":3,\"parametro\":\"habilitado\",\"valor\":1}", "idRequisicao");
    rejeita("{\"tipo\":\"100/11\"," CAB_M3 ",\"idRequisicao\":1,\"parametro\":\"habilitado\",\"valor\":1}", "idMU");
    rejeita("{\"tipo\":\"100/11\"," CAB_M3 ",\"idRequisicao\":1,\"idMU\":3,\"valor\":1}", "parametro");
    rejeita("{\"tipo\":\"100/11\"," CAB_M3 ",\"idRequisicao\":1,\"idMU\":3,\"parametro\":\"\",\"valor\":1}", "parametro");
    rejeita("{\"tipo\":\"100/11\"," CAB_M3 ",\"idRequisicao\":1,\"idMU\":3,\"parametro\":7,\"valor\":1}", "parametro");
    rejeita("{\"tipo\":\"100/11\"," CAB_M3 ",\"idRequisicao\":1,\"idMU\":3,\"parametro\":\"habilitado\"}", "valor");
    rejeita("{\"tipo\":\"100/11\"," CAB_M3 ",\"idRequisicao\":1,\"idMU\":3,\"parametro\":\"habilitado\",\"valor\":\"1\"}", "valor");
    rejeita("{\"tipo\":\"100/11\"," CAB_M3 ",\"idRequisicao\":1,\"idMU\":3,"
            "\"parametro\":\"nome_de_parametro_longo_demais_para_o_buffer\",\"valor\":1}", "parametro");
}

static void le_json_malformado(void)
{
    rejeita("{\"tipo\":\"1/1\"", "malformado");
    rejeita("nao e json", "malformado");
    rejeita("{\"tipo\":\"1/1\",}", "malformado");
    rejeita("[1,2,3]", "nao e objeto");
    rejeita("\"so uma string\"", "nao e objeto");

    proto_rx_t rx;
    const char *motivo;
    VERIFICA(proto_le_linha("", 0, &rx, &motivo) == -1);
    VERIFICA(strstr(motivo, "vazia") != NULL);
    VERIFICA(proto_le_linha(NULL, 5, &rx, &motivo) == -1);
}

static void le_cabecalho_invalido(void)
{
    rejeita("{\"versao\":1,\"modulo\":\"2\",\"idOrigem\":2,\"seq\":1,\"ts\":1}", "tipo");
    rejeita("{\"tipo\":1,\"versao\":1,\"modulo\":\"2\",\"idOrigem\":2,\"seq\":1,\"ts\":1}", "tipo");
    rejeita("{\"tipo\":\"1/1\",\"modulo\":\"2\",\"idOrigem\":2,\"seq\":1,\"ts\":1,\"intervaloMs\":1000}", "versao");
    rejeita("{\"tipo\":\"1/1\",\"versao\":2,\"modulo\":\"2\",\"idOrigem\":2,\"seq\":1,\"ts\":1,\"intervaloMs\":1000}", "versao");
    rejeita("{\"tipo\":\"1/1\",\"versao\":1,\"modulo\":2,\"idOrigem\":2,\"seq\":1,\"ts\":1,\"intervaloMs\":1000}", "modulo");
    rejeita("{\"tipo\":\"1/1\",\"versao\":1,\"modulo\":\"2\",\"seq\":1,\"ts\":1,\"intervaloMs\":1000}", "idOrigem");
    rejeita("{\"tipo\":\"1/1\",\"versao\":1,\"modulo\":\"2\",\"idOrigem\":2,\"seq\":1.5,\"ts\":1,\"intervaloMs\":1000}", "seq");
    rejeita("{\"tipo\":\"1/1\",\"versao\":1,\"modulo\":\"2\",\"idOrigem\":2,\"seq\":1,\"ts\":\"1\",\"intervaloMs\":1000}", "ts");
    rejeita("{\"tipo\":\"1/1\"," CAB_M2 "}", "intervaloMs");
}

static void le_tipo_nao_aceito(void)
{
    /* 99/1 e 100/12 sao enviados pela MU, nao recebidos */
    rejeita("{\"tipo\":\"99/1\"," CAB_M2 "}", "tipo nao aceito");
    rejeita("{\"tipo\":\"100/12\"," CAB_M3 "}", "tipo nao aceito");
    rejeita("{\"tipo\":\"xyz\"," CAB_M3 "}", "tipo nao aceito");
}

static void le_com_lixo_depois_do_json(void)
{
    /* So a parte len e lida: a linha ja vem sem '\n' */
    const char *s = "{\"tipo\":\"1/1\"," CAB_M2 ",\"intervaloMs\":1000}";
    proto_rx_t rx;
    const char *motivo;
    VERIFICA(proto_le_linha(s, strlen(s), &rx, &motivo) == 0);
    VERIFICA(proto_le_linha(s, strlen(s) - 1, &rx, &motivo) == -1);   /* sem o '}' final */
}

int main(void)
{
    RODA(constantes_do_contrato);
    RODA(monta_1_1);
    RODA(monta_99_1_exemplo_do_contrato);
    RODA(monta_99_1_sem_opcionais);
    RODA(monta_99_2);
    RODA(monta_99_2_varias_fases_e_invalidas);
    RODA(monta_100_12);
    RODA(monta_100_12_rejeita_campos_inseguros);
    RODA(buffer_pequeno_falha);
    RODA(nan_vira_zero);
    RODA(id_ativo_com_aspas_rejeitado);
    RODA(le_1_1);
    RODA(le_100_10);
    RODA(le_100_10_invalidos);
    RODA(le_100_11);
    RODA(le_100_11_invalidos);
    RODA(le_json_malformado);
    RODA(le_cabecalho_invalido);
    RODA(le_tipo_nao_aceito);
    RODA(le_com_lixo_depois_do_json);
    return RESULTADO();
}
