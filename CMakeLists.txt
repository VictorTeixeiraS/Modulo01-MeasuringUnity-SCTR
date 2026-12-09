# Projeto ESP-IDF da Merging Unit (Modulo 1a)
cmake_minimum_required(VERSION 3.22)

# sdkconfig.local (fora do Git): credenciais do Wi-Fi e IPs da bancada.
# Lido depois do sdkconfig.defaults, entao sobrevive a qualquer regeneracao do sdkconfig.
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.local")
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.local")
endif()
# Variantes de medicao (F3): MU_SDKCONFIG_EXTRA aponta um arquivo lido por ultimo.
# Usar sempre com um diretorio de build proprio (ver docs/medicao_vazao.md).
if(DEFINED ENV{MU_SDKCONFIG_EXTRA})
    list(APPEND SDKCONFIG_DEFAULTS "$ENV{MU_SDKCONFIG_EXTRA}")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# test_host e compilado a parte (cmake -S test_host), nao faz parte do firmware
project(mu_firmware)
