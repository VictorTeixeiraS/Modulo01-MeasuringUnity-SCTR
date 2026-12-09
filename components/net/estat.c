/*
 * estat.c - resumo estatistico (C puro).
 */
#include "estat.h"

#include <math.h>
#include <stdlib.h>

static int compara(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a;
    uint32_t y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

uint32_t estat_percentil(const uint32_t *ordenado, size_t n, double p)
{
    if (n == 0) {
        return 0;
    }
    double posto = ceil(p * (double)n);
    size_t i = (posto < 1.0) ? 0 : (size_t)posto - 1;
    if (i >= n) {
        i = n - 1;
    }
    return ordenado[i];
}

bool estat_resume(uint32_t *v, size_t n, estat_resumo_t *out)
{
    if (v == NULL || out == NULL || n == 0) {
        return false;
    }
    qsort(v, n, sizeof(v[0]), compara);
    out->n = n;
    out->min = v[0];
    out->mediana = estat_percentil(v, n, 0.50);
    out->p99 = estat_percentil(v, n, 0.99);
    out->max = v[n - 1];
    return true;
}
