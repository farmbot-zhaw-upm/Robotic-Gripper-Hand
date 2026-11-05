idf_component_register(
    SRCS "uart_driver.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES driver freertos
)