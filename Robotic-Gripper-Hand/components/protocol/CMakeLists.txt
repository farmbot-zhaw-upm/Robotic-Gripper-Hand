idf_component_register(
    SRCS "protocol.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES arm uart_comunication json_format telemetry bluetooth_LE
)
