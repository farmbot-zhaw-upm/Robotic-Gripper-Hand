#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdbool.h>
#include <inttypes.h>
#include <time.h>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_pm.h"
#include "esp_wifi.h"
#include "esp_netif_sntp.h"
#include "mqtt_client.h"
#include "cJSON.h"
#include "psa/crypto.h"
#include "my_ota.h"

static const char *TAG = "OTA";

#define TOPIC_TELEMETRY        "v2/t"            // = v1/devices/me/telemetry
#define TOPIC_ATTR_PUSH         "v2/a"            // = v1/devices/me/attributes (avisos de cambio)
#define TOPIC_ATTR_REQUEST      "v2/a/req/"       // + id   = v1/devices/me/attributes/request/
#define TOPIC_ATTR_RESPONSE     "v2/a/res/"       // + id   = v1/devices/me/attributes/response/
#define TOPIC_ATTR_RESPONSE_SUB "v2/a/res/+"
#define TOPIC_RPC_REQUEST       "v1/devices/me/rpc/request/"          // + id
#define RPC_METHOD_OTA          "checkFirmware"
#define TOPIC_FW_REQUEST        "v2/fw/request/"                      // + id + /chunk/ + n
#define TOPIC_FW_RESPONSE       "v2/fw/response/"                     // + id + /chunk/ + n
#define TOPIC_FW_RESPONSE_SUB   "v2/fw/response/+/chunk/+"

// Atributos compartidos que crea ThingsBoard al asignar un paquete
#define FW_KEYS "fw_title,fw_version,fw_size,fw_checksum,fw_checksum_algorithm"

// ---------------- Parámetros de la descarga ----------------
#define OTA_CHUNK_SIZE        4096    // bytes por trozo (tamaño de un sector de flash)
#define OTA_TIMEOUT_CHUNK_MS  10000   // espera máxima por cada trozo
#define OTA_RETRIES        3       // veces que se pide un trozo antes de rendirse

#define OTA_SCHEDULED_HOUR   12     // todos los días a las 03:00 (hora de Madrid)
#define OTA_SCHEDULED_MINUTE 10
// Madrid: CET UTC+1 en invierno y CEST UTC+2 en verano,
// del último domingo de marzo al último domingo de octubre a las 03:00
#define OTA_TIMEZONE      "CET-1CEST,M3.5.0,M10.5.0/3"
#define OTA_NTP_SERVER      "pool.ntp.org"
#define OTA_TIME_CHECK_MS  20000   // cada cuánto mira la tarea qué hora es
#define OTA_MIN_VALID_YEAR 2025   // antes de sincronizar, el reloj marca 1970

esp_mqtt_client_handle_t mqtt_get_client(void);

typedef struct {
    char title[32];
    char version[32];
    int  size;            // bytes
    char checksum[65];      // SHA-256 = 64 caracteres hex + '\0'
    char algorithm[16];
} fw_info_t;

static fw_info_t fw_assigned;
static fw_info_t fw_download;
static esp_mqtt_client_handle_t ota_mqtt_client = NULL;
static bool pending_verify = false;
static char rejected_version[32] = "";
static int  request_id = 0;
static int  fw_request_id = 0;
static int  subscription_msg_id = -1;

// Comunicación entre el manejador MQTT (recibe) y la tarea OTA (escribe en flash)
static volatile bool ota_in_progress = false;
static volatile int  expected_chunk = -1;      
static volatile int  received_chunk_len = 0;
static bool          receiving_chunk = false; 
static uint8_t       chunk_buf[OTA_CHUNK_SIZE];
static SemaphoreHandle_t sem_chunk = NULL;
static esp_pm_lock_handle_t lock_ota = NULL;

// ---------------- Utilidades ----------------
static void publish_telemetry(const char *json)
{
    esp_mqtt_client_publish(ota_mqtt_client, TOPIC_TELEMETRY, json, 0, 1, 0);
}

static void publish_version(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    char json[128];
    snprintf(json, sizeof(json),
             "{\"current_fw_title\":\"%s\",\"current_fw_version\":\"%s\"}",
             app->project_name, app->version);
    publish_telemetry(json);
    ESP_LOGI(TAG, "Version sent to ThingsBoard: %s", json);
}

// Informa del estado de la OTA. error puede ser NULL.
static void publish_state(const char *state, const char *error)
{
    char json[160];
    if (error != NULL) {
        snprintf(json, sizeof(json), "{\"fw_state\":\"%s\",\"fw_error\":\"%s\"}", state, error);
    } else {
        snprintf(json, sizeof(json), "{\"fw_state\":\"%s\"}", state);
    }
    publish_telemetry(json);
    ESP_LOGI(TAG, "State sent: %s", json);
}

// ¿El topic recibido es exactamente 't'?  (event->topic NO acaba en '\0')
static bool topic_is(esp_mqtt_event_handle_t ev, const char *t)
{
    size_t n = strlen(t);
    return ev->topic_len == (int)n && strncmp(ev->topic, t, n) == 0;
}

// ¿El topic recibido empieza por 'prefijo'?
static bool topic_starts_with(esp_mqtt_event_handle_t ev, const char *prefix)
{
    size_t n = strlen(prefix);
    return ev->topic_len >= (int)n && strncmp(ev->topic, prefix, n) == 0;
}

static void copy_text(char *target, size_t size, const cJSON *item)
{
    if (cJSON_IsString(item) && item->valuestring != NULL) {
        snprintf(target, size, "%s", item->valuestring);
    }
}

// Pide el trozo 'indice' y espera a que el manejador MQTT avise de que ha llegado.
static bool request_and_wait_chunk(int chunk_index, int expected_size)
{
    char topic[64];
    char payload[12];
    snprintf(topic, sizeof(topic), TOPIC_FW_REQUEST "%d/chunk/%d", fw_request_id, chunk_index);
    snprintf(payload, sizeof(payload), "%d", OTA_CHUNK_SIZE);   // TB: el payload es el tamaño del trozo

    for (int attempt = 1; attempt <= OTA_RETRIES; attempt++) {
        xSemaphoreTake(sem_chunk, 0);          // descartar avisos antiguos
        expected_chunk = chunk_index;               // a partir de aquí el manejador acepta este trozo
        esp_mqtt_client_publish(ota_mqtt_client, topic, payload, 0, 0, 0);

        if (xSemaphoreTake(sem_chunk, pdMS_TO_TICKS(OTA_TIMEOUT_CHUNK_MS)) == pdTRUE) {
            if (received_chunk_len == expected_size) {
                return true;
            }
            ESP_LOGW(TAG, "Chunk %d: received %d bytes, expected %d (attempt %d/%d)",
                     chunk_index, received_chunk_len, expected_size, attempt, OTA_RETRIES);
        } else {
            ESP_LOGW(TAG, "Chunk %d: no response (attempt %d/%d)",
                     chunk_index, attempt, OTA_RETRIES);
        }
    }
    expected_chunk = -1;
    return false;
}

static void ota_task(void *arg)
{
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *target = NULL;
    esp_ota_handle_t ota = 0;
    bool ota_open = false;
    psa_hash_operation_t sha = PSA_HASH_OPERATION_INIT;
    uint8_t hash[32];
    size_t hash_len = 0;
    char hash_hex[65];
    const char *error = NULL;
    wifi_ps_type_t prev_ps = WIFI_PS_NONE;
    int total_chunks = 0;
    int last_pct = 0;

    ESP_LOGW(TAG, "===== OTA START: %s -> %s (%d bytes) =====",
             app->version, fw_download.version, fw_download.size);

    // Rendimiento: sin light sleep y sin ahorro de energía del WiFi mientras dure la descarga
    if (lock_ota != NULL) {
        esp_pm_lock_acquire(lock_ota);
    }
    esp_wifi_get_ps(&prev_ps);
    esp_wifi_set_ps(WIFI_PS_NONE);

    publish_state("DOWNLOADING", NULL);

    // --- Comprobaciones previas ---
    if (strcasecmp(fw_download.algorithm, "SHA256") != 0) {
        error = "unsupported checksum algorithm";
        goto fail;
    }
    target = esp_ota_get_next_update_partition(NULL);   // la ranura que NO se está ejecutando
    if (target == NULL) {
        error = "no free OTA partition";
        goto fail;
    }
    if (fw_download.size <= 0 || (uint32_t)fw_download.size > target->size) {
        error = "invalid firmware size";
        goto fail;
    }

    // --- Preparar la escritura (borra los sectores necesarios: tarda unos segundos) ---
    ESP_LOGI(TAG, "Target: '%s' (0x%08" PRIx32 "). Erasing flash...",
             target->label, target->address);
    if (esp_ota_begin(target, fw_download.size, &ota) != ESP_OK) {
        error = "esp_ota_begin failed";
        goto fail;
    }
    ota_open = true;

    if (psa_hash_setup(&sha, PSA_ALG_SHA_256) != PSA_SUCCESS) {
        error = "could not start the SHA-256 computation";
        goto fail;
    }

    // --- Descargar trozo a trozo ---
    total_chunks = (fw_download.size + OTA_CHUNK_SIZE - 1) / OTA_CHUNK_SIZE;
    ESP_LOGI(TAG, "Downloading %d chunks of %d bytes...", total_chunks, OTA_CHUNK_SIZE);

    for (int i = 0; i < total_chunks; i++) {
        int expected = fw_download.size - i * OTA_CHUNK_SIZE;   // el último puede ser menor
        if (expected > OTA_CHUNK_SIZE) {
            expected = OTA_CHUNK_SIZE;
        }

        if (!request_and_wait_chunk(i, expected)) {
            error = "could not download a chunk";
            goto fail;
        }
        if (esp_ota_write(ota, chunk_buf, expected) != ESP_OK) {
            error = "esp_ota_write failed";
            goto fail;
        }
        psa_hash_update(&sha, chunk_buf, expected);

        int pct = (i + 1) * 100 / total_chunks;
        if (pct >= last_pct + 10 || i == total_chunks - 1) {
            ESP_LOGI(TAG, "Downloaded %3d%% (%d/%d chunks)", pct, i + 1, total_chunks);
            last_pct = pct;
        }
    }
    publish_state("DOWNLOADED", NULL);

    // --- Verificar la huella SHA-256 contra la que calculó ThingsBoard ---
    if (psa_hash_finish(&sha, hash, sizeof(hash), &hash_len) != PSA_SUCCESS || hash_len != 32) {
        error = "could not finish the SHA-256 computation";
        goto fail;
    }
    for (int i = 0; i < 32; i++) {
        sprintf(&hash_hex[i * 2], "%02x", hash[i]);
    }
    if (strcasecmp(hash_hex, fw_download.checksum) != 0) {
        ESP_LOGE(TAG, "SHA-256 computed: %s", hash_hex);
        ESP_LOGE(TAG, "SHA-256 expected: %s", fw_download.checksum);
        error = "SHA-256 checksum mismatch";
        goto fail;
    }
    ESP_LOGI(TAG, "SHA-256 correct: %s", hash_hex);
    publish_state("VERIFIED", NULL);

    // Cerrar, comprobar la imagen y elegirla para el próximo arranque
    ota_open = false;                       // esp_ota_end libera el handle pase lo que pase
    if (esp_ota_end(ota) != ESP_OK) {
        error = "the downloaded image is not valid";
        goto fail;
    }

    if (esp_ota_set_boot_partition(target) != ESP_OK) {
        error = "could not change the boot partition";
        goto fail;
    }

    publish_state("UPDATING", NULL);
    ESP_LOGW(TAG, "===== OTA COMPLETED. Restarting in 3 s to boot %s =====",
             fw_download.version);
    vTaskDelay(pdMS_TO_TICKS(3000));           // margen para que salgan los mensajes MQTT
    esp_restart();                             // no vuelve

fail:
    ESP_LOGE(TAG, "===== OTA FAILED: %s =====", error);
    if (ota_open) {
        esp_ota_abort(ota);                    // descarta lo escrito; seguimos con la versión actual
    }
    psa_hash_abort(&sha);
    publish_state("FAILED", error);

    esp_wifi_set_ps(prev_ps);
    if (lock_ota != NULL) {
        esp_pm_lock_release(lock_ota);
    }
    ota_in_progress = false;
    vTaskDelete(NULL);
}

static void start_download(void)
{
    if (ota_in_progress) {
        return;
    }
    fw_download = fw_assigned;                 // copia: no cambia aunque llegue otro aviso
    fw_request_id++;
    ota_in_progress = true;

    // Tarea propia: escribir en flash es lento y no debe bloquear la tarea de MQTT
    if (xTaskCreate(ota_task, "ota", 8192, NULL, 5, NULL) != pdPASS) {
        ota_in_progress = false;
        ESP_LOGE(TAG, "Not enough memory to create the OTA task");
        publish_state("FAILED", "no memory for the OTA task");
    }
}

// Pide a ThingsBoard el firmware asignado.
// La usan los tres disparadores: arranque, hora programada y botón.
// 'motivo' solo sirve para el log: así se ve qué disparador la ha llamado.
static void ota_request_info(const char *reason)
{
    char topic[64];
    snprintf(topic, sizeof(topic), TOPIC_ATTR_REQUEST "%d", ++request_id);
    esp_mqtt_client_publish(ota_mqtt_client, topic,
                            "{\"sharedKeys\":\"" FW_KEYS "\"}", 0, 1, 0);
    ESP_LOGI(TAG, "[%s] Requesting the assigned firmware from ThingsBoard (request %d)",
             reason, request_id);
}

// Compara lo asignado con lo que llevamos y decide.
static void decide_update(void)
{
    const esp_app_desc_t *app = esp_app_get_description();

    if (ota_in_progress) {
        ESP_LOGI(TAG, "An update is already in progress.");
        return;
    }
    if (fw_assigned.title[0] == '\0' || fw_assigned.version[0] == '\0') {
        ESP_LOGI(TAG, "No firmware assigned in ThingsBoard. Nothing to do.");
        return;
    }

    ESP_LOGI(TAG, "Assigned: '%s' v%s (%d bytes, %s)",
             fw_assigned.title, fw_assigned.version,
             fw_assigned.size, fw_assigned.algorithm);

    if (strcmp(fw_assigned.title, app->project_name) != 0) {
        ESP_LOGE(TAG, "The package is for '%s' and I am '%s'. Rejected.",
                 fw_assigned.title, app->project_name);
        publish_state("FAILED", "fw_title does not match the project");
        return;
    }

    if (strcmp(fw_assigned.version, app->version) == 0) {
        ESP_LOGI(TAG, "Already running the assigned version (%s). No update needed.",
                 app->version);
        publish_state("UPDATED", NULL);
        return;
    }

    // Evita un bucle infinito: si esa versión ya falló (rollback), no se vuelve a instalar
    if (rejected_version[0] != '\0' && strcmp(fw_assigned.version, rejected_version) == 0) {
        ESP_LOGE(TAG, "Version %s already failed before (rollback). Not retrying.",
                 rejected_version);
        publish_state("FAILED", "the assigned version failed to boot (rollback)");
        return;
    }

    ESP_LOGW(TAG, ">>> UPDATE AVAILABLE: %s -> %s", app->version, fw_assigned.version);
    start_download();
}

// Respuesta a nuestra petición: fw_title,fw_version...
static void process_attributes_response(const char *data, int len)
{
    cJSON *root = cJSON_ParseWithLength(data, len);
    if (root == NULL) {
        ESP_LOGE(TAG, "Attributes response is not valid JSON");
        return;
    }

    memset(&fw_assigned, 0, sizeof(fw_assigned));     // empezamos de cero
    const cJSON *shared = cJSON_GetObjectItemCaseSensitive(root, "shared");
    if (cJSON_IsObject(shared)) {
        copy_text(fw_assigned.title,    sizeof(fw_assigned.title),
                     cJSON_GetObjectItemCaseSensitive(shared, "fw_title"));
        copy_text(fw_assigned.version,   sizeof(fw_assigned.version),
                     cJSON_GetObjectItemCaseSensitive(shared, "fw_version"));
        copy_text(fw_assigned.checksum,  sizeof(fw_assigned.checksum),
                     cJSON_GetObjectItemCaseSensitive(shared, "fw_checksum"));
        copy_text(fw_assigned.algorithm, sizeof(fw_assigned.algorithm),
                     cJSON_GetObjectItemCaseSensitive(shared, "fw_checksum_algorithm"));

        const cJSON *size = cJSON_GetObjectItemCaseSensitive(shared, "fw_size");
        if (cJSON_IsNumber(size)) {
            fw_assigned.size = size->valueint;
        }
    }
    cJSON_Delete(root);

    decide_update();
}

// RPC de ThingsBoard: {"method":"checkFirmware","params":...}
// Si el método es otro (por ejemplo setPowerSave del Hito 5) se ignora: lo atiende mqtt_main.c
static void process_rpc(const char *data, int len)
{
    cJSON *root = cJSON_ParseWithLength(data, len);
    if (root == NULL) {
        return;
    }
    const cJSON *method = cJSON_GetObjectItemCaseSensitive(root, "method");
    if (cJSON_IsString(method) && strcmp(method->valuestring, RPC_METHOD_OTA) == 0) {
        ESP_LOGW(TAG, "Dashboard button pressed (RPC '%s')", RPC_METHOD_OTA);
        ota_request_info("BUTTON");
    }
    cJSON_Delete(root);
}

// Primer fragmento de un mensaje v2/fw/response/<id>/chunk/<n>
static void begin_chunk(esp_mqtt_event_handle_t ev)
{
    char topic[80];
    int n = ev->topic_len < (int)sizeof(topic) - 1 ? ev->topic_len : (int)sizeof(topic) - 1;
    memcpy(topic, ev->topic, n);
    topic[n] = '\0';

    const char *p = strstr(topic, "/chunk/");
    int chunk_index = (p != NULL) ? atoi(p + strlen("/chunk/")) : -1;

    if (chunk_index != expected_chunk || ev->total_data_len > OTA_CHUNK_SIZE) {
        ESP_LOGW(TAG, "Chunk %d unexpected or too large (%d bytes). Ignored.",
                 chunk_index, ev->total_data_len);
        return;
    }
    receiving_chunk = true;
}

// Copia un fragmento. Si el mensaje no cabía en el buffer de MQTT llega en varios.
static void copy_chunk_fragment(esp_mqtt_event_handle_t ev)
{
    memcpy(chunk_buf + ev->current_data_offset, ev->data, ev->data_len);

    if (ev->current_data_offset + ev->data_len >= ev->total_data_len) {   // último fragmento
        receiving_chunk = false;
        received_chunk_len = ev->total_data_len;
        expected_chunk = -1;                   // no aceptar duplicados de este trozo
        xSemaphoreGive(sem_chunk);             // despertar a la tarea OTA
    }
}

// ---------------- Manejador de eventos MQTT ----------------
static void ota_mqtt_handler(void *arg, esp_event_base_t base,
                             int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = event_data;

    switch ((esp_mqtt_event_id_t)event_id) {

    case MQTT_EVENT_CONNECTED:
        // Rollback: si el firmware estaba a prueba, se valida
        if (pending_verify) {
            if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
                ESP_LOGI(TAG, "MQTT connected -> firmware VALIDATED. Rollback cancelled.");
                pending_verify = false;
            } else {
                ESP_LOGE(TAG, "Could not validate the firmware");
            }
        }
        //Informar de la versión 
        publish_version();

        // 3) Suscribirse ANTES de preguntar
        esp_mqtt_client_subscribe(ota_mqtt_client, TOPIC_ATTR_PUSH, 1);
        esp_mqtt_client_subscribe(ota_mqtt_client, TOPIC_FW_RESPONSE_SUB, 1);
        subscription_msg_id = esp_mqtt_client_subscribe(ota_mqtt_client, TOPIC_ATTR_RESPONSE_SUB, 1);
        break;

    case MQTT_EVENT_SUBSCRIBED:
        // Cuando TB confirma la suscripción a las respuestas, preguntamos (= COMPROBACIÓN AL ARRANCAR)
        if (event->msg_id == subscription_msg_id) {
            ota_request_info("BOOT");
        }
        break;

    case MQTT_EVENT_DATA:
        // Al empezar un mensaje nuevo, es un trozo de firmware?
        if (event->current_data_offset == 0) {
            receiving_chunk = false;
            if (topic_starts_with(event, TOPIC_FW_RESPONSE)) {
                begin_chunk(event);
            }
        }
        if (receiving_chunk) {
            copy_chunk_fragment(event);
            break;
        }

        // Resto de mensajes: pequeños, deben llegar en un solo fragmento
        if (event->current_data_offset != 0 || event->data_len != event->total_data_len) {
            break;
        }
        if (topic_starts_with(event, TOPIC_ATTR_RESPONSE)) {
            process_attributes_response(event->data, event->data_len);
        } else if (topic_starts_with(event, TOPIC_RPC_REQUEST)) {
            process_rpc(event->data, event->data_len);         
        } else if (topic_is(event, TOPIC_ATTR_PUSH)) {
            ESP_LOGI(TAG, "ThingsBoard reports an attributes change: %.*s",
                     event->data_len, event->data);
            ESP_LOGI(TAG, "It will be applied on restart, at %02d:%02d or when the button is pressed.",
                     OTA_SCHEDULED_HOUR, OTA_SCHEDULED_MINUTE);
        }
        break;

    default:
        break;
    }
}

// Se llama cada vez que SNTP ajusta el reloj (al arrancar y luego cada hora)
static void time_synced(struct timeval *tv)
{
    struct tm t;
    char text[32];
    localtime_r(&tv->tv_sec, &t);
    strftime(text, sizeof(text), "%d/%m/%Y %H:%M:%S", &t);
    ESP_LOGI(TAG, "Time synchronized by SNTP: %s", text);
}

static void start_clock(void)
{
    // Zona horaria: convierte la hora UTC que da SNTP a la hora de Madrid (con horario de verano)
    setenv("TZ", OTA_TIMEZONE, 1);
    tzset();

    // SNTP pide la hora a un servidor de Internet en segundo plano y la vuelve a pedir cada hora
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(OTA_NTP_SERVER);
    config.sync_cb = time_synced;
    if (esp_netif_sntp_init(&config) != ESP_OK) {
        ESP_LOGE(TAG, "Could not start SNTP: the scheduled update will not work");
    }
}

// Tarea que mira la hora cada 20 s y lanza la comprobación una vez al día
static void scheduled_task(void *arg)
{
    int last_day = -1;    // día del año (0-365) en que ya se hizo la comprobación

    ESP_LOGI(TAG, "Scheduled update: every day at %02d:%02d",
             OTA_SCHEDULED_HOUR, OTA_SCHEDULED_MINUTE);

    while (1) {
        time_t now = time(NULL);
        struct tm t;
        localtime_r(&now, &t);

        bool time_valid = (t.tm_year + 1900) >= OTA_MIN_VALID_YEAR;
        bool is_time  = (t.tm_hour == OTA_SCHEDULED_HOUR &&
                            t.tm_min  == OTA_SCHEDULED_MINUTE);

        if (time_valid && is_time && t.tm_yday != last_day) {
            last_day = t.tm_yday;           // no repetir hasta mañana
            ESP_LOGW(TAG, "It is %02d:%02d: SCHEDULED firmware check",
                     t.tm_hour, t.tm_min);
            ota_request_info("SCHEDULED");
        }
        vTaskDelay(pdMS_TO_TICKS(OTA_TIME_CHECK_MS));
    }
}

// ---------------- API pública ----------------
void ota_start(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *running = esp_ota_get_running_partition();

    ESP_LOGI(TAG, "Firmware '%s' version '%s'", app->project_name, app->version);
    ESP_LOGI(TAG, "Running from '%s' (0x%08" PRIx32 ")", running->label, running->address);

    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(running, &state) == ESP_OK) {
        if (state == ESP_OTA_IMG_PENDING_VERIFY) {
            pending_verify = true;
            ESP_LOGW(TAG, "New firmware ON TRIAL: it will be validated when MQTT connects. "
                          "If it restarts before that, it will roll back to the previous version.");
        } else {
            ESP_LOGI(TAG, "OTA state: %d (2 = valid)", state);
        }
    } else {
        ESP_LOGI(TAG, "Firmware flashed over USB (no OTA state)");
    }

    // ¿Venimos de un rollback? Apuntamos qué versión falló para no reinstalarla
    const esp_partition_t *invalid = esp_ota_get_last_invalid_partition();
    if (invalid != NULL) {
        esp_app_desc_t desc;
        if (esp_ota_get_partition_description(invalid, &desc) == ESP_OK) {
            snprintf(rejected_version, sizeof(rejected_version), "%s", desc.version);
            ESP_LOGW(TAG, "ROLLBACK detected: version %s did not boot correctly and this one was restored",
                     rejected_version);
        }
    }

    // Recursos de la descarga
    psa_crypto_init();
    sem_chunk = xSemaphoreCreateBinary();
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "ota", &lock_ota) != ESP_OK) {
        lock_ota = NULL;                       // sin gestión de energía: no hace falta
    }

    ota_mqtt_client = mqtt_get_client();
    if (ota_mqtt_client == NULL) {
        ESP_LOGE(TAG, "MQTT client not created; call ota_start() between mqtt_app_init() and mqtt_app_start()");
        return;
    }
    // Escuchamos TODOS los eventos (conexión, suscripción y datos)
    esp_mqtt_client_register_event(ota_mqtt_client, ESP_EVENT_ANY_ID, ota_mqtt_handler, NULL);

    //reloj y tarea de la actualización programada
    start_clock();
    if (xTaskCreate(scheduled_task, "ota_sched", 4096, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Could not create the scheduled update task");
    }
}
