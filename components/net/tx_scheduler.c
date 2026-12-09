/*
 * tx_scheduler.c - decide quando cada 99/x sai (Core 1, periodo de 1 ms).
 *
 * A cada tick le a ultima medida publicada pela acq_task (buffer duplo, sem lock):
 *   - modo normal (E6): 99/1 para todos os receptores conectados a cada
 *     intervaloEnvioMs (100/11);
 *   - modo evento (E7/E8): 99/2 conforme a politica_envio (1 ms para todos pelo
 *     contrato; por destino com MU_EVENTO_TAXA_POR_DESTINO). No primeiro 99/2 de
 *     cada evento todos os destinos saem no mesmo tick, com primeiro_99_2 = true
 *     (o GPIO 26 desce antes do envio);
 *   - quadro que nao passou por E10 (E2, E9, janela incompleta): nada sai.
 * O pedido vai para a net_tx_task por net_pede (fila, sem mutex, sem esperar):
 * seq, ts e o JSON sao montados no Core 0.
 *
 * Desvio documentado (README, notas da F5): o "incrementa seq, preenche ts" de E10
 * acontece na net_tx_task, que e o unico ponto que atribui seq.
 */
#include "net.h"

#include <string.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "acq.h"
#include "diag.h"
#include "mu_config.h"

#define TX_PERIODO_MS  1

static void preenche_medida(net_pedido_t *p, const acq_medida_t *m)
{
    const mu_rede_cfg_t *r = mu_config_rede();
    proto_medida_t *pm = &p->u.medida.m;
    pm->id_mu = r->id_mu;
    pm->id_ativo = r->id_ativo;
    pm->ia = m->ia;
    pm->ib = 0.0f;   /* sensor unico na fase A */
    pm->ic = 0.0f;
    pm->tem_freq = false;
    pm->tem_harm = true;
    memcpy(pm->harm_a, m->harm_a, sizeof(pm->harm_a));
}

/* Estado do escalonador de envio (so esta tarefa usa) */
typedef struct {
    politica_envio_t pol;
    net_pedido_t     p;                  /* fora da pilha */
    int64_t          proximo_normal_ms;
    int64_t          ts_evento_atual;    /* tsDeteccao (esp_timer) do evento em curso */
    int64_t          ts_det_epoch_ms;    /* o mesmo em epoch ms, calculado uma vez por evento */
    bool             primeiro_pendente;
} tx_estado_t;

static tx_estado_t s_tx;

/* Um tick de 1 ms: decide e pede o envio, sem bloquear */
static void tick(tx_estado_t *e)
{
    acq_medida_t m;
    if (!acq_le_ultima(&m) || !m.publicar) {
        e->ts_evento_atual = -1;
        return;
    }
    uint8_t conectados = net_receptores_conectados();
    int64_t agora_ms = esp_timer_get_time() / 1000;
    net_pedido_t *p = &e->p;

    if (m.modo_evento) {
        if (m.ts_deteccao_ms != e->ts_evento_atual) {
            /* evento novo: todos os destinos no proximo tick, primeiro 99/2 marcado */
            e->ts_evento_atual = m.ts_deteccao_ms;
            /* tsDeteccao em epoch ms: converte do relogio monotonico (esp_timer) uma vez,
               para todos os 99/2 do evento levarem o mesmo valor */
            e->ts_det_epoch_ms = net_agora_ms() - (agora_ms - m.ts_deteccao_ms);
            politica_reinicia(&e->pol);
            e->primeiro_pendente = true;
        }
        uint8_t vencidos = politica_vencidos(&e->pol, agora_ms) & conectados;
        if (vencidos == 0u) {
            return;
        }
        memset(p, 0, sizeof(*p));
        p->tipo = PKT_99_2;
        p->destinos = vencidos;
        p->primeiro_99_2 = e->primeiro_pendente;
        preenche_medida(p, &m);
        p->u.medida.ts_deteccao_ms = e->ts_det_epoch_ms;
        p->u.medida.fases[0] = 'A';
        if (net_pede(p)) {
            e->primeiro_pendente = false;
        }
        e->proximo_normal_ms = agora_ms;   /* ao voltar ao normal, o 99/1 sai na hora */
        return;
    }

    e->ts_evento_atual = -1;
    if (conectados == 0u || agora_ms < e->proximo_normal_ms) {
        return;
    }
    int intervalo = mu_config_param()->intervalo_envio_ms;
    /* grade sem deriva; se atrasou mais de um intervalo, recomeca de agora */
    e->proximo_normal_ms = (agora_ms - e->proximo_normal_ms > intervalo) ? agora_ms + intervalo
                                                                         : e->proximo_normal_ms + intervalo;
    memset(p, 0, sizeof(*p));
    p->tipo = PKT_99_1;
    p->destinos = conectados;
    preenche_medida(p, &m);
    (void)net_pede(p);
}

void tx_scheduler(void *arg)
{
    (void)arg;
    uint16_t periodos[NET_N_DEST];
    net_periodos_evento(periodos);
    politica_init(&s_tx.pol, periodos);
    s_tx.proximo_normal_ms = 0;
    s_tx.ts_evento_atual = -1;
    s_tx.primeiro_pendente = false;

    TickType_t ultimo = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&ultimo, pdMS_TO_TICKS(TX_PERIODO_MS));
        int64_t t0 = diag_ciclo_inicio();
        diag_heartbeat(DIAG_T_TX_SCHEDULER);
        tick(&s_tx);
        diag_ciclo_fim(DIAG_TEMPO_TX_SCHEDULER, t0);
    }
}
