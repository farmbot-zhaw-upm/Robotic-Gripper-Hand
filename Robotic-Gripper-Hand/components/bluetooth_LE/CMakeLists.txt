# OJO: la carpeta NO se llama `bt` ni `nimble` para no tapar los componentes oficiales de ESP-IDF
idf_component_register(
    SRCS "nimble_gap.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES bt nvs_flash
)
