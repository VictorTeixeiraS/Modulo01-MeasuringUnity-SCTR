/*
 * console.h - comandos dos modos de teste pela serial (firmware unico).
 */
#ifndef CONSOLE_H
#define CONSOLE_H

#include "esp_err.h"

/* Instala o driver da UART0 para leitura. Erro nao e fatal (sem comandos). */
esp_err_t console_init(void);

/* Tarefa: le linhas da UART0 e repassa a mu_config_teste_comando (Core 0) */
void console_task(void *arg);

#endif /* CONSOLE_H */
