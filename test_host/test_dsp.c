/*
 * test_dsp.c - decimacao, offset, RMS, Goertzel e calibracao com sinais sinteticos.
 */
#include <string.h>

#include "dsp.h"
#include "sinal.h"
#include "teste.h"

static float g_ia[DSP_BRUTAS_QUADRO];
static float g_ref[DSP_BRUTAS_QUADRO];
static long  g_n;   /* proxima amostra bruta do sinal (continua entre chamadas de roda) */

static void comeca(dsp_janela_t *j)
{
    dsp_janela_init(j);
    g_n = 0;
}

/* Passa os proximos 'quadros' quadros do sinal pela cadeia; devolve a ultima saida */
static dsp_saida_t roda(dsp_janela_t *j, const sinal_t *s, int quadros, float ganho, float offset)
{
    dsp_saida_t out = { 0 };
    for (int q = 0; q < quadros; q++) {
        sinal_quadro(s, g_n, g_ia, g_ref, DSP_BRUTAS_QUADRO);
        g_n += DSP_BRUTAS_QUADRO;
        VERIFICA(dsp_processa_quadro(j, g_ia, g_ref, DSP_BRUTAS_QUADRO, ganho, offset, &out));
    }
    return out;
}

static void constantes_do_quadro(void)
{
    VERIFICA(DSP_PONTOS_QUADRO == 10);
    VERIFICA(DSP_BRUTAS_QUADRO == 40);
    VERIFICA_PERTO(DSP_FS_HZ, 4800.0f, 1e-3);
    VERIFICA_PERTO(DSP_PERIODO_QUADRO_MS, 2.0833f, 1e-3);
    VERIFICA(DSP_PONTOS_JANELA % DSP_PONTOS_QUADRO == 0);   /* 8 quadros por ciclo */
}

static void conversao_mv_para_amperes(void)
{
    /* 33 mV no burden de 33 ohm = 1 mA no secundario = 2 A no primario */
    VERIFICA_PERTO(dsp_mv_para_amperes(33.0f), 2.0f, 1e-4);
    VERIFICA_PERTO(dsp_mv_para_amperes(0.0f), 0.0f, 1e-6);
    VERIFICA_PERTO(dsp_mv_para_amperes(-16.5f), -1.0f, 1e-4);
}

static void decimacao_media_de_4(void)
{
    float e[10] = { 1, 2, 3, 4, 10, 10, 10, 10, 7, 9 };
    float s[2];
    VERIFICA(dsp_decima(e, 10, 4, s) == 2);   /* sobra de 2 descartada */
    VERIFICA_PERTO(s[0], 2.5f, 1e-6);
    VERIFICA_PERTO(s[1], 10.0f, 1e-6);
    VERIFICA(dsp_decima(e, 10, 0, s) == 0);
    VERIFICA(dsp_decima(NULL, 10, 4, s) == 0);
}

static void janela_circular(void)
{
    dsp_janela_t j;
    dsp_janela_init(&j);
    VERIFICA(j.cheia == 0 && dsp_rms(&j) == 0.0f);
    float p[DSP_PONTOS_JANELA];
    for (int i = 0; i < DSP_PONTOS_JANELA; i++) {
        p[i] = 1.0f;
    }
    dsp_janela_insere(&j, p, 70);
    VERIFICA(j.cheia == 70 && dsp_rms(&j) == 0.0f);   /* ainda nao e 1 ciclo */
    dsp_janela_insere(&j, p, 15);
    VERIFICA(j.cheia == DSP_PONTOS_JANELA && j.idx == 5);
    VERIFICA_PERTO(dsp_rms(&j), 1.0f, 1e-6);
    /* Os 80 mais recentes valem 3: RMS 3 */
    for (int i = 0; i < DSP_PONTOS_JANELA; i++) {
        p[i] = 3.0f;
    }
    dsp_janela_insere(&j, p, DSP_PONTOS_JANELA);
    VERIFICA_PERTO(dsp_rms(&j), 3.0f, 1e-5);
}

static void rms_de_senoide_10_a(void)
{
    sinal_t s = { .fund_a = 10.0, .freq_hz = 60.0 };
    dsp_janela_t j;
    comeca(&j);
    dsp_saida_t o = roda(&j, &s, 1, 1.0f, 0.0f);
    VERIFICA(!o.valido && o.ia_a == 0.0f);          /* 1 quadro: janela incompleta */
    o = roda(&j, &s, 7, 1.0f, 0.0f);
    VERIFICA(o.valido);                              /* 8 quadros = 80 pontos = 1 ciclo */
    VERIFICA_PERTO(o.ia_a, 10.0f, 0.02f);            /* media de 4 atenua 60 Hz em < 0,01 % */
}

static void remove_offset_da_referencia(void)
{
    /* Referencia em 1.700 mV e o sinal tambem centrado em 1.700 mV: nada de DC */
    sinal_t s = { .fund_a = 5.0, .freq_hz = 60.0 };
    dsp_janela_t j;
    dsp_janela_init(&j);
    dsp_saida_t o = { 0 };
    for (int q = 0; q < 16; q++) {
        sinal_quadro(&s, (long)q * DSP_BRUTAS_QUADRO, g_ia, g_ref, DSP_BRUTAS_QUADRO);
        for (int k = 0; k < DSP_BRUTAS_QUADRO; k++) {
            g_ia[k] += 50.0f;
            g_ref[k] += 50.0f;
        }
        dsp_processa_quadro(&j, g_ia, g_ref, DSP_BRUTAS_QUADRO, 1.0f, 0.0f, &o);
    }
    VERIFICA_PERTO(o.ia_a, 5.0f, 0.01f);
}

/* Ruido so na referencia (como no GPIO 35 em 04/12): nao pode virar corrente */
static void ruido_na_referencia_nao_vira_corrente(void)
{
    sinal_t s = { .fund_a = 0.0, .freq_hz = 60.0 };
    dsp_janela_t j;
    dsp_janela_init(&j);
    dsp_saida_t o = { 0 };
    unsigned semente = 12345u;
    for (int q = 0; q < 400; q++) {
        sinal_quadro(&s, (long)q * DSP_BRUTAS_QUADRO, g_ia, g_ref, DSP_BRUTAS_QUADRO);
        for (int k = 0; k < DSP_BRUTAS_QUADRO; k++) {
            semente = semente * 1103515245u + 12345u;   /* LCG: ruido uniforme de +-45 mV (~26 mV RMS) */
            float u = (float)((semente >> 8) & 0xFFFFu) / 65535.0f;
            g_ref[k] += (u - 0.5f) * 90.0f;
        }
        dsp_processa_quadro(&j, g_ia, g_ref, DSP_BRUTAS_QUADRO, 1.0f, 0.0f, &o);
    }
    /* Subtraindo amostra por amostra seriam ~26/2 mV -> ~0,8 A; com a media, quase zero */
    VERIFICA(o.ia_a < 0.05f);
    VERIFICA_PERTO(j.ref_mv, 1650.0f, 1.0f);

    /* Com corrente de 5 A o resultado continua certo */
    sinal_t s5 = { .fund_a = 5.0, .freq_hz = 60.0 };
    for (int q = 0; q < 16; q++) {
        sinal_quadro(&s5, (long)q * DSP_BRUTAS_QUADRO, g_ia, g_ref, DSP_BRUTAS_QUADRO);
        for (int k = 0; k < DSP_BRUTAS_QUADRO; k++) {
            semente = semente * 1103515245u + 12345u;
            float u = (float)((semente >> 8) & 0xFFFFu) / 65535.0f;
            g_ref[k] += (u - 0.5f) * 90.0f;
        }
        dsp_processa_quadro(&j, g_ia, g_ref, DSP_BRUTAS_QUADRO, 1.0f, 0.0f, &o);
    }
    VERIFICA_PERTO(o.ia_a, 5.0f, 0.02f);
}

static void harmonicas_por_goertzel(void)
{
    /* 10 A de fundamental, 2 A de 3a e 0,5 A de 2a */
    sinal_t s = { .fund_a = 10.0, .freq_hz = 60.0, .harm_a = { 0.5, 2.0, 0.0 } };
    dsp_janela_t j;
    comeca(&j);
    dsp_saida_t o = roda(&j, &s, 13, 1.0f, 0.0f);   /* janela comeca em fase qualquer */
    VERIFICA_PERTO(o.harm_a[0], 10.0f, 0.02f);
    VERIFICA_PERTO(o.harm_a[1], 0.5f, 0.01f);
    VERIFICA_PERTO(o.harm_a[2], 2.0f, 0.01f);
    VERIFICA_PERTO(o.harm_a[3], 0.0f, 0.01f);
    /* RMS total = sqrt(10^2 + 0,5^2 + 2^2) */
    VERIFICA_PERTO(o.ia_a, sqrtf(100.0f + 0.25f + 4.0f), 0.03f);
}

static void dc_nao_vaza_nas_harmonicas(void)
{
    /* 3 A de DC que a referencia nao remove: entra no RMS, nao nos bins k >= 1 */
    sinal_t s = { .fund_a = 10.0, .freq_hz = 60.0, .dc_a = 3.0 };
    dsp_janela_t j;
    comeca(&j);
    dsp_saida_t o = roda(&j, &s, 8, 1.0f, 0.0f);
    VERIFICA_PERTO(o.harm_a[0], 10.0f, 0.02f);
    VERIFICA_PERTO(o.harm_a[1], 0.0f, 0.01f);
    VERIFICA_PERTO(o.ia_a, sqrtf(100.0f + 9.0f), 0.03f);
}

static void calibracao_ganho_e_offset(void)
{
    sinal_t s = { .fund_a = 10.0, .freq_hz = 60.0 };
    dsp_janela_t j;
    comeca(&j);
    dsp_saida_t o = roda(&j, &s, 8, 1.05f, -0.3f);
    VERIFICA_PERTO(o.ia_a, 1.05f * 10.0f - 0.3f, 0.03f);
    VERIFICA_PERTO(o.harm_a[0], 1.05f * 10.0f, 0.03f);   /* ganho sim, offset nao */
}

static void frequencia_fora_de_60_hz(void)
{
    /* 59,5 e 60,5 Hz: a janela deixa de ter um ciclo exato; erro pequeno no RMS */
    const double f[2] = { 59.5, 60.5 };
    for (int i = 0; i < 2; i++) {
        sinal_t s = { .fund_a = 10.0, .freq_hz = f[i] };
        dsp_janela_t j;
        comeca(&j);
        float min = 1e9f;
        float max = 0.0f;
        for (int q = 0; q < 200; q++) {   /* 200 quadros = 0,42 s */
            dsp_saida_t o = roda(&j, &s, 1, 1.0f, 0.0f);
            if (o.valido) {
                min = o.ia_a < min ? o.ia_a : min;
                max = o.ia_a > max ? o.ia_a : max;
            }
        }
        VERIFICA(min > 9.8f && max < 10.2f);   /* ripple < 2 % */
    }
}

static void quadro_invalido_nao_altera_a_janela(void)
{
    dsp_janela_t j;
    dsp_janela_init(&j);
    dsp_saida_t o;
    VERIFICA(!dsp_processa_quadro(&j, g_ia, g_ref, 0, 1.0f, 0.0f, &o));
    VERIFICA(!dsp_processa_quadro(&j, g_ia, g_ref, 38, 1.0f, 0.0f, &o));    /* nao multiplo de 4 */
    VERIFICA(!dsp_processa_quadro(&j, g_ia, g_ref, 4 * (DSP_MAX_PONTOS_QUADRO + 1), 1.0f, 0.0f, &o));
    VERIFICA(!dsp_processa_quadro(&j, NULL, g_ref, 40, 1.0f, 0.0f, &o));
    VERIFICA(j.cheia == 0);
}

int main(void)
{
    RODA(constantes_do_quadro);
    RODA(conversao_mv_para_amperes);
    RODA(decimacao_media_de_4);
    RODA(janela_circular);
    RODA(rms_de_senoide_10_a);
    RODA(remove_offset_da_referencia);
    RODA(ruido_na_referencia_nao_vira_corrente);
    RODA(harmonicas_por_goertzel);
    RODA(dc_nao_vaza_nas_harmonicas);
    RODA(calibracao_ganho_e_offset);
    RODA(frequencia_fora_de_60_hz);
    RODA(quadro_invalido_nao_altera_a_janela);
    return RESULTADO();
}
