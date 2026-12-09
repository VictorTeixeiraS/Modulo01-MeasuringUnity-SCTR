/*
 * mu_teste.h - modos de teste ativados em tempo de execucao (firmware unico).
 * C puro (testado em test_host/test_teste.c): configuracao e interpretador dos
 * comandos da serial. A persistencia na NVS e a troca atomica ficam em mu_config.c.
 *
 * Comandos (uma linha por comando, na serial do monitor):
 *   ajuda                          lista os comandos
 *   mostra                         configuracao atual
 *   fonte adc | sintetica          fonte do sinal (vale depois de salva + reinicia)
 *   sint corrente <A>              amplitude antes do degrau (A RMS, 0 a 100)
 *   sint final <A>                 amplitude depois do degrau (A RMS, 0 a 100)
 *   sint inicio <ms>               primeiro degrau (ms desde o boot; 0 = sem degrau)
 *   sint duracao <ms>              duracao do degrau (0 = permanente)
 *   sint periodo <ms>              repeticao (0 = uma vez)
 *   sint harmonicas <h2> <h3> <h4> % da fundamental (0 a 100)
 *   sint posicao inicio|meio|fim   posicao do degrau dentro do quadro de 40 amostras
 *   perfil padrao | evento | regime  conjuntos prontos (ver mu_teste_perfil)
 *   salva                          grava na NVS (vale nos proximos boots)
 *   reinicia                       reinicia a placa
 * Os parametros do gerador valem na hora (proximo quadro); a fonte so no boot.
 */
#ifndef MU_TESTE_H
#define MU_TESTE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MU_TESTE_VERSAO  3u   /* 2: verifica_m2; 3: eco */

typedef enum {
    MU_FONTE_ADC = 0,
    MU_FONTE_SINTETICA = 1
} mu_fonte_t;

typedef enum {
    MU_POS_INICIO = 0,   /* amostra 0 do quadro */
    MU_POS_MEIO = 1,     /* amostra 20 */
    MU_POS_FIM = 2       /* amostra 39 */
} mu_posicao_t;

typedef struct {
    uint32_t     versao;
    mu_fonte_t   fonte;
    float        corrente_a;     /* antes do degrau (A RMS) */
    float        final_a;        /* depois do degrau (A RMS) */
    uint32_t     inicio_ms;      /* 0 = sem degrau */
    uint32_t     duracao_ms;     /* 0 = permanente */
    uint32_t     periodo_ms;     /* 0 = uma vez */
    uint8_t      h_pct[3];       /* harmonicas 2, 3 e 4 */
    mu_posicao_t posicao;
    uint8_t      verifica_m2;    /* 1 (padrao) = derruba a 5200 apos 3 s sem linhas; 0 = so bancada */
    uint8_t      eco;            /* 0 (padrao) = eco da porta 5900 parado; 1 = ligado (bancada, F3) */
} mu_teste_t;

typedef enum {
    MU_CMD_VAZIO = 0,     /* linha vazia: nada a fazer */
    MU_CMD_ALTEROU,       /* parametro alterado (vale no proximo quadro) */
    MU_CMD_ALTEROU_BOOT,  /* alterado, mas so vale depois de salva + reinicia (fonte) */
    MU_CMD_MOSTRA,
    MU_CMD_AJUDA,
    MU_CMD_SALVA,
    MU_CMD_REINICIA,
    MU_CMD_ADC,           /* liga/desliga o resumo do ADC (mV por canal) a cada 1 s */
    MU_CMD_ALTEROU_NVS,   /* alterado e deve ser gravado na NVS ja (vale na hora) */
    MU_CMD_ERRO           /* comando invalido: *t inalterado, msg explica */
} mu_cmd_t;

/* Padrao: ADC real; gerador com 10 A -> 34 A aos 15 s, 500 ms, a cada 10 s, 5 % de 3a */
void mu_teste_padrao(mu_teste_t *t);

/* Confere todos os campos (ao carregar da NVS) */
bool mu_teste_valido(const mu_teste_t *t);

/*
 * Perfis prontos (so mudam o gerador, nao a fonte):
 *   padrao  10 A -> 34 A (4L) aos 15 s, por 500 ms, a cada 10 s
 *   evento  10 A -> 34 A aos 5 s, por 2 s, a cada 4 s (metade do tempo em evento)
 *   regime  10 A sem degrau
 * Retorna false se o nome nao existe.
 */
bool mu_teste_perfil(mu_teste_t *t, const char *nome);

/*
 * Interpreta uma linha. Em erro, *t fica inalterado. 'msg' recebe um texto fixo
 * (sem alocacao) para o usuario; pode ser "".
 */
mu_cmd_t mu_teste_comando(mu_teste_t *t, const char *linha, const char **msg);

/* Descricao em uma linha da configuracao, para o log */
int mu_teste_descreve(const mu_teste_t *t, char *buf, size_t cap);

const char *mu_teste_ajuda(void);

#ifdef __cplusplus
}
#endif

#endif /* MU_TESTE_H */
