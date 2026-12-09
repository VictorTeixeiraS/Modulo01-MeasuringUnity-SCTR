/*
 * ciclo.c - um quadro pela maquina de estados.
 */
#include "ciclo.h"

#include <string.h>

void ciclo_init(ciclo_t *c, fsm_t *fsm, const det_param_t *param)
{
    c->fsm = fsm;
    detector_init(&c->det);
    c->param = *param;
    c->reconhecer = false;
}

void ciclo_param(ciclo_t *c, const det_param_t *param)
{
    c->param = *param;
}

void ciclo_reconhece(ciclo_t *c)
{
    c->reconhecer = true;
}

void ciclo_quadro(ciclo_t *c, bool valido, float i_rms, int64_t agora_ms, ciclo_saida_t *out)
{
    memset(out, 0, sizeof(*out));
    out->estado = c->fsm->estado;
    if (!valido) {
        return;
    }

    /* 1. Detector sempre roda; o reconhecimento so vale em evento e e consumido aqui */
    bool reconhecer = c->reconhecer;
    c->reconhecer = false;
    out->det = avalia_evento(&c->det, &c->param, i_rms, reconhecer, agora_ms);
    out->inicio_evento = out->det.motivo == DET_MOTIVO_ACIMA;

    /* 2. E4 decide: E5, E2 (sem link) ou E9 (desabilitado) */
    estado_t e = fsm_processa(c->fsm, EV_QUADRO_PROCESSADO, agora_ms);
    if (e != E5_AVALIA_EVENTO) {
        out->estado = e;
        return;
    }

    /* 3. E5 -> E6 / E7 / E8 pelos eventos do detector */
    evento_t ev[2];
    int n = det_eventos_fsm(&out->det, ev);
    for (int i = 0; i < n; i++) {
        e = fsm_processa(c->fsm, ev[i], agora_ms);
    }
    out->modo_evento = (e == E7_TRANSITORIO || e == E8_EVENTO);
    out->ts_deteccao_ms = out->modo_evento ? out->det.ts_deteccao_ms : 0;

    /* 4 e 5. E10: publica a medida; volta para E4 */
    if (fsm_processa(c->fsm, EV_PACOTE_PRONTO, agora_ms) == E10_ENVIO) {
        out->publicar = true;
        e = fsm_processa(c->fsm, EV_ENVIO_CONCLUIDO, agora_ms);
    }
    out->estado = e;
}
