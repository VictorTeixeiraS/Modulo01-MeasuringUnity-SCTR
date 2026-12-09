/*
 * fsm.c - maquina de estados da MU (tabela da secao 5 do CLAUDE.md).
 */
#include "fsm.h"

#include <stddef.h>

static const char *const NOMES_ESTADO[FSM_N_ESTADOS] = {
    [E1_INICIALIZACAO] = "E1_INICIALIZACAO",
    [E2_ERRO_REDE]     = "E2_ERRO_REDE",
    [E3_CONEXOES_TCP]  = "E3_CONEXOES_TCP",
    [E4_MEDIDAS]       = "E4_MEDIDAS",
    [E5_AVALIA_EVENTO] = "E5_AVALIA_EVENTO",
    [E6_NORMAL]        = "E6_NORMAL",
    [E7_TRANSITORIO]   = "E7_TRANSITORIO",
    [E8_EVENTO]        = "E8_EVENTO",
    [E9_DESABILITADO]  = "E9_DESABILITADO",
    [E10_ENVIO]        = "E10_ENVIO",
};

static const char *const NOMES_EVENTO[FSM_N_EVENTOS] = {
    [EV_REFERENCIA_OK]     = "REFERENCIA_OK",
    [EV_LINK_OK]           = "LINK_OK",
    [EV_LINK_CAIU]         = "LINK_CAIU",
    [EV_CONEXOES_ABERTAS]  = "CONEXOES_ABERTAS",
    [EV_QUADRO_PROCESSADO] = "QUADRO_PROCESSADO",
    [EV_HABILITADO]        = "HABILITADO",
    [EV_DESABILITADO]      = "DESABILITADO",
    [EV_DELTA_NORMAL]      = "DELTA_NORMAL",
    [EV_DELTA_ACIMA]       = "DELTA_ACIMA",
    [EV_DELTA_CONFIRMADO]  = "DELTA_CONFIRMADO",
    [EV_ESTABILIZOU]       = "ESTABILIZOU",
    [EV_M_ESTAVEIS]        = "M_ESTAVEIS",
    [EV_RECONHECIDO]       = "RECONHECIDO",
    [EV_TIMEOUT_EVENTO]    = "TIMEOUT_EVENTO",
    [EV_PACOTE_PRONTO]     = "PACOTE_PRONTO",
    [EV_ENVIO_CONCLUIDO]   = "ENVIO_CONCLUIDO",
};

void fsm_init(fsm_t *f, bool habilitado, fsm_log_fn log, void *log_ctx)
{
    f->estado = E1_INICIALIZACAO;
    f->link_ok = false;
    f->referencia_ok = false;
    f->habilitado = habilitado;
    f->log = log;
    f->log_ctx = log_ctx;
}

/* Atualiza as condicoes guardadas; vale em qualquer estado */
static void atualiza_flags(fsm_t *f, evento_t ev)
{
    switch (ev) {
    case EV_LINK_OK:       f->link_ok = true; break;
    case EV_LINK_CAIU:     f->link_ok = false; break;
    case EV_REFERENCIA_OK: f->referencia_ok = true; break;
    case EV_HABILITADO:    f->habilitado = true; break;
    case EV_DESABILITADO:  f->habilitado = false; break;
    default: break;
    }
}

/* Tabela de transicoes (secao 5). Retorna o proprio estado se o evento nao se aplica. */
static estado_t proximo_estado(const fsm_t *f, evento_t ev)
{
    switch (f->estado) {
    case E1_INICIALIZACAO:
        /* Decide quando a referencia esta pronta: link ok -> E3; sem link -> E2 */
        if (f->referencia_ok) {
            return f->link_ok ? E3_CONEXOES_TCP : E2_ERRO_REDE;
        }
        return E1_INICIALIZACAO;

    case E2_ERRO_REDE:
        return (ev == EV_LINK_OK) ? E1_INICIALIZACAO : E2_ERRO_REDE;

    case E3_CONEXOES_TCP:
        return (ev == EV_CONEXOES_ABERTAS) ? E4_MEDIDAS : E3_CONEXOES_TCP;

    case E4_MEDIDAS:
        if (ev == EV_LINK_CAIU) {
            return E2_ERRO_REDE;
        }
        if (ev == EV_DESABILITADO) {
            return E9_DESABILITADO;
        }
        if (ev == EV_QUADRO_PROCESSADO) {
            if (!f->link_ok) {
                return E2_ERRO_REDE;
            }
            return f->habilitado ? E5_AVALIA_EVENTO : E9_DESABILITADO;
        }
        return E4_MEDIDAS;

    case E5_AVALIA_EVENTO:
        switch (ev) {
        case EV_DELTA_NORMAL:     return E6_NORMAL;
        case EV_DELTA_ACIMA:      return E7_TRANSITORIO;
        case EV_DELTA_CONFIRMADO: return E8_EVENTO;
        default:                  return E5_AVALIA_EVENTO;
        }

    case E6_NORMAL:
        return (ev == EV_PACOTE_PRONTO) ? E10_ENVIO : E6_NORMAL;

    case E7_TRANSITORIO:
        switch (ev) {
        case EV_DELTA_CONFIRMADO: return E8_EVENTO;
        case EV_ESTABILIZOU:      return E6_NORMAL;
        case EV_PACOTE_PRONTO:    return E10_ENVIO;   /* envio do 99/2 (ver nota no README) */
        default:                  return E7_TRANSITORIO;
        }

    case E8_EVENTO:
        switch (ev) {
        case EV_RECONHECIDO:
        case EV_M_ESTAVEIS:
        case EV_TIMEOUT_EVENTO:   return E6_NORMAL;
        case EV_PACOTE_PRONTO:    return E10_ENVIO;   /* envio do 99/2 (ver nota no README) */
        default:                  return E8_EVENTO;
        }

    case E9_DESABILITADO:
        return (ev == EV_HABILITADO) ? E4_MEDIDAS : E9_DESABILITADO;

    case E10_ENVIO:
        return (ev == EV_ENVIO_CONCLUIDO) ? E4_MEDIDAS : E10_ENVIO;

    default:
        return f->estado;
    }
}

static void registra(fsm_t *f, estado_t anterior, evento_t ev, int64_t agora_ms)
{
    if (f->log != NULL) {
        transicao_t t = { .t_ms = agora_ms, .anterior = anterior, .evento = ev, .novo = f->estado };
        f->log(&t, f->log_ctx);
    }
}

estado_t fsm_processa(fsm_t *f, evento_t ev, int64_t agora_ms)
{
    if ((unsigned)ev >= FSM_N_EVENTOS) {
        return f->estado;
    }
    atualiza_flags(f, ev);

    estado_t anterior = f->estado;
    f->estado = proximo_estado(f, ev);
    if (f->estado != anterior) {
        registra(f, anterior, ev, agora_ms);
        /* E2 -> E1 com link de volta: E1 reavalia na hora (referencia ja pronta -> E3) */
        if (f->estado == E1_INICIALIZACAO) {
            anterior = f->estado;
            f->estado = proximo_estado(f, ev);
            if (f->estado != anterior) {
                registra(f, anterior, ev, agora_ms);
            }
        }
    }
    return f->estado;
}

const char *fsm_estado_nome(estado_t e)
{
    return ((unsigned)e < FSM_N_ESTADOS) ? NOMES_ESTADO[e] : "?";
}

const char *fsm_evento_nome(evento_t ev)
{
    return ((unsigned)ev < FSM_N_EVENTOS) ? NOMES_EVENTO[ev] : "?";
}

static bool estado_do_ciclo(estado_t e)
{
    return e == E4_MEDIDAS || e == E5_AVALIA_EVENTO || e == E6_NORMAL ||
           e == E7_TRANSITORIO || e == E8_EVENTO || e == E10_ENVIO;
}

bool fsm_transicao_ciclica(const transicao_t *t)
{
    /* O ciclo se repete a cada quadro, inclusive em E7/E8 (E5 decide de novo a cada quadro) */
    return estado_do_ciclo(t->anterior) && estado_do_ciclo(t->novo);
}
