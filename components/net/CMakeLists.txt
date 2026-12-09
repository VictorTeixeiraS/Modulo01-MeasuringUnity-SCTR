# net: Wi-Fi, SNTP, clientes TCP, servidor 5100, filas de envio e tx_scheduler
# fila_envio.c, estat.c e politica_envio.c sao C puro (testados em test_host/)
idf_component_register(
    SRCS "wifi.c" "net_tx.c" "fila_envio.c" "conn_manager.c" "cmd_server.c"
         "tx_scheduler.c" "eco.c" "estat.c" "politica_envio.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common proto
    PRIV_REQUIRES esp_wifi esp_netif esp_event esp_timer lwip freertos log acq config diag
)
