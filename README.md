# Módulo 1a – Merging Unit (MU) com ESP32

Firmware de uma *Merging Unit* didática para subestações de energia, desenvolvida na disciplina de Sistemas em Tempo Real (STR) da Faculdade de Engenharia Elétrica da UFU.

A MU mede a corrente de uma fase com um transformador de corrente (TC), calcula o valor eficaz (RMS) e as harmônicas, detecta variações bruscas (como um curto-circuito) e envia as medidas pela rede Wi-Fi aos outros módulos do sistema, seguindo o **Contrato de Pacotes v1.1**.

## O que a MU faz

- Amostra o sinal do TC a 19.200 Hz e decima para 4.800 Hz (80 pontos por ciclo de 60 Hz).
- Calcula o RMS de um ciclo, atualizado a cada 2,08 ms (quadro de 10 pontos), e as harmônicas de 1ª a 4ª ordem.
- Em regime normal, envia o pacote `99/1` a cada `intervaloEnvioMs` (no máximo 100 ms).
- Ao detectar um degrau de corrente, envia o primeiro `99/2` em até 17 ms e repete a cada 1 ms até o evento terminar ou o Módulo 2 reconhecê-lo.
- Aceita parametrização remota (`100/11`) e reconhecimento de evento (`100/10`) na porta TCP 5100.

## Hardware

| Item | Detalhe |
|---|---|
| Placa | ESP32 DevKit V1 (DOIT), 30 pinos, ESP32-WROOM-32 |
| Sensor | 1 TC SCT-013-000 (100 A : 50 mA), fase A |
| Condicionamento | Burden de 33 Ω sobre referência de 1,65 V; filtro RC de 3,3 kΩ e 100 nF; diodos BAT85 de proteção |
| Rede | Wi-Fi do próprio ESP32 (2,4 GHz), roteador dedicado |
| Alimentação | USB (power bank ou carregador de 5 V) |

| Sinal | GPIO | Uso |
|---|---|---|
| `IA_ADC` | 36 | Corrente da fase A (ADC1 canal 0) |
| `VREF_ADC` | 35 | Leitura da referência de 1,65 V (ADC1 canal 7) |
| `DBG_MEAS` | 26 | Sobe na detecção e desce antes do primeiro `99/2` (medição de latência) |
| `DBG_FRAME` | 27 | Alterna a cada quadro do DMA (medição do período) |

## Comunicação

Quem recebe é servidor; quem envia conecta. A MU é **cliente** dos módulos 2, 3 e 4 e **servidora** na porta 5100. Os pacotes são JSON, um por linha (NDJSON), sobre TCP com `TCP_NODELAY`.

| Conexão | Porta | Pacotes |
|---|---|---|
| MU → Módulo 2 (Proteção) | 5200 | `99/1`, `99/2`, `1/1` |
| MU → Módulo 3 (Supervisório) | 5300 | `99/1`, `99/2`, `1/1`, `100/12` |
| MU → Módulo 4 (Filtros) | 5400 | `99/1`, `99/2`, `1/1` |
| Módulos 2 e 3 → MU | 5100 | `100/10`, `100/11`, `1/1` |

## Estrutura do repositório

```text
mu-firmware/
├── main/               # app_main.c: inicialização e criação das tarefas
├── components/
│   ├── acq/            # ADC contínuo (DMA) e decimação
│   ├── dsp/            # RMS e Goertzel (C puro)
│   ├── detector/       # detector de eventos e máquina de estados (C puro)
│   ├── proto/          # montagem e leitura dos pacotes (C puro)
│   ├── net/            # Wi-Fi, SNTP, clientes TCP, servidor 5100
│   ├── config/         # parâmetros na NVS
│   └── diag/           # GPIOs de medição, watchdog, estatísticas
├── test_host/          # testes dos componentes C puro no computador
├── tools/              # receptores simulados e análise, em Python
└── sdkconfig.defaults
```

## Como compilar e gravar

Requisitos: VS Code com a extensão **ESP-IDF** da Espressif (instala o ESP-IDF e o compilador) e o driver USB da placa (CP2102 ou CH340).

```bash
idf.py set-target esp32
idf.py menuconfig      # "MU Configuration": Wi-Fi e IPs dos receptores
idf.py build
idf.py -p COM3 flash monitor
```

Se a gravação não conectar, segure o botão **BOOT** da placa durante o "Connecting...".

As credenciais do Wi-Fi e os IPs ficam no `sdkconfig` local, que **não vai para o Git**.

### Modos de teste (firmware único)

Um só firmware atende a todos os testes de bancada. O gerador sintético, o degrau periódico e a posição do degrau no quadro são escolhidos **em tempo de execução**, por comandos digitados no `idf.py monitor` (UART0), e ficam na NVS. O receptor lento é só do lado do PC (`tools/receptor_lento.py`). A única variante de compilação que sobrou é o teste de travamento do watchdog (T7, `tools/vazao/teste_watchdog.cfg`); o eco na porta 5900 continua como opção do menu (seção 11 do `CLAUDE.md`).

| Comando | Efeito |
|---|---|
| `ajuda` ou `?` | Lista os comandos |
| `mostra` | Mostra a configuração atual |
| `fonte adc` / `fonte sintetica` | Escolhe a fonte do sinal; **vale depois de `salva` e `reinicia`** |
| `perfil padrao` | 10 A → 34 A (4L) aos 15 s, por 500 ms, a cada 10 s |
| `perfil evento` | 10 A → 34 A aos 5 s, por 2 s, a cada 4 s (metade do tempo em evento; passo 5 da F3) |
| `perfil regime` | 10 A constantes, sem degrau |
| `sint corrente <A>` / `sint final <A>` | Corrente antes e depois do degrau (A RMS, 0 a 100) |
| `sint inicio <ms>` / `sint duracao <ms>` / `sint periodo <ms>` | Instante do primeiro degrau (0 = sem degrau), duração (0 = permanente) e repetição (0 = uma vez) |
| `sint harmonicas <h2> <h3> <h4>` | Harmônicas 2 a 4 em % da fundamental |
| `sint posicao inicio\|meio\|fim` | Amostra 0, 20 ou 39 do quadro de 40 |
| `salva` | Grava na NVS (sobrevive ao reinício e ao watchdog) |
| `reinicia` | Reinicia a placa |
| `adc` | Liga/desliga um resumo do ADC a cada 1 s: mínimo, máximo, média e RMS (AC, em torno da média) em mV do IA (GPIO 36) e do VREF (GPIO 35), e o RMS de IA − VREF (tensão AC no burden). Diagnóstico de bancada: confirma se o sinal chega ao ADC |
| `rede mostra` | Wi-Fi e IPs em uso e os gravados na NVS (a senha nunca aparece) |
| `rede ssid <nome>` / `rede senha <senha>` | Wi-Fi sem recompilar: resto da linha, como digitado (maiúsculas e espaços valem; SSID até 31, senha de 8 a 63 caracteres) |
| `rede ip5200 <ip>` / `rede ip5300 <ip>` / `rede ip5400 <ip>` | IP de cada receptor |
| `rede apaga` | Remove a rede da NVS: volta a valer o `sdkconfig.local` |

Os comandos `rede` são gravados na NVS na hora e **valem depois de `reinicia`**; os valores da NVS têm prioridade sobre o `sdkconfig.local`. Os perfis e os comandos `sint` valem no próximo quadro, sem reiniciar; os tempos do degrau passam a contar a partir da alteração. O padrão de fábrica é `fonte adc`. Exemplo para o passo 5 da F3: `fonte sintetica`, `perfil evento`, `salva`, `reinicia`. Para voltar ao ADC real: `fonte adc`, `salva`, `reinicia`.

## Testes no computador

Os componentes `dsp`, `detector` e `proto` não dependem do ESP-IDF e têm testes próprios:

```bash
cmake -S test_host -B test_host/build
cmake --build test_host/build
ctest --test-dir test_host/build --output-on-failure
```

As ferramentas em Python têm testes próprios (por enquanto, os da MU simulada):

```bash
python -m unittest discover -s tools -p "test_*.py" -v
```

## Ferramentas de bancada

Em `tools/`, executadas no computador conectado ao mesmo roteador:

| Script | Função |
|---|---|
| `receptores_falsos.py` | Simula os módulos 2, 3 e 4 (portas 5200, 5300, 5400) e registra os pacotes |
| `comandos.py` | Envia `100/10` e `100/11` para a porta 5100 da MU |
| `analise.py` | Gera histogramas de intervalo entre pacotes e de latência |
| `sinais.py` | Gera sinais sintéticos para os testes do processamento |
| `bancada_t2.py` | Analisa o teste T2 (curto com gerador de funções): eventos do log serial × pacotes dos receptores, latência e lacunas na 5200 (`docs/bancada_t2.md`) |
| `mu_simulada.py` | Plano B: simula 10 MUs sem a ESP32 e serve de oráculo de teste da F50/F51 do Módulo 2 (seção abaixo e `docs/simulador_f50_f51.md`) |

### Plano B: MU simulada (Módulo 1b)

Se a placa não estiver disponível, `tools/mu_simulada.py` faz o papel da MU para os outros grupos. Ele simula **N MUs** (padrão 10, `--n`), com `idMU` 1..N e `idAtivo` `ALIM-01`..`ALIM-NN`. Cada MU tem o próprio `seq`, os próprios clientes de 5200, 5300 e 5400 (30 conexões), `1/1` a cada 1 s, reconexão a cada 500 ms e estado independente: corrente, modo, cenário e parâmetros. Segue o Contrato v1.1 com a taxa do `99/2` por destino (1 ms na 5200, 10 ms na 5300/5400). Um único servidor na 5100 encaminha `100/10` e `100/11` pelo `idMU`, e o `100/12` sai pela 5300 da MU certa.

Para o Módulo 2, há cenários prontos de F50 e F51 (`f50`, `f51 M`, `f51_abaixo`, `rampa`, `f51_interrompido`, `f51_para_f50`, `simultaneo`). Cada um calcula o tempo de trip esperado pela curva IEC 60255-151 (`--pickup51`, `--pickup50`, `--curva`, `--dial`). O simulador mede quando chega o `100/10` e, no fim, mostra uma tabela de aprovado/reprovado (tolerância de 5 % ou 50 ms) e grava um CSV. Os roteiros em `tools/roteiros/` repetem as sequências de teste.

```bash
python tools/mu_simulada.py --receptores 192.168.0.80                     # 10 MUs, so 99/1
python tools/mu_simulada.py --roteiro tools/roteiros/f50_f51_uma_mu.json --m2 192.168.0.11
python tools/mu_simulada.py --roteiro tools/roteiros/dez_mus.json --m2 192.168.0.11 --m3 192.168.0.12 --m4 192.168.0.13
python tools/mu_simulada.py --tabela --curva IEC_VI --dial 0.2           # t(M) da referencia
```

Com o simulador rodando, comandos no console: `mu 3 f51 2.0`, `simultaneo f50 mus 1-5`, `tabela`, `estado`, `sair`. Padrões de bancada **diferentes da placa**: receptor perdido após 120 s sem linhas (`--perdido-s`; a ESP32 usa 3 s) e degrau da F50 de 1300 A (`--degrau`, que também é a maior corrente de um cenário). Detalhes, formato do roteiro e o que o Módulo 2 precisa fazer: `docs/simulador_f50_f51.md`.

## Andamento

| Fase | Entrega | Situação |
|---|---|---|
| F0 | Ambiente e esqueleto | Concluída |
| F1 | Wi-Fi, SNTP e primeiro cliente TCP | Concluída (testada na placa) |
| F2 | Protocolo completo e máquina de estados (parte de rede) | Concluída (testes 1–8 e 10 na placa; teste 9, queda do roteador, pendente) |
| F3 | Medição da latência do Wi-Fi (eco na porta de teste 5900 e jitter no receptor; ver `docs/medicao_vazao.md`) | Em andamento: ferramentas prontas; medições interrompidas pelo enlace de 2,4 GHz |
| F4 | Processamento, detector e máquina de estados no PC | Concluída no PC (testes em `test_host`); validação na placa pendente |
| F5 | Aquisição real | Parcialmente validada na placa (T0a e cadeia com o gerador); falta a referência de 1,65 V, osciloscópio (T0b, GPIO 26) e TC |
| F6 | Integração com a maleta de relé | — |
| F7 | Robustez, threads e análise de escalonabilidade | Em andamento: watchdog (T7) validado na placa; proteção de memória e T5/T6 testados com enlace ruim; escalonabilidade do Core 1 em `docs/escalonabilidade.md` |
| F8 | Integração com os outros módulos | — |

### Decisões de implementação

As notas da F2 e da F5 foram confirmadas em 29/11/2026 e passaram para o `CLAUDE.md`, seção 12 (E7/E8 → E10, `seq` único, `1/1` dos receptores, `100/10` comandos 1 e 2 reservados, faixas do `100/11`, log das transições, `seq`/`ts` na `net_tx_task`, prazo no `tx_scheduler`, gerador sintético, erro do ADC sem reinício). A taxa do `99/2` por destino é regra do contrato (`docs/taxa_99_2_por_destino.md`).

### Medição de tempo e de CPU (preparação da F7)

- Cada tarefa marca o início (logo depois de acordar) e o fim (antes de voltar a esperar) de cada ciclo com `esp_timer` (`diag_ciclo_inicio/diag_ciclo_fim`). O valor é o **tempo de resposta** do ciclo, incluindo preempções; para o tempo de execução puro (C), comparar com a fração de CPU da tarefa.
- A cada 10 s o supervisor registra, por tarefa: ciclos/s, média, máximo da janela e máximo desde o boot; o uso de CPU de cada núcleo (100 % − fração da tarefa IDLE do núcleo) e a fração das tarefas da aplicação; e a tabela `vTaskGetRunTimeStats` (acumulada desde o boot).
- Contadores atômicos de 32 bits, sem lock: seguros no Core 1.

### Validado na placa (29/11/2026)

| Fase | Teste | Resultado |
|---|---|---|
| F5 | T0a: ADC aceita 38.400 Hz; `SOC_ADC_SAMPLE_FREQ_THRES_LOW` = 20.000 Hz e `SOC_ADC_DIGI_RESULT_BYTES` = 2 no log | ✅ |
| F5 | T0a: taxa de quadros | ✅ 480 quadros/s (contador e linha `tempo acq_task`) |
| F5 | T0a: referência de 1,65 V no GPIO 35 | ⏸️ divisor não montado: VREF fora da faixa em todos os quadros, MU fica em E1 (comportamento correto) |
| F5 | Cadeia com o gerador: máquina de estados | ✅ E5→E7 (5 quadros), E7→E8 (N = 4), ~248 quadros em E8, E8→E6 (M = 8) a cada degrau |
| F5 | Cadeia com o gerador: `99/1` e `99/2` nos receptores | ✅ chegam nas três portas (vazão limitada pelo enlace) |
| F7 | T7: trava da `acq_task` | ✅ supervisor detecta em 1,7 s; watchdog reinicia 4,1 s depois; boot seguinte registra `TASK_WDT (6)` e "tarefa parada: acq_task" |
| F7 | T7: trava da `net_tx_task` | ✅ idem; boot seguinte registra "tarefa parada: net_tx_task"; terceiro boot: "TESTE T7 concluido: 2 trava(s)" |
| F7 | Proteção de memória (5200 normal, 5300/5400 lentas, 2 min) | ✅ heap mínimo 39 KB, nada reiniciou, a 5200 ficou conectada o tempo todo |
| F7 | Proteção de memória (três receptores normais, enlace ruim) | ⚠️ a proteção atuou (5300/5400 suspensas 6 vezes, 5200 uma vez), nada reiniciou e o Wi-Fi não caiu, mas o heap mínimo chegou a **13,2 KB**, 2,8 KB abaixo do limite da 5200: o que já está na lwIP continua consumindo depois da suspensão. **Limites subidos para 40 KB (5300/5400) e 24 KB (5200)**, histerese de 8 KB mantida; reteste pendente |
| F2 | Teste 2 (três receptores) com locks por conexão | ✅ conexões estáveis; 38 `1/1` recebidos por conexão em 38 s |
| F2 | Teste 3 (receptor sem heartbeat) | ✅ derrubado em 3,1 s e reconectado, duas vezes seguidas |
| F2 | Teste 4 (5400 travada) | ✅ 5200 e 5300 conectadas os 40 s inteiros; ⏸️ "sem descartes na 5200/5300" não avaliável: o enlace perde ~70 % dos `99/2` mesmo sem receptor travado |
| F7 | Tempos e CPU do Core 1 | ✅ `acq_task` média 52 µs, máximo 384 µs; `tx_scheduler` média ≤ 5 µs, máximo 554 µs; Core 1 5–8 % |

## Pendente de validação na placa

O desenvolvimento seguiu sem a ESP32 a partir da F4. Cada item abaixo só pode ser confirmado no hardware; o teste e o critério de aceite estão definidos para rodar fase por fase quando a placa voltar.

| Fase | O que validar | Teste | Critério de aceite |
|---|---|---|---|
| F2 | Queda e volta do roteador (teste 9) | `receptores_falsos.py` rodando; desligar o roteador ~10 s | Log mostra `E4 --LINK_CAIU--> E2`, depois `E2 --LINK_OK--> E1 --> E3 --> E4`; as três portas reconectam sozinhas |
| F2 | Receptor travado não atrasa os outros (teste 4): parte de vazão | Receptor travado na 5400 e normais na 5200/5300, **com enlace bom** (condição de entrada) e sem evento | 5200 e 5300 sem nenhum descarte e mediana de dt ≈ `intervaloEnvioMs`; descartes só na 5400 |
| F3 | Vazão com `SND_BUF` 11520 | `mede_vazao.py` (10 ms, 3 receptores, 60 s), 3 rodadas, só com a condição de entrada atendida | `diag: heap minimo` > 20 KB durante o teste; perda menor que a do passo 1b nas mesmas condições de rádio |
| F3 | Eco (RTT) | `tools/eco.py`, com e sem carga | Registrar mínimo, mediana, p99 e máximo; condição de entrada: ping sem carga com mediana < 10 ms |
| F4 | Mesmo RMS e harmônicas com o ADC real | Fonte de corrente conhecida (ou maleta) no TC, comparar `ia` e `harmA` do `99/1` com um alicate amperímetro | Erro de `ia` ≤ 2 % após calibrar `canalA.ganho`/`canalA.offset`; harmônicas coerentes com a fonte |
| F4 | Tempo de detecção real | Degrau da maleta de relé; osciloscópio no GPIO 26 (`DBG_MEAS`) e no sinal do degrau | Degrau ≥ 4L para cima: GPIO 26 sobe em até 6,25 ms + 1 quadro de folga (≤ 8,4 ms) do degrau; **primeiro `99/2` sai em até 10 ms** do degrau |
| F4 | Quadro de 10 pontos | Osciloscópio no GPIO 27 (`DBG_FRAME`) | Meio período de 2,08 ms (± 1 %) |
| F5 | **T0a** – taxa real do ADC e configuração aceita | Monitor serial, placa sem TC, ADC real | Log `adc_continuous aceitou 38400 Hz (19200 Hz por canal)` e os valores de `SOC_ADC_SAMPLE_FREQ_THRES_LOW` / `SOC_ADC_DIGI_RESULT_BYTES`; `E1 --REFERENCIA_OK-->` ~3 s após o boot; linha `tempo acq_task (quadro)` do supervisor com 480 ciclos/s (± 1 %); contador `overflow do pool` zerado em 10 min |
| F5 | **T0b** – período do quadro | Osciloscópio no GPIO 27 (`DBG_FRAME`) | Meio período de 2,08 ms (± 1 %), sem buracos em 60 s, com e sem tráfego de rede |
| F5 | **T0c** – ruído com e sem Wi-Fi | Entrada do TC em curto (sem corrente), ADC real; 60 s com Wi-Fi conectado e 60 s com SSID vazio (sem Wi-Fi) | Registrar `ia` (mínimo, média, máximo) dos `99/1` ou do log nas duas condições; aceitar se `ia` < 0,3 A RMS (5 % de L) nas duas e a diferença Wi-Fi/sem Wi-Fi < 0,1 A |
| F5 | **Cadeia com o gerador sintético** | Firmware único com `fonte sintetica`, `perfil padrao`, `salva`, `reinicia` + `receptores_falsos.py` | `99/1` com `ia` ≈ 10,0 A e `harmA[2]` ≈ 0,5 A; a cada 10 s, `99/2` com `ia` ≈ 34 A e `tsDeteccao`, ~1 ms entre pacotes nas três portas, por ~500 ms; log `E5 --DELTA_ACIMA--> E7`, `E7 --DELTA_CONFIRMADO--> E8`; volta a `99/1` depois de M = 8 quadros |
| F5 | **Degrau → primeiro `99/2` (gerador), nas três posições** | Gerador com o degrau no início, no meio e no fim do quadro (`sint posicao inicio`, `meio` ou `fim` na serial, sem regravar); osciloscópio no GPIO 26 (`DBG_MEAS`) e no GPIO 27 | Medir o atraso degrau → subida do GPIO 26 nas três posições e comparar com a simulação (degrau de 4L para cima: até 3 quadros = 6,25 ms a partir da fronteira do quadro); GPIO 26 desce antes do `send()` do primeiro `99/2`, com largura ≤ 1 ms |
| F5 | Calibração com TC | Fonte de corrente conhecida | `ia` dentro de 2 % depois de ajustar `canalA.ganho` e `canalA.offset` por `100/11` |
| F7 | Tempos de ciclo por tarefa | Monitor serial, 10 min com o gerador sintético (degrau a cada 10 s) e os três receptores; linhas `diag: tempo ...` a cada 10 s | Registrar média e máximo de cada tarefa (insumo da F7). Aceite preliminar: `acq_task (quadro)` máximo < 1,04 ms (50 % do quadro de 2,08 ms); `tx_scheduler` máximo < 0,5 ms (50 % do tick); nenhuma tarefa "sem ciclos na janela" |
| F7 | Uso de CPU por núcleo | Mesmo teste; linhas `diag: CPU nucleo 0/1` e a tabela `vTaskGetRunTimeStats` | Registrar a ocupação dos dois núcleos com e sem evento, **com enlace bom**. Aceite preliminar: núcleo 1 < 60 % e núcleo 0 < 80 % durante o evento (1 ms na 5200, 10 ms na 5300/5400) |
| F7 | Passo 5 da F3: vazão no modo evento (regra de 29/11) | `fonte sintetica` + `perfil evento` (serial) + `mede_vazao.py --sem-ajuste`, com a condição de entrada | Sem perdas na 5200; ~1.000 `99/2`/s na 5200 e ~100/s na 5300/5400 durante os eventos |
| F7 | **Firmware único: comandos da serial** | `idf.py monitor`: `ajuda`, `mostra`, `fonte sintetica`, `salva`, `reinicia`; depois `sint posicao meio`, `perfil regime`, um comando inválido (`sint corrente 200`) | Após `reinicia`, log `MODO DE TESTE: fonte=sintetica ...` e `GERADOR SINTETICO`; `perfil regime` para os eventos sem reiniciar (contador `gerador sintetico reconfigurado` sobe); comando inválido responde com o motivo e `mostra` não muda; `fonte adc` + `salva` + `reinicia` volta ao ADC; tempos da `acq_task` sem mudança em relação aos de 29/11 |
| F7 | **Proteção de memória com os limites novos (40 KB / 24 KB)** | Repetir os dois testes de memória de 29/11 (5300/5400 lentas; três receptores normais com enlace ruim), 2 min cada, em evento (`perfil evento`) | Nada reinicia, o Wi-Fi não cai e `diag: heap minimo` fica **acima de 16 KB** (o excesso de 29/11 foi de 2,8 KB abaixo do limite); a 5200 nunca para antes da 5300/5400 |
| T2 | **Curto-circuito com gerador de funções** (`docs/bancada_t2.md`) | Gerador no J1 por 100 Ω, AM quadrada de 0,5 Hz (~7 A → ~34 A, 4,5 L), 50 repetições; osciloscópio no burden e no GPIO 26; `receptores_falsos.py --log` e log serial; `tools/bancada_t2.py` | Latência total (degrau → subida do GPIO 26 no osciloscópio + detecção → `send()` do log) ≤ 10 ms nas 50 repetições, sem lacunas na 5200 |
| F7 | Escalonabilidade: o que falta medir (`docs/escalonabilidade.md`, seção 6) | ADC real com a referência ligada; rajada de Wi-Fi com enlace bom; `100/11` (gravação na NVS) durante evento; execução de ≥ 1 h | `acq_task` máximo < 1,04 ms e `tx_scheduler` < 0,5 ms em todas as condições |

## Autor

Victor Jose Teixeira da Silva – Engenharia de Computação, UFU. Orientação: Prof. Alan Petrônio Pinheiro.

## Integrantes do grupo

| Integrante | Módulo |
|---|---|
| Victor Jose Teixeira da Silva | Módulo 01 |
| Rafael Silveira | Módulo 02 |
| Bruno Gonçalves | Módulo 03 |
| Jose Lucas Lira | Módulo 04 |
| Guilherme | Módulo 05 |
| Enrique Gil | Módulo 06 |