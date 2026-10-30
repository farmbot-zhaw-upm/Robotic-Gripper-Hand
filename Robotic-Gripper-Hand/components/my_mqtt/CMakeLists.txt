# OJO: la carpeta se llama my_mqtt y NO mqtt para no tapar el componente oficial `mqtt` de ESP-IDF
idf_component_register(
    SRCS "mqtt.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES mqtt json esp_event esp_netif nvs_flash power_mgmt
)
