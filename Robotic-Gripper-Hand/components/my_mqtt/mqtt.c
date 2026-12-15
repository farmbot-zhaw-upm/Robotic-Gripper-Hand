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

static bool setPowerSave(const char *payload, bool *state);
static bool extract_rpc_id(const char *topic, int topic_len, char *id, size_t id_size);

// Lo escribe el handler de eventos (tarea de MQTT) y lo lee quien publica.
static volatile bool s_mqtt_connected = false;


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
        s_mqtt_connected = true;
        msg_id = esp_mqtt_client_subscribe(client, THINGSBOARD_RPC_TOPIC, 1);
        ESP_LOGI(TAG, "sent subscribe successful, msg_id=%d", msg_id);

        break;
    case MQTT_EVENT_DISCONNECTED:
        s_mqtt_connected = false;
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
            ESP_LOGW(TAG, "Fragmented or too long RPC");
            break;
        }

        memcpy(payload, event->data, event->data_len);
        payload[event->data_len] = '\0';

        if (!extract_rpc_id(event->topic, event->topic_len,
                            request_id, sizeof(request_id))) {
            ESP_LOGW(TAG, "Could not extract the RPC request ID");
            break;
        }

        bool state = false;
        bool valid = setPowerSave(payload, &state);

        if (valid) {
            snprintf(response, sizeof(response),
                    "{\"success\":true,\"powerSave\":%s}",
                    state ? "true" : "false");
        } else {
            snprintf(response, sizeof(response),
                    "{\"success\":false,\"error\":\"invalid_rpc\"}");
        }

        snprintf(response_topic, sizeof(response_topic),RPC_RESPONSE_TOPIC "%s", request_id);

        msg_id = esp_mqtt_client_publish(
            client,
            response_topic,
            response,
            0,
            1,
            0
        );

        ESP_LOGI(TAG, "RPC response published on %s, msg_id=%d",response_topic, msg_id);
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


// Crea el cliente y registra su handler, pero NO conecta todavía:
// así otros módulos (OTA) pueden registrar el suyo antes del MQTT_EVENT_CONNECTED
void mqtt_app_init(void)
{
    if (client != NULL) {
        return;     // ya creado
    }

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = THINGSBOARD_URI,
        .broker.address.port = 1883,
        .credentials.username = THINGSBOARD_TOKEN ///TOKEN
    };

    client = esp_mqtt_client_init(&mqtt_cfg);
    if (client == NULL) {
        ESP_LOGE(TAG, "Could not create the MQTT client");
        return;
    }
    /* The last argument may be used to pass data to the event handler, in this example mqtt_event_handler */
    esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_event_handler, client);
}

void mqtt_app_start(void)
{
    mqtt_app_init();    // no hace nada si ya se llamó antes
    if (client != NULL) {
        esp_mqtt_client_start(client);
    }
}

void mqtt_publish_json (const char *key, int value){
    if(client != NULL){
        cJSON *root = cJSON_CreateObject();
        cJSON_AddNumberToObject(root, key , value); 
        char *post_data = cJSON_PrintUnformatted(root);
        // lo tengo que enviar en mqtt
        esp_mqtt_client_publish(client, THINGSBOARD_TOPIC, post_data, 0, 1, 0); 

        cJSON_Delete(root);
        // Free is intentional, it's client responsibility to free the result of cJSON_Print
        free(post_data);
    }
    

}

esp_err_t mqtt_publish_app_info(const mqtt_app_info_t *info)
{
    if (info == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (client == NULL || !s_mqtt_connected) {
        return ESP_ERR_INVALID_STATE;
    }

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    // Claves planas: una serie temporal por campo en ThingsBoard.
    bool ok =
        cJSON_AddNumberToObject(root, "gripper",  info->arm.gripper)  != NULL &&
        cJSON_AddNumberToObject(root, "rotation", info->arm.rotation) != NULL &&
        cJSON_AddNumberToObject(root, "wrist",    info->arm.wrist)    != NULL &&
        cJSON_AddNumberToObject(root, "elbow",    info->arm.elbow)    != NULL &&
        cJSON_AddNumberToObject(root, "shoulder", info->arm.shoulder) != NULL &&
        cJSON_AddNumberToObject(root, "base",     info->arm.base)     != NULL &&
        cJSON_AddBoolToObject  (root, "picked",   info->picked)       != NULL &&
        cJSON_AddNumberToObject(root, "battery",  info->battery)      != NULL;

    char *post_data = ok ? cJSON_PrintUnformatted(root) : NULL;
    cJSON_Delete(root);
    if (post_data == NULL) {
        return ESP_ERR_NO_MEM;
    }

    // QoS 0: es estado periódico. Con QoS 1 y el broker caído, el outbox
    // acumularía mensajes viejos hasta quedarse sin memoria.
    int msg_id = esp_mqtt_client_publish(client, THINGSBOARD_TOPIC, post_data, 0, 0, 0);
    ESP_LOGD(TAG, "Telemetry %s -> msg_id=%d", post_data, msg_id);
    free(post_data);

    return (msg_id < 0) ? ESP_FAIL : ESP_OK;
}


static bool setPowerSave(const char *payload, bool *state)
{
    static bool current_power_save = true;   // lock sin coger = ahorro activado

    cJSON *root = cJSON_Parse(payload);
    if (root == NULL) {
        return false;
    }

    cJSON *method = cJSON_GetObjectItemCaseSensitive(root, "method");
    cJSON *params = cJSON_GetObjectItemCaseSensitive(root, "params");

    bool valid = false;

    if (cJSON_IsString(method) &&
        strcmp(method->valuestring, "setPowerSave") == 0 &&
        cJSON_IsBool(params)) {

        *state = cJSON_IsTrue(params);

        if (*state != current_power_save) {
            if (*state) {
                power_mgmt_allow_light_sleep();   // ahorro ON: se permite light sleep
            } else {
                power_mgmt_block_light_sleep();   // ahorro OFF: se prohíbe light sleep
            }
            current_power_save = *state;
        }

        ESP_LOGI(TAG, "Power saving: %s", *state ? "enable" : "disable");
        valid = true;
    }

    cJSON_Delete(root);
    return valid;
}

static bool extract_rpc_id(const char *topic, int topic_len, char *id, size_t id_size)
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

esp_mqtt_client_handle_t mqtt_get_client(void)
{
    return client;
}

/*
void app_main(void)
{
    mqtt_app_start();
       
}

*/
