idf_component_register(
    SRCS "adc_sensor.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_adc telemetry board_config
)
