#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "bluetooth_le.h"
#include "nimble_gatt.h"

#define TAG "BLE"
#define ESP32_DEVICE_NAME "ESP32"

static void start_advertising(void);
static void on_sync(void);
static int gap_event_cb(struct ble_gap_event *event, void *arg);

static uint8_t own_addr_type;
static uint16_t g_conn_handle = BLE_HS_CONN_HANDLE_NONE;   // conexión activa (ninguna al inicio)

static void start_advertising(void)
{
    int rc; // variable para almacenar los errores

    // PASO 1: qué contiene el anuncio
    struct ble_hs_adv_fields fields = {0}; // IMPORTANTE inicializar a 0 para evitar basura
    const char *name = ble_svc_gap_device_name();


    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP; // descubrible siempre, sin bluetooth clasico
    fields.name = (uint8_t *)name;
    fields.name_len = strlen(name);
    fields.name_is_complete = 1;

    // configura los campos para el advertising
    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "failed to set advertising data; rc=%d", rc);
        return;
    }

    // PASO 2: cómo se anuncia y empezar
    struct ble_gap_adv_params params = {0}; // IMPORTANTE inicializar a 0 para evitar basura
    params.conn_mode = BLE_GAP_CONN_MODE_UND;   // conectable
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;   // descubrible

    // aqui es donde realmente se activa el advertising, empieza a emitir paquetes de anuncio por radio
    rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER,
                           &params, gap_event_cb, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "failed to start advertising; rc=%d", rc);
    }
}

static void on_sync(void) // NimBLE lo ejecuta cuando host y controlador ya se han sincronizado
{
    int rc;

    rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(TAG, "no valid address; rc=%d", rc);
        return;
    }

    rc = ble_hs_id_infer_auto(0, &own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "failed to infer address type; rc=%d", rc);
        return;
    }

    start_advertising(); 
}

static int gap_event_cb(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {

    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            // Conexión establecida
            g_conn_handle = event->connect.conn_handle;
            ESP_LOGI(TAG, "connected; conn_handle=%d", g_conn_handle);
        } else {
            // El intento de conexión falló: volver a anunciarse
            ESP_LOGW(TAG, "connection failed; status=%d", event->connect.status);
            g_conn_handle = BLE_HS_CONN_HANDLE_NONE;
            start_advertising();
        }
        break;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnected; reason=%d", event->disconnect.reason);
        g_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        gatt_on_disconnect();
        // Aquí pararías el brazo por seguridad, si se pierde la conexión
        start_advertising();                       // volver a ser visible
        break;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        // Solo ocurre si el advertising tenía duración limitada
        ESP_LOGI(TAG, "advertising complete; reason=%d", event->adv_complete.reason);
        start_advertising();
        break;

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "MTU updated; conn_handle=%d mtu=%d",
                 event->mtu.conn_handle, event->mtu.value);
        break;

    case BLE_GAP_EVENT_SUBSCRIBE:
        ESP_LOGI(TAG, "subscribe; attr_handle=%d notify=%d indicate=%d",
                 event->subscribe.attr_handle,
                 event->subscribe.cur_notify,
                 event->subscribe.cur_indicate);
        gatt_on_subscribe(event->subscribe.conn_handle,
                          event->subscribe.attr_handle,
                          event->subscribe.cur_notify != 0);
        break;

    default:
        // Durante el desarrollo: ver qué otros eventos llegan
        ESP_LOGD(TAG, "unhandled event; type=%d", event->type);
        break;
    }

    return 0;
}

static void host_task(void *param)
{
    ESP_LOGI(TAG, "host task started");

    nimble_port_run();                 // bucle que espera eventos del host (como una conexion) y los despacha con 

    nimble_port_freertos_deinit();     // solo se llega aquí si se detiene el stack
}

/* ---------------------------------------------------------------------- */
/* API pública (bluetooth_le.h)                                            */
/* ---------------------------------------------------------------------- */
esp_err_t ble_init(void)
{
    // NimBLE guarda datos en NVS; si ya lo inicializó wifi_manager no pasa nada
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "failed to init NVS; err=%s", esp_err_to_name(ret));
        return ret;
    }

    ret = nimble_port_init(); // controlador + host NimBLE
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "failed to init NimBLE; err=%s", esp_err_to_name(ret));
        return ret;
    }

    ble_hs_cfg.sync_cb = on_sync; // se llama cuando el stack está listo para anunciar

    ble_svc_gap_init();                // servicios GAP y GATT obligatorios
    ble_svc_gatt_init();

    int rc = gatt_svc_init();           // servicio propio del brazo (nimble_gatt.c)
    if (rc != 0) {
        ESP_LOGE(TAG, "failed to register GATT service; rc=%d", rc);
        return ESP_FAIL;
    }

    rc = ble_svc_gap_device_name_set(ESP32_DEVICE_NAME);
    if (rc != 0) {
        ESP_LOGE(TAG, "failed to set device name; rc=%d", rc);
        return ESP_FAIL;
    }

    nimble_port_freertos_init(host_task);  // crea la tarea que ejecuta nimble_port_run()
    return ESP_OK;
}

bool ble_is_connected(void)
{
    return g_conn_handle != BLE_HS_CONN_HANDLE_NONE;
}
