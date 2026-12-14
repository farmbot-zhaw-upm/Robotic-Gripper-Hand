idf_component_register(
    SRCS "servo_pwm.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES driver adc_sensor
)
