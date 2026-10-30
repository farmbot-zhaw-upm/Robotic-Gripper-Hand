#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <inttypes.h>
#include "esp_system.h"
#include "nvs_flash.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "mqtt_client.h"
#include "cJSON.h"
#include <stdbool.h>
#include "power_mgmt.h"
#include "mqtt.h"


static const char *TAG = "mqtt_example";

#define THINGSBOARD_TOPIC "v1/devices/me/telemetry"
#define THINGSBOARD_URI "mqtt://eu.thingsboard.cloud"
#define THINGSBOARD_TOKEN "yEqC2S6ZVJiXmcELKRTy"

#define THINGSBOARD_RPC_REQUEST_PREFIX "v1/devices/me/rpc/request/"
#define THINGSBOARD_RPC_TOPIC "v1/devices/me/rpc/request/+"
#define RPC_RESPONSE_TOPIC "v1/devices/me/rpc/response/"

//////////////////////////////////////////////////////////////////////////////////////////
// Declaracion de funciones
//////////////////////////////////////////////////////////////////////////////////////////

static bool setPowerSave(const char *payload, bool *estado);
static bool extraer_rpc_id(const char *topic, int topic_len, char *id, size_t id_size);


//////////////////////////////////////////////////////////////////////////////////////////
// RETO_4
//////////////////////////////////////////////////////////////////////////////////////////
static void log_error_if_nonzero(const char *message, int error_code)
{
    if (error_code != 0) {
        ESP_LOGE(TAG, "Last error %s: 0x%x", message, error_code);
    }
}


static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    ESP_LOGD(TAG, "Event dispatched from event loop base=%s, event_id=%" PRIi32 "", base, event_id);
    esp_mqtt_event_handle_t event = event_data;
    esp_mqtt_client_handle_t client = event->client;
    int msg_id;
    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
        msg_id = esp_mqtt_client_subscribe(client, THINGSBOARD_RPC_TOPIC, 1);
        ESP_LOGI(TAG, "sent subscribe successful, msg_id=%d", msg_id);

        break;
    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGI(TAG, "MQTT_EVENT_DISCONNECTED");
        break;

    case MQTT_EVENT_SUBSCRIBED:
        ESP_LOGI(TAG, "MQTT_EVENT_SUBSCRIBED, msg_id=%d", event->msg_id);
        
        break;
    case MQTT_EVENT_UNSUBSCRIBED:
        ESP_LOGI(TAG, "MQTT_EVENT_UNSUBSCRIBED, msg_id=%d", event->msg_id);
        break;
    case MQTT_EVENT_PUBLISHED:
        ESP_LOGI(TAG, "MQTT_EVENT_PUBLISHED, msg_id=%d", event->msg_id);
        break;
    case MQTT_EVENT_DATA:
    {
        char payload[256];
        char request_id[32];
        char response_topic[96];
        char response[96];

        // Esta prueba solo acepta mensajes recibidos en un fragmento.
        if (event->current_data_offset != 0 ||
            event->data_len != event->total_data_len ||
            event->data_len >= sizeof(payload)) {
            ESP_LOGW(TAG, "RPC fragmentado o demasiado largo");
            break;
        }

        memcpy(payload, event->data, event->data_len);
        payload[event->data_len] = '\0';

        if (!extraer_rpc_id(event->topic, event->topic_len,
                            request_id, sizeof(request_id))) {
            ESP_LOGW(TAG, "No se pudo extraer el ID de la solicitud RPC");
            break;
        }

        bool estado = false;
        bool valido = setPowerSave(payload, &estado);

        if (valido) {
            snprintf(response, sizeof(response),
                    "{\"success\":true,\"powerSave\":%s}",
                    estado ? "true" : "false");
        } else {
            snprintf(response, sizeof(response),
                    "{\"success\":false,\"error\":\"invalid_rpc\"}");
        }

        snprintf(response_topic, sizeof(response_topic),RPC_RESPONSE_TOPIC "%s", request_id);

        int msg_id = esp_mqtt_client_publish(
            client,
            response_topic,
            response,
            0,
            1,
            0
        );

        ESP_LOGI(TAG, "Respuesta RPC publicada en %s, msg_id=%d",response_topic, msg_id);
        break;

    }
        
    case MQTT_EVENT_ERROR:
        ESP_LOGI(TAG, "MQTT_EVENT_ERROR");
        if (event->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
            log_error_if_nonzero("reported from esp-tls", event->error_handle->esp_tls_last_esp_err);
            log_error_if_nonzero("reported from tls stack", event->error_handle->esp_tls_stack_err);
            log_error_if_nonzero("captured as transport's socket errno",  event->error_handle->esp_transport_sock_errno);
            ESP_LOGI(TAG, "Last errno string (%s)", strerror(event->error_handle->esp_transport_sock_errno));
        }
        break;
    default:
        ESP_LOGI(TAG, "Other event id:%d", event->event_id);
        break;
    }
}


static esp_mqtt_client_handle_t client = NULL;


void mqtt_app_start(void)
{
    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = THINGSBOARD_URI,
        .broker.address.port = 1883,
        .credentials.username = THINGSBOARD_TOKEN ///TOKEN
    };

    client = esp_mqtt_client_init(&mqtt_cfg);
    /* The last argument may be used to pass data to the event handler, in this example mqtt_event_handler */
    esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_event_handler, client);
    esp_mqtt_client_start(client);
}

void publicar_datos_JSON (const char *clave, int valor){
    if(client != NULL){
        cJSON *root = cJSON_CreateObject();
        cJSON_AddNumberToObject(root, clave , valor); 
        char *post_data = cJSON_PrintUnformatted(root);
        // lo tengo que enviar en mqtt
        esp_mqtt_client_publish(client, THINGSBOARD_TOPIC, post_data, 0, 1, 0); 

        cJSON_Delete(root);
        // Free is intentional, it's client responsibility to free the result of cJSON_Print
        free(post_data);
    }
    

}


static bool setPowerSave(const char *payload, bool *estado)
{
    static bool ahorro_actual = true;   // lock sin coger = ahorro activado

    cJSON *root = cJSON_Parse(payload);
    if (root == NULL) {
        return false;
    }

    cJSON *method = cJSON_GetObjectItemCaseSensitive(root, "method");
    cJSON *params = cJSON_GetObjectItemCaseSensitive(root, "params");

    bool valido = false;

    if (cJSON_IsString(method) &&
        strcmp(method->valuestring, "setPowerSave") == 0 &&
        cJSON_IsBool(params)) {

        *estado = cJSON_IsTrue(params);

        if (*estado != ahorro_actual) {
            if (*estado) {
                power_mgmt_allow_light_sleep();   // ahorro ON: se permite light sleep
            } else {
                power_mgmt_block_light_sleep();   // ahorro OFF: se prohíbe light sleep
            }
            ahorro_actual = *estado;
        }

        ESP_LOGI(TAG, "Ahorro de energía: %s", *estado ? "activar" : "desactivar");
        valido = true;
    }

    cJSON_Delete(root);
    return valido;
}

static bool extraer_rpc_id(const char *topic, int topic_len, char *id, size_t id_size)
{
    const size_t prefix_len = strlen(THINGSBOARD_RPC_REQUEST_PREFIX);

    if (topic_len <= prefix_len ||
        memcmp(topic, THINGSBOARD_RPC_REQUEST_PREFIX, prefix_len) != 0) {
        return false;
    }

    size_t id_len = (size_t)topic_len - prefix_len;
    if (id_len == 0 || id_len >= id_size) {
        return false;
    }

    memcpy(id, topic + prefix_len, id_len);
    id[id_len] = '\0';

    return strchr(id, '/') == NULL;
}

esp_mqtt_client_handle_t mqtt_obtener_cliente(void)
{
    return client;
}

/*
void app_main(void)
{
    mqtt_app_start();
       
}

*/
