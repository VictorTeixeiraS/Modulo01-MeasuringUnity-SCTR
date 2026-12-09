# Testes no computador do codigo C puro (dsp, detector, proto, config/mu_param, net/fila_envio, net/estat, net/politica_envio)
#   cmake -S test_host -B test_host/build
#   cmake --build test_host/build
#   ctest --test-dir test_host/build --output-on-failure
cmake_minimum_required(VERSION 3.16)
project(mu_test_host C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(COMP_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../components)

# cJSON: usa a copia baixada pelo IDF Component Manager (managed_components) se existir;
# senao baixa a mesma versao do GitHub.
set(CJSON_LOCAL ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/espressif__cjson/cJSON)
if(EXISTS ${CJSON_LOCAL}/cJSON.c)
    set(CJSON_DIR ${CJSON_LOCAL})
else()
    include(FetchContent)
    FetchContent_Declare(cjson_src
        URL https://github.com/DaveGamble/cJSON/archive/refs/tags/v1.7.19.tar.gz)
    FetchContent_Populate(cjson_src)
    set(CJSON_DIR ${cjson_src_SOURCE_DIR})
endif()
add_library(cjson STATIC ${CJSON_DIR}/cJSON.c)
target_include_directories(cjson SYSTEM PUBLIC ${CJSON_DIR})

if(MSVC)
    set(AVISOS /W4)
else()
    set(AVISOS -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wdouble-promotion)
endif()

add_library(mu_dsp STATIC ${COMP_DIR}/dsp/dsp.c)
target_include_directories(mu_dsp PUBLIC ${COMP_DIR}/dsp/include)

add_library(mu_fsm STATIC ${COMP_DIR}/detector/detector.c ${COMP_DIR}/detector/fsm.c ${COMP_DIR}/detector/ciclo.c)
target_include_directories(mu_fsm PUBLIC ${COMP_DIR}/detector/include)

add_library(mu_proto STATIC ${COMP_DIR}/proto/proto.c)
target_include_directories(mu_proto PUBLIC ${COMP_DIR}/proto/include)
target_link_libraries(mu_proto PUBLIC cjson)

add_library(mu_param STATIC ${COMP_DIR}/config/mu_param.c ${COMP_DIR}/config/mu_teste.c ${COMP_DIR}/config/mu_rede.c)
target_include_directories(mu_param PUBLIC ${COMP_DIR}/config/include)

add_library(mu_fila STATIC ${COMP_DIR}/net/fila_envio.c)
target_include_directories(mu_fila PUBLIC ${COMP_DIR}/net/include)
target_link_libraries(mu_fila PUBLIC mu_proto)

add_library(mu_estat STATIC ${COMP_DIR}/net/estat.c)
target_include_directories(mu_estat PUBLIC ${COMP_DIR}/net/include)

add_library(mu_politica STATIC ${COMP_DIR}/net/politica_envio.c)
target_include_directories(mu_politica PUBLIC ${COMP_DIR}/net/include)

foreach(lib mu_dsp mu_fsm mu_proto mu_param mu_fila mu_estat mu_politica)
    target_compile_options(${lib} PRIVATE ${AVISOS})
    if(NOT MSVC)
        target_link_libraries(${lib} PUBLIC m)
    endif()
endforeach()

enable_testing()

# nome do teste -> bibliotecas testadas (varias separadas por '+')
set(TESTES "dsp:mu_dsp" "fsm:mu_fsm" "detector:mu_fsm" "ciclo:mu_fsm+mu_dsp" "proto:mu_proto" "param:mu_param" "fila:mu_fila" "estat:mu_estat" "politica:mu_politica" "teste:mu_param" "rede:mu_param")
foreach(par ${TESTES})
    string(REPLACE ":" ";" par ${par})
    list(GET par 0 t)
    list(GET par 1 lib)
    string(REPLACE "+" ";" lib "${lib}")
    add_executable(test_${t} test_${t}.c)
    target_include_directories(test_${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(test_${t} PRIVATE ${AVISOS})
    target_link_libraries(test_${t} PRIVATE ${lib})
    add_test(NAME ${t} COMMAND test_${t})
endforeach()

# Simulador para os graficos do relatorio (tools/graficos_detector.py); nao e teste
add_executable(simula_degrau simula_degrau.c)
target_include_directories(simula_degrau PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(simula_degrau PRIVATE ${AVISOS})
target_link_libraries(simula_degrau PRIVATE mu_fsm mu_dsp)
