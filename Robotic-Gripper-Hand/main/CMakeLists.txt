idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES board_config wifi_manager power_mgmt adc_sensor
                  local_display servo_pwm my_ota my_mqtt uart_comunication
                  bluetooth_LE
)
