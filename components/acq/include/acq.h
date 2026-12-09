/*
 * acq.h - aquisicao (adc_continuous + DMA, ou fonte sintetica) e acq_task (Core 1).
 * acq_task: decimacao, RMS, Goertzel (dsp), detector e maquina de estados (ciclo).
 */
#ifndef ACQ_H
#define ACQ_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "soc/soc_caps.h"
#include "dsp.h"
#include "fsm.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ACQ_GPIO_IA              36   /* ADC1 canal 0 */
#define ACQ_GPIO_VREF            35   /* ADC1 canal 7 */
#define ACQ_N_CANAIS             2
#define ACQ_FS_CANAL_HZ          19200
#define ACQ_FS_TOTAL_HZ          (ACQ_FS_CANAL_HZ * ACQ_N_CANAIS)   /* 38.400 Hz */
#define ACQ_PONTOS_QUADRO        DSP_PONTOS_QUADRO                  /* 10 decimados por canal: 2,08 ms */
#define ACQ_AMOSTRAS_QUADRO      (ACQ_PONTOS_QUADRO * DSP_FATOR_DECIMACAO)  /* 40 por canal */
#define ACQ_CONV_QUADRO          (ACQ_AMOSTRAS_QUADRO * ACQ_N_CANAIS)       /* 80 */
#define ACQ_BYTES_QUADRO         (ACQ_CONV_QUADRO * SOC_ADC_DIGI_RESULT_BYTES)
#define ACQ_PERIODO_QUADRO_US    2083                               /* 40 / 19.200 s */
#define ACQ_ESPERA_REFERENCIA_MS 3000                               /* E1: 3 s pela referencia */
#define ACQ_VREF_MIN_MV          1400                               /* 1,65 V esperado */
#define ACQ_VREF_MAX_MV          1900

_Static_assert(ACQ_FS_TOTAL_HZ >= SOC_ADC_SAMPLE_FREQ_THRES_LOW,
               "frequencia do adc_continuous abaixo do minimo do driver");
_Static_assert(ACQ_AMOSTRAS_QUADRO == DSP_BRUTAS_QUADRO, "quadro do ADC diferente do dsp");

/* Ultima medida publicada pela acq_task (buffer duplo, lida pelo tx_scheduler) */
typedef struct {
    uint32_t n_quadro;
    int64_t  t_ms;                     /* esp_timer (ms desde o boot) */
    float    ia;                       /* A, calibrado */
    float    harm_a[DSP_N_HARMONICAS]; /* A */
    estado_t estado;                   /* estado no fim do quadro */
    bool     publicar;                 /* o quadro passou por E10 (E9/E2 nao publicam) */
    bool     modo_evento;              /* false = 99/1, true = 99/2 */
    int64_t  ts_deteccao_ms;           /* esp_timer (ms desde o boot), valido se modo_evento */
} acq_medida_t;

/* Configura filas, o adc_continuous (ou o gerador sintetico) e a calibracao. */
esp_err_t acq_init(void);

/* Inicia o DMA (ou o esp_timer da fonte sintetica). Chamar depois de criar a acq_task. */
esp_err_t acq_start(void);

/* Copia a ultima medida publicada. Retorna false se ainda nao ha medida. */
bool acq_le_ultima(acq_medida_t *out);

/*
 * Entrega um evento a maquina de estados. Nao bloqueia; false se a fila estiver cheia.
 * EV_RECONHECIDO (100/10) vai para o detector e sai de E8 no proximo quadro.
 */
bool acq_envia_evento(evento_t ev);

/*
 * Resumo das amostras brutas do ultimo segundo (480 quadros), em mV, para o comando
 * "adc" da serial (diagnostico de bancada). ia_rms_mv e o RMS de (IA - VREF), isto e,
 * a tensao AC no burden. Retorna false se ainda nao ha um segundo completo.
 */
typedef struct {
    float    ia_min_mv;
    float    ia_max_mv;
    float    ia_media_mv;
    float    ia_rms_mv;      /* RMS de IA - VREF (tensao AC no burden) */
    float    ia_ac_rms_mv;   /* RMS do IA em torno da propria media */
    float    ref_min_mv;
    float    ref_max_mv;
    float    ref_media_mv;
    float    ref_ac_rms_mv;  /* RMS do VREF em torno da propria media (ruido da referencia) */
    uint32_t n_janela;      /* contador de janelas publicadas */
} acq_estat_adc_t;
bool acq_estat_adc(acq_estat_adc_t *out);

/* Estado atual da maquina (leitura atomica; pode estar um evento atrasada) */
estado_t acq_estado(void);

/* Tarefa acq_task (Core 1, prioridade mais alta da aplicacao) */
void acq_task(void *arg);

#ifdef __cplusplus
}
#endif

#endif /* ACQ_H */
