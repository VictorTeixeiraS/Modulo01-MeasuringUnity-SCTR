# detector: detector de eventos e maquina de estados, C puro (testado em test_host/)
idf_component_register(
    SRCS "detector.c" "fsm.c" "ciclo.c"
    INCLUDE_DIRS "include"
)
