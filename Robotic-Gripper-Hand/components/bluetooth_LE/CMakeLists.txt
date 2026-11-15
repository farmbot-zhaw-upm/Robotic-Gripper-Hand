idf_component_register(
    SRCS "nimble_gap.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES driver bt nvs_flash
)