idf_component_register(
    SRCS "my_ota.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES app_update esp_app_format esp_partition esp_wifi esp_netif
                  mqtt json mbedtls esp_pm my_mqtt
)
