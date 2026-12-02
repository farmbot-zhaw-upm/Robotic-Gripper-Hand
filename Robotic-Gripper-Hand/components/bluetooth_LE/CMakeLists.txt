idf_component_register(
    SRCS "nimble_gap.c" "nimble_gatt.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES driver bt nvs_flash arm
)