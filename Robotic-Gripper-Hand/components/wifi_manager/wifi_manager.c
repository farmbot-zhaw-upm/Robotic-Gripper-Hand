#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "wifi_manager.h"

#define MAXIMUM_RETRY       5
#define WIFI_CONNECTED_BIT  BIT0
#define WIFI_FAIL_BIT       BIT1

static const char *TAG = "wifi_mgr";

static EventGroupHandle_t s_wifi_event_group;
static int s_retry_num = 0;

/* ---------------------------------------------------------------------- */
/* Manejador de eventos (venia en el template)                             */
/* ---------------------------------------------------------------------- */
static void event_handler(void *arg, esp_event_base_t event_base,
                          int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry_num < MAXIMUM_RETRY) {
            esp_wifi_connect();
            s_retry_num++;
            ESP_LOGI(TAG, "Reintentando conectar al AP...");
        } else {
            xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "IP conseguida:" IPSTR, IP2STR(&event->ip_info.ip));
        s_retry_num = 0;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

/* ---------------------------------------------------------------------- */
/* Inicializacion global (antes: inicializar_sistema)                      */
/* ---------------------------------------------------------------------- */
void wifi_manager_init(void)
{
    /* 1. NVS: lo primero de todo */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* 2. Red global. Estas funciones solo se pueden llamar UNA vez (base de la pila TCP/IP),
     *    asi el bucle que prueba varias contrasenas no peta. */
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
}

/* ---------------------------------------------------------------------- */
/* STA (antes: wifi_init_sta)                                              */
/* ---------------------------------------------------------------------- */
bool wifi_manager_connect(const char *ssid, const char *password)
{
    s_wifi_event_group = xEventGroupCreate();
    s_retry_num = 0;

    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        &event_handler, NULL, &instance_any_id));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        &event_handler, NULL, &instance_got_ip));

    wifi_config_t wifi_config = {
        .sta = {
            .threshold.authmode = WIFI_AUTH_OPEN,
        },
    };
    strncpy((char *)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid) - 1);
    strncpy((char *)wifi_config.sta.password, password, sizeof(wifi_config.sta.password) - 1);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Conectando a SSID: %s...", ssid);

    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group,
                                           WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
                                           pdFALSE, pdFALSE, portMAX_DELAY);

    /* Limpieza de eventos e instancias registradas */
    esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, instance_got_ip);
    esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, instance_any_id);
    vEventGroupDelete(s_wifi_event_group);

    if (bits & WIFI_CONNECTED_BIT) {
        return true;
    } else if (bits & WIFI_FAIL_BIT) {
        ESP_LOGI(TAG, "Fallo al conectar a SSID: %s", ssid);
        /* Solo se para la radio. No se hace esp_wifi_deinit(): hay que poder
         * reintentar con otra red o arrancar el modo AP despues. */
        esp_wifi_stop();
    }
    return false;
}

/* ---------------------------------------------------------------------- */
/* Redes guardadas en NVS (antes: conectar_desde_nvs)                      */
/* ---------------------------------------------------------------------- */
bool wifi_manager_connect_saved(void)
{
    nvs_handle_t ficherowifi;
    /* NVS_READONLY: aqui solo leemos */
    esp_err_t err = nvs_open("WIFI", NVS_READONLY, &ficherowifi);

    int32_t num_redes = 0;
    bool conectado = false;

    if (err == ESP_OK) {
        nvs_get_i32(ficherowifi, "num_redes", &num_redes);
        ESP_LOGI(TAG, "Se han encontrado %ld redes guardadas", (long)num_redes);

        for (int i = 0; i < num_redes && !conectado; i++) {
            char key_ssid[20];
            char key_pass[20];
            snprintf(key_ssid, sizeof(key_ssid), "ssid_%d", i);
            snprintf(key_pass, sizeof(key_pass), "pass_%d", i);

            char ssid_leido[32] = "";
            char pass_leida[64] = "";
            size_t tamano_ssid = sizeof(ssid_leido);
            size_t tamano_pass = sizeof(pass_leida);

            esp_err_t err_ssid = nvs_get_str(ficherowifi, key_ssid, ssid_leido, &tamano_ssid);
            esp_err_t err_pass = nvs_get_str(ficherowifi, key_pass, pass_leida, &tamano_pass);

            if (err_ssid == ESP_OK && err_pass == ESP_OK) {
                if (wifi_manager_connect(ssid_leido, pass_leida)) {
                    conectado = true;
                    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
                }
            }
        }

        nvs_close(ficherowifi);
    }

    return conectado;
}

/* ---------------------------------------------------------------------- */
/* AP de configuracion (antes: wifi_init_ap)                               */
/* ---------------------------------------------------------------------- */
void wifi_manager_start_ap(void)
{
    esp_netif_create_default_wifi_ap();

    wifi_config_t wifi_config = {
        .ap = {
            .ssid           = WIFI_AP_SSID,
            .ssid_len       = strlen(WIFI_AP_SSID),
            .channel        = 1,
            .password       = "",
            .max_connection = 4,
            .authmode       = WIFI_AUTH_OPEN   /* red abierta, sin contrasena */
        },
    };

    /* APSTA y no solo AP: el portal necesita escanear redes */
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Modo AP arrancado con exito. Red: %s", wifi_config.ap.ssid);
}
