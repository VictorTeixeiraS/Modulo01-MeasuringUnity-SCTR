/*
 * estat.h - resumo estatistico de amostras de tempo (minimo, mediana, p99, maximo).
 * C puro (testado em test_host/). Usado pelo teste de eco (F3).
 */
#ifndef ESTAT_H
#define ESTAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    size_t   n;
    uint32_t min;
    uint32_t mediana;
    uint32_t p99;
    uint32_t max;
} estat_resumo_t;

/*
 * Ordena 'v' (in place) e preenche o resumo. Percentis pelo metodo do posto mais
 * proximo: p-esimo percentil = v[ceil(p * n) - 1]; a mediana e o percentil 50.
 * Retorna false se n == 0.
 */
bool estat_resume(uint32_t *v, size_t n, estat_resumo_t *out);

/* Valor do percentil p (0 < p <= 1) de um vetor JA ordenado */
uint32_t estat_percentil(const uint32_t *ordenado, size_t n, double p);

#ifdef __cplusplus
}
#endif

#endif /* ESTAT_H */
