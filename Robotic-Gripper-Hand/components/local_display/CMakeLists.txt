idf_component_register(
    SRCS "seven_seg.c" "oled_view.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES driver board_config ssd1306
)
