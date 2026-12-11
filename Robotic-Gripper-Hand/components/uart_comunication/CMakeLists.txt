idf_component_register(
    SRCS "uart.c" 
    INCLUDE_DIRS "include"
    PRIV_REQUIRES driver freertos board_config 
)