idf_component_register(
    SRCS "arm.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES servo_pwm board_config freertos telemetry adc_sensor
)
