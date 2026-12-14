idf_component_register(
    SRCS "telemetry.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES json_format uart_comunication bluetooth_LE my_mqtt
)
