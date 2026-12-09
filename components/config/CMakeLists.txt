# config: parametros na NVS (mu_config) e validacao em C puro (mu_param, testado em test_host/)
idf_component_register(
    SRCS "mu_rede.c" "mu_config.c" "mu_param.c" "mu_teste.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES nvs_flash log
)
