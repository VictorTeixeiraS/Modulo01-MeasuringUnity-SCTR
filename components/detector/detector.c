/*
 * detector.c - detector de degraus de corrente.
 */
#include "detector.h"

#include <math.h>
#include <string.h>

det_param_t detector_param_padrao(float limiar_a)
{
    det_param_t p = {
        .limiar_a = limiar_a,
        .alfa = DET_ALFA_PADRAO,
        .n_confirma = DET_N_CONFIRMA,
        .m_estaveis = DET_M_ESTAVEIS,
        .timeout_ms = DET_TIMEOUT_EVENTO_MS,
    };
    return p;
}

void detector_init(detector_t *d)
{
    memset(d, 0, sizeof(*d));
    d->modo = DET_MODO_NORMAL;
}

static void volta_ao_normal(detector_t *d, float i_rms)
{
    d->modo = DET_MODO_NORMAL;
    d->i_ref = i_rms;   /* nova referencia: o nivel atual */
    d->cont_acima = 0;
    d->cont_estavel = 0;
}

det_resultado_t avalia_evento(detector_t *d, const det_param_t *p, float i_rms, bool reconhecer,
                              int64_t agora_ms)
{
    det_resultado_t r = { .anterior = d->modo, .novo = d->modo, .motivo = DET_MOTIVO_NENHUM };

    if (!d->iniciado) {
        d->i_ref = i_rms;   /* primeiro quadro valido: sem degrau por definicao */
        d->iniciado = true;
    }
    float delta = fabsf(i_rms - d->i_ref);
    float limiar = p->limiar_a;
    float saida = DET_HISTERESE * limiar;
    r.delta_a = delta;

    switch (d->modo) {
    case DET_MODO_NORMAL:
        if (delta > limiar) {
            d->modo = DET_MODO_TRANSITORIO;
            d->ts_deteccao_ms = agora_ms;
            d->cont_acima = 0;
            r.motivo = DET_MOTIVO_ACIMA;
        } else {
            d->i_ref += p->alfa * (i_rms - d->i_ref);   /* so em modo normal */
        }
        break;

    case DET_MODO_TRANSITORIO:
        if (delta < saida) {
            d->modo = DET_MODO_NORMAL;      /* estabilizou: I_ref continua a antiga */
            d->cont_acima = 0;
            r.motivo = DET_MOTIVO_ESTABILIZOU;
        } else if (delta > limiar && ++d->cont_acima >= p->n_confirma) {
            d->modo = DET_MODO_EVENTO;
            d->ts_inicio_evento_ms = agora_ms;
            d->cont_estavel = 0;
            r.motivo = DET_MOTIVO_CONFIRMADO;
        }
        break;

    case DET_MODO_EVENTO:
        if (reconhecer) {
            volta_ao_normal(d, i_rms);
            r.motivo = DET_MOTIVO_RECONHECIDO;
        } else if (agora_ms - d->ts_inicio_evento_ms >= p->timeout_ms) {
            volta_ao_normal(d, i_rms);
            r.motivo = DET_MOTIVO_TIMEOUT;
        } else if (delta < saida) {
            if (++d->cont_estavel >= p->m_estaveis) {
                volta_ao_normal(d, i_rms);
                r.motivo = DET_MOTIVO_M_ESTAVEIS;
            }
        } else {
            d->cont_estavel = 0;
        }
        break;
    }

    r.novo = d->modo;
    r.ts_deteccao_ms = d->ts_deteccao_ms;
    return r;
}

int det_eventos_fsm(const det_resultado_t *r, evento_t ev[2])
{
    switch (r->anterior) {
    case DET_MODO_NORMAL:
        ev[0] = (r->novo == DET_MODO_NORMAL) ? EV_DELTA_NORMAL : EV_DELTA_ACIMA;
        return 1;

    case DET_MODO_TRANSITORIO:
        ev[0] = EV_DELTA_ACIMA;   /* E5 -> E7: o transitorio decide em E7 */
        if (r->novo == DET_MODO_EVENTO) {
            ev[1] = EV_DELTA_CONFIRMADO;
            return 2;
        }
        if (r->novo == DET_MODO_NORMAL) {
            ev[1] = EV_ESTABILIZOU;
            return 2;
        }
        return 1;

    case DET_MODO_EVENTO:
        ev[0] = EV_DELTA_CONFIRMADO;   /* E5 -> E8: o evento decide em E8 */
        if (r->novo == DET_MODO_NORMAL) {
            switch (r->motivo) {
            case DET_MOTIVO_RECONHECIDO: ev[1] = EV_RECONHECIDO; break;
            case DET_MOTIVO_TIMEOUT:     ev[1] = EV_TIMEOUT_EVENTO; break;
            default:                     ev[1] = EV_M_ESTAVEIS; break;
            }
            return 2;
        }
        return 1;
    }
    ev[0] = EV_DELTA_NORMAL;
    return 1;
}

const char *det_modo_nome(det_modo_t m)
{
    switch (m) {
    case DET_MODO_NORMAL:      return "NORMAL";
    case DET_MODO_TRANSITORIO: return "TRANSITORIO";
    case DET_MODO_EVENTO:      return "EVENTO";
    }
    return "?";
}
