idf_component_register(
    SRCS "wifi_manager.c" "wifi_portal.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_wifi esp_event esp_netif nvs_flash esp_http_server
)
