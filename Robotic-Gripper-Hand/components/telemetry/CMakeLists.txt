idf_component_register(
    SRCS "telemetry.c"
    INCLUDE_DIRS "include"
    REQUIRES json_format
    PRIV_REQUIRES uart_comunication json 
)
