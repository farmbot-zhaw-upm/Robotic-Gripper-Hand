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

#define TOPIC_TELEMETRIA        "v2/t"            // = v1/devices/me/telemetry
#define TOPIC_ATTR_PUSH         "v2/a"            // = v1/devices/me/attributes (avisos de cambio)
#define TOPIC_ATTR_REQUEST      "v2/a/req/"       // + id   = v1/devices/me/attributes/request/
#define TOPIC_ATTR_RESPONSE     "v2/a/res/"       // + id   = v1/devices/me/attributes/response/
#define TOPIC_ATTR_RESPONSE_SUB "v2/a/res/+"
#define TOPIC_RPC_REQUEST       "v1/devices/me/rpc/request/"          // + id
#define RPC_METODO_OTA          "checkFirmware"
#define TOPIC_FW_REQUEST        "v2/fw/request/"                      // + id + /chunk/ + n
#define TOPIC_FW_RESPONSE       "v2/fw/response/"                     // + id + /chunk/ + n
#define TOPIC_FW_RESPONSE_SUB   "v2/fw/response/+/chunk/+"

// Atributos compartidos que crea ThingsBoard al asignar un paquete
#define FW_KEYS "fw_title,fw_version,fw_size,fw_checksum,fw_checksum_algorithm"

// ---------------- Parámetros de la descarga ----------------
#define OTA_CHUNK_SIZE        4096    // bytes por trozo (tamaño de un sector de flash)
#define OTA_TIMEOUT_CHUNK_MS  10000   // espera máxima por cada trozo
#define OTA_REINTENTOS        3       // veces que se pide un trozo antes de rendirse

#define OTA_HORA_PROGRAMADA   12     // todos los días a las 03:00 (hora de Madrid)
#define OTA_MINUTO_PROGRAMADO 10
// Madrid: CET UTC+1 en invierno y CEST UTC+2 en verano,
// del último domingo de marzo al último domingo de octubre a las 03:00
#define OTA_ZONA_HORARIA      "CET-1CEST,M3.5.0,M10.5.0/3"
#define OTA_SERVIDOR_NTP      "pool.ntp.org"
#define OTA_REVISION_HORA_MS  20000   // cada cuánto mira la tarea qué hora es
#define OTA_ANIO_MINIMO_VALIDO 2025   // antes de sincronizar, el reloj marca 1970

esp_mqtt_client_handle_t mqtt_obtener_cliente(void);

typedef struct {
    char titulo[32];
    char version[32];
    int  tamano;            // bytes
    char checksum[65];      // SHA-256 = 64 caracteres hex + '\0'
    char algoritmo[16];
} fw_info_t;

static fw_info_t fw_asignado;
static fw_info_t fw_descarga;
static esp_mqtt_client_handle_t cliente_mqtt = NULL;
static bool pendiente_verificar = false;
static char version_rechazada[32] = "";
static int  id_peticion = 0;
static int  id_peticion_fw = 0;
static int  msg_id_suscripcion = -1;

// Comunicación entre el manejador MQTT (recibe) y la tarea OTA (escribe en flash)
static volatile bool ota_en_curso = false;
static volatile int  chunk_esperado = -1;      
static volatile int  chunk_recibido_len = 0;
static bool          recibiendo_chunk = false; 
static uint8_t       chunk_buf[OTA_CHUNK_SIZE];
static SemaphoreHandle_t sem_chunk = NULL;
static esp_pm_lock_handle_t lock_ota = NULL;

// ---------------- Utilidades ----------------
static void publicar_telemetria(const char *json)
{
    esp_mqtt_client_publish(cliente_mqtt, TOPIC_TELEMETRIA, json, 0, 1, 0);
}

static void publicar_version(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    char json[128];
    snprintf(json, sizeof(json),
             "{\"current_fw_title\":\"%s\",\"current_fw_version\":\"%s\"}",
             app->project_name, app->version);
    publicar_telemetria(json);
    ESP_LOGI(TAG, "Version enviada a ThingsBoard: %s", json);
}

// Informa del estado de la OTA. error puede ser NULL.
static void publicar_estado(const char *estado, const char *error)
{
    char json[160];
    if (error != NULL) {
        snprintf(json, sizeof(json), "{\"fw_state\":\"%s\",\"fw_error\":\"%s\"}", estado, error);
    } else {
        snprintf(json, sizeof(json), "{\"fw_state\":\"%s\"}", estado);
    }
    publicar_telemetria(json);
    ESP_LOGI(TAG, "Estado enviado: %s", json);
}

// ¿El topic recibido es exactamente 't'?  (event->topic NO acaba en '\0')
static bool topic_es(esp_mqtt_event_handle_t ev, const char *t)
{
    size_t n = strlen(t);
    return ev->topic_len == (int)n && strncmp(ev->topic, t, n) == 0;
}

// ¿El topic recibido empieza por 'prefijo'?
static bool topic_empieza_por(esp_mqtt_event_handle_t ev, const char *prefijo)
{
    size_t n = strlen(prefijo);
    return ev->topic_len >= (int)n && strncmp(ev->topic, prefijo, n) == 0;
}

static void copiar_texto(char *destino, size_t tam, const cJSON *item)
{
    if (cJSON_IsString(item) && item->valuestring != NULL) {
        snprintf(destino, tam, "%s", item->valuestring);
    }
}

// Pide el trozo 'indice' y espera a que el manejador MQTT avise de que ha llegado.
static bool pedir_y_esperar_chunk(int indice, int tam_esperado)
{
    char topic[64];
    char payload[12];
    snprintf(topic, sizeof(topic), TOPIC_FW_REQUEST "%d/chunk/%d", id_peticion_fw, indice);
    snprintf(payload, sizeof(payload), "%d", OTA_CHUNK_SIZE);   // TB: el payload es el tamaño del trozo

    for (int intento = 1; intento <= OTA_REINTENTOS; intento++) {
        xSemaphoreTake(sem_chunk, 0);          // descartar avisos antiguos
        chunk_esperado = indice;               // a partir de aquí el manejador acepta este trozo
        esp_mqtt_client_publish(cliente_mqtt, topic, payload, 0, 0, 0);

        if (xSemaphoreTake(sem_chunk, pdMS_TO_TICKS(OTA_TIMEOUT_CHUNK_MS)) == pdTRUE) {
            if (chunk_recibido_len == tam_esperado) {
                return true;
            }
            ESP_LOGW(TAG, "Trozo %d: llegaron %d bytes y esperaba %d (intento %d/%d)",
                     indice, chunk_recibido_len, tam_esperado, intento, OTA_REINTENTOS);
        } else {
            ESP_LOGW(TAG, "Trozo %d: sin respuesta (intento %d/%d)",
                     indice, intento, OTA_REINTENTOS);
        }
    }
    chunk_esperado = -1;
    return false;
}

static void tarea_ota(void *arg)
{
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *destino = NULL;
    esp_ota_handle_t ota = 0;
    bool ota_abierta = false;
    psa_hash_operation_t sha = PSA_HASH_OPERATION_INIT;
    uint8_t hash[32];
    size_t hash_len = 0;
    char hash_hex[65];
    const char *error = NULL;
    wifi_ps_type_t ps_anterior = WIFI_PS_NONE;
    int total_chunks = 0;
    int ultimo_pct = 0;

    ESP_LOGW(TAG, "===== INICIO OTA: %s -> %s (%d bytes) =====",
             app->version, fw_descarga.version, fw_descarga.tamano);

    // Rendimiento: sin light sleep y sin ahorro de energía del WiFi mientras dure la descarga
    if (lock_ota != NULL) {
        esp_pm_lock_acquire(lock_ota);
    }
    esp_wifi_get_ps(&ps_anterior);
    esp_wifi_set_ps(WIFI_PS_NONE);

    publicar_estado("DOWNLOADING", NULL);

    // --- Comprobaciones previas ---
    if (strcasecmp(fw_descarga.algoritmo, "SHA256") != 0) {
        error = "algoritmo de checksum no soportado";
        goto fallo;
    }
    destino = esp_ota_get_next_update_partition(NULL);   // la ranura que NO se está ejecutando
    if (destino == NULL) {
        error = "no hay particion OTA libre";
        goto fallo;
    }
    if (fw_descarga.tamano <= 0 || (uint32_t)fw_descarga.tamano > destino->size) {
        error = "tamano de firmware invalido";
        goto fallo;
    }

    // --- Preparar la escritura (borra los sectores necesarios: tarda unos segundos) ---
    ESP_LOGI(TAG, "Destino: '%s' (0x%08" PRIx32 "). Borrando flash...",
             destino->label, destino->address);
    if (esp_ota_begin(destino, fw_descarga.tamano, &ota) != ESP_OK) {
        error = "esp_ota_begin fallo";
        goto fallo;
    }
    ota_abierta = true;

    if (psa_hash_setup(&sha, PSA_ALG_SHA_256) != PSA_SUCCESS) {
        error = "no se pudo iniciar el calculo SHA-256";
        goto fallo;
    }

    // --- Descargar trozo a trozo ---
    total_chunks = (fw_descarga.tamano + OTA_CHUNK_SIZE - 1) / OTA_CHUNK_SIZE;
    ESP_LOGI(TAG, "Descargando %d trozos de %d bytes...", total_chunks, OTA_CHUNK_SIZE);

    for (int i = 0; i < total_chunks; i++) {
        int esperado = fw_descarga.tamano - i * OTA_CHUNK_SIZE;   // el último puede ser menor
        if (esperado > OTA_CHUNK_SIZE) {
            esperado = OTA_CHUNK_SIZE;
        }

        if (!pedir_y_esperar_chunk(i, esperado)) {
            error = "no se pudo descargar un trozo";
            goto fallo;
        }
        if (esp_ota_write(ota, chunk_buf, esperado) != ESP_OK) {
            error = "esp_ota_write fallo";
            goto fallo;
        }
        psa_hash_update(&sha, chunk_buf, esperado);

        int pct = (i + 1) * 100 / total_chunks;
        if (pct >= ultimo_pct + 10 || i == total_chunks - 1) {
            ESP_LOGI(TAG, "Descargado %3d%% (%d/%d trozos)", pct, i + 1, total_chunks);
            ultimo_pct = pct;
        }
    }
    publicar_estado("DOWNLOADED", NULL);

    // --- Verificar la huella SHA-256 contra la que calculó ThingsBoard ---
    if (psa_hash_finish(&sha, hash, sizeof(hash), &hash_len) != PSA_SUCCESS || hash_len != 32) {
        error = "no se pudo terminar el calculo SHA-256";
        goto fallo;
    }
    for (int i = 0; i < 32; i++) {
        sprintf(&hash_hex[i * 2], "%02x", hash[i]);
    }
    if (strcasecmp(hash_hex, fw_descarga.checksum) != 0) {
        ESP_LOGE(TAG, "SHA-256 calculado: %s", hash_hex);
        ESP_LOGE(TAG, "SHA-256 esperado:  %s", fw_descarga.checksum);
        error = "checksum SHA-256 no coincide";
        goto fallo;
    }
    ESP_LOGI(TAG, "SHA-256 correcto: %s", hash_hex);
    publicar_estado("VERIFIED", NULL);

    // Cerrar, comprobar la imagen y elegirla para el próximo arranque
    ota_abierta = false;                       // esp_ota_end libera el handle pase lo que pase
    if (esp_ota_end(ota) != ESP_OK) {
        error = "la imagen descargada no es valida";
        goto fallo;
    }

    if (esp_ota_set_boot_partition(destino) != ESP_OK) {
        error = "no se pudo cambiar la particion de arranque";
        goto fallo;
    }

    publicar_estado("UPDATING", NULL);
    ESP_LOGW(TAG, "===== OTA COMPLETADA. Reiniciando en 3 s para arrancar la %s =====",
             fw_descarga.version);
    vTaskDelay(pdMS_TO_TICKS(3000));           // margen para que salgan los mensajes MQTT
    esp_restart();                             // no vuelve

fallo:
    ESP_LOGE(TAG, "===== OTA FALLIDA: %s =====", error);
    if (ota_abierta) {
        esp_ota_abort(ota);                    // descarta lo escrito; seguimos con la versión actual
    }
    psa_hash_abort(&sha);
    publicar_estado("FAILED", error);

    esp_wifi_set_ps(ps_anterior);
    if (lock_ota != NULL) {
        esp_pm_lock_release(lock_ota);
    }
    ota_en_curso = false;
    vTaskDelete(NULL);
}

static void iniciar_descarga(void)
{
    if (ota_en_curso) {
        return;
    }
    fw_descarga = fw_asignado;                 // copia: no cambia aunque llegue otro aviso
    id_peticion_fw++;
    ota_en_curso = true;

    // Tarea propia: escribir en flash es lento y no debe bloquear la tarea de MQTT
    if (xTaskCreate(tarea_ota, "ota", 8192, NULL, 5, NULL) != pdPASS) {
        ota_en_curso = false;
        ESP_LOGE(TAG, "No hay memoria para crear la tarea OTA");
        publicar_estado("FAILED", "sin memoria para la tarea OTA");
    }
}

// Pide a ThingsBoard el firmware asignado.
// La usan los tres disparadores: arranque, hora programada y botón.
// 'motivo' solo sirve para el log: así se ve qué disparador la ha llamado.
static void ota_solicitar_info(const char *motivo)
{
    char topic[64];
    snprintf(topic, sizeof(topic), TOPIC_ATTR_REQUEST "%d", ++id_peticion);
    esp_mqtt_client_publish(cliente_mqtt, topic,
                            "{\"sharedKeys\":\"" FW_KEYS "\"}", 0, 1, 0);
    ESP_LOGI(TAG, "[%s] Pidiendo a ThingsBoard el firmware asignado (peticion %d)",
             motivo, id_peticion);
}

// Compara lo asignado con lo que llevamos y decide.
static void decidir_actualizacion(void)
{
    const esp_app_desc_t *app = esp_app_get_description();

    if (ota_en_curso) {
        ESP_LOGI(TAG, "Ya hay una actualizacion en curso.");
        return;
    }
    if (fw_asignado.titulo[0] == '\0' || fw_asignado.version[0] == '\0') {
        ESP_LOGI(TAG, "No hay firmware asignado en ThingsBoard. Nada que hacer.");
        return;
    }

    ESP_LOGI(TAG, "Asignado: '%s' v%s (%d bytes, %s)",
             fw_asignado.titulo, fw_asignado.version,
             fw_asignado.tamano, fw_asignado.algoritmo);

    if (strcmp(fw_asignado.titulo, app->project_name) != 0) {
        ESP_LOGE(TAG, "El paquete es para '%s' y yo soy '%s'. Se rechaza.",
                 fw_asignado.titulo, app->project_name);
        publicar_estado("FAILED", "fw_title no coincide con el proyecto");
        return;
    }

    if (strcmp(fw_asignado.version, app->version) == 0) {
        ESP_LOGI(TAG, "Ya llevo la version asignada (%s). No hace falta actualizar.",
                 app->version);
        publicar_estado("UPDATED", NULL);
        return;
    }

    // Evita un bucle infinito: si esa versión ya falló (rollback), no se vuelve a instalar
    if (version_rechazada[0] != '\0' && strcmp(fw_asignado.version, version_rechazada) == 0) {
        ESP_LOGE(TAG, "La version %s ya fallo antes (rollback). No se reintenta.",
                 version_rechazada);
        publicar_estado("FAILED", "la version asignada fallo al arrancar (rollback)");
        return;
    }

    ESP_LOGW(TAG, ">>> HAY ACTUALIZACION: %s -> %s", app->version, fw_asignado.version);
    iniciar_descarga();
}

// Respuesta a nuestra petición: fw_title,fw_version...
static void procesar_respuesta_atributos(const char *datos, int len)
{
    cJSON *raiz = cJSON_ParseWithLength(datos, len);
    if (raiz == NULL) {
        ESP_LOGE(TAG, "Respuesta de atributos no es JSON valido");
        return;
    }

    memset(&fw_asignado, 0, sizeof(fw_asignado));     // empezamos de cero
    const cJSON *shared = cJSON_GetObjectItemCaseSensitive(raiz, "shared");
    if (cJSON_IsObject(shared)) {
        copiar_texto(fw_asignado.titulo,    sizeof(fw_asignado.titulo),
                     cJSON_GetObjectItemCaseSensitive(shared, "fw_title"));
        copiar_texto(fw_asignado.version,   sizeof(fw_asignado.version),
                     cJSON_GetObjectItemCaseSensitive(shared, "fw_version"));
        copiar_texto(fw_asignado.checksum,  sizeof(fw_asignado.checksum),
                     cJSON_GetObjectItemCaseSensitive(shared, "fw_checksum"));
        copiar_texto(fw_asignado.algoritmo, sizeof(fw_asignado.algoritmo),
                     cJSON_GetObjectItemCaseSensitive(shared, "fw_checksum_algorithm"));

        const cJSON *tam = cJSON_GetObjectItemCaseSensitive(shared, "fw_size");
        if (cJSON_IsNumber(tam)) {
            fw_asignado.tamano = tam->valueint;
        }
    }
    cJSON_Delete(raiz);

    decidir_actualizacion();
}

// RPC de ThingsBoard: {"method":"checkFirmware","params":...}
// Si el método es otro (por ejemplo setPowerSave del Hito 5) se ignora: lo atiende mqtt_main.c
static void procesar_rpc(const char *datos, int len)
{
    cJSON *raiz = cJSON_ParseWithLength(datos, len);
    if (raiz == NULL) {
        return;
    }
    const cJSON *metodo = cJSON_GetObjectItemCaseSensitive(raiz, "method");
    if (cJSON_IsString(metodo) && strcmp(metodo->valuestring, RPC_METODO_OTA) == 0) {
        ESP_LOGW(TAG, "Boton del dashboard pulsado (RPC '%s')", RPC_METODO_OTA);
        ota_solicitar_info("BOTON");
    }
    cJSON_Delete(raiz);
}

// Primer fragmento de un mensaje v2/fw/response/<id>/chunk/<n>
static void empezar_chunk(esp_mqtt_event_handle_t ev)
{
    char topic[80];
    int n = ev->topic_len < (int)sizeof(topic) - 1 ? ev->topic_len : (int)sizeof(topic) - 1;
    memcpy(topic, ev->topic, n);
    topic[n] = '\0';

    const char *p = strstr(topic, "/chunk/");
    int indice = (p != NULL) ? atoi(p + strlen("/chunk/")) : -1;

    if (indice != chunk_esperado || ev->total_data_len > OTA_CHUNK_SIZE) {
        ESP_LOGW(TAG, "Trozo %d inesperado o demasiado grande (%d bytes). Se ignora.",
                 indice, ev->total_data_len);
        return;
    }
    recibiendo_chunk = true;
}

// Copia un fragmento. Si el mensaje no cabía en el buffer de MQTT llega en varios.
static void copiar_fragmento_chunk(esp_mqtt_event_handle_t ev)
{
    memcpy(chunk_buf + ev->current_data_offset, ev->data, ev->data_len);

    if (ev->current_data_offset + ev->data_len >= ev->total_data_len) {   // último fragmento
        recibiendo_chunk = false;
        chunk_recibido_len = ev->total_data_len;
        chunk_esperado = -1;                   // no aceptar duplicados de este trozo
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
        if (pendiente_verificar) {
            if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
                ESP_LOGI(TAG, "MQTT conectado -> firmware VALIDADO. Rollback cancelado.");
                pendiente_verificar = false;
            } else {
                ESP_LOGE(TAG, "No se pudo validar el firmware");
            }
        }
        //Informar de la versión 
        publicar_version();

        // 3) Suscribirse ANTES de preguntar
        esp_mqtt_client_subscribe(cliente_mqtt, TOPIC_ATTR_PUSH, 1);
        esp_mqtt_client_subscribe(cliente_mqtt, TOPIC_FW_RESPONSE_SUB, 1);
        msg_id_suscripcion = esp_mqtt_client_subscribe(cliente_mqtt, TOPIC_ATTR_RESPONSE_SUB, 1);
        break;

    case MQTT_EVENT_SUBSCRIBED:
        // Cuando TB confirma la suscripción a las respuestas, preguntamos (= COMPROBACIÓN AL ARRANCAR)
        if (event->msg_id == msg_id_suscripcion) {
            ota_solicitar_info("ARRANQUE");
        }
        break;

    case MQTT_EVENT_DATA:
        // Al empezar un mensaje nuevo, es un trozo de firmware?
        if (event->current_data_offset == 0) {
            recibiendo_chunk = false;
            if (topic_empieza_por(event, TOPIC_FW_RESPONSE)) {
                empezar_chunk(event);
            }
        }
        if (recibiendo_chunk) {
            copiar_fragmento_chunk(event);
            break;
        }

        // Resto de mensajes: pequeños, deben llegar en un solo fragmento
        if (event->current_data_offset != 0 || event->data_len != event->total_data_len) {
            break;
        }
        if (topic_empieza_por(event, TOPIC_ATTR_RESPONSE)) {
            procesar_respuesta_atributos(event->data, event->data_len);
        } else if (topic_empieza_por(event, TOPIC_RPC_REQUEST)) {
            procesar_rpc(event->data, event->data_len);         
        } else if (topic_es(event, TOPIC_ATTR_PUSH)) {
            ESP_LOGI(TAG, "ThingsBoard avisa de un cambio en los atributos: %.*s",
                     event->data_len, event->data);
            ESP_LOGI(TAG, "Se aplicara al reiniciar, a las %02d:%02d o al pulsar el boton.",
                     OTA_HORA_PROGRAMADA, OTA_MINUTO_PROGRAMADO);
        }
        break;

    default:
        break;
    }
}

// Se llama cada vez que SNTP ajusta el reloj (al arrancar y luego cada hora)
static void hora_sincronizada(struct timeval *tv)
{
    struct tm t;
    char texto[32];
    localtime_r(&tv->tv_sec, &t);
    strftime(texto, sizeof(texto), "%d/%m/%Y %H:%M:%S", &t);
    ESP_LOGI(TAG, "Hora sincronizada por SNTP: %s", texto);
}

static void iniciar_reloj(void)
{
    // Zona horaria: convierte la hora UTC que da SNTP a la hora de Madrid (con horario de verano)
    setenv("TZ", OTA_ZONA_HORARIA, 1);
    tzset();

    // SNTP pide la hora a un servidor de Internet en segundo plano y la vuelve a pedir cada hora
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(OTA_SERVIDOR_NTP);
    config.sync_cb = hora_sincronizada;
    if (esp_netif_sntp_init(&config) != ESP_OK) {
        ESP_LOGE(TAG, "No se pudo iniciar SNTP: la actualizacion programada no funcionara");
    }
}

// Tarea que mira la hora cada 20 s y lanza la comprobación una vez al día
static void tarea_programada(void *arg)
{
    int ultimo_dia = -1;    // día del año (0-365) en que ya se hizo la comprobación

    ESP_LOGI(TAG, "Actualizacion programada: todos los dias a las %02d:%02d",
             OTA_HORA_PROGRAMADA, OTA_MINUTO_PROGRAMADO);

    while (1) {
        time_t ahora = time(NULL);
        struct tm t;
        localtime_r(&ahora, &t);

        bool hora_valida = (t.tm_year + 1900) >= OTA_ANIO_MINIMO_VALIDO;
        bool es_la_hora  = (t.tm_hour == OTA_HORA_PROGRAMADA &&
                            t.tm_min  == OTA_MINUTO_PROGRAMADO);

        if (hora_valida && es_la_hora && t.tm_yday != ultimo_dia) {
            ultimo_dia = t.tm_yday;           // no repetir hasta mañana
            ESP_LOGW(TAG, "Son las %02d:%02d: comprobacion PROGRAMADA de firmware",
                     t.tm_hour, t.tm_min);
            ota_solicitar_info("PROGRAMADA");
        }
        vTaskDelay(pdMS_TO_TICKS(OTA_REVISION_HORA_MS));
    }
}

// ---------------- API pública ----------------
void ota_iniciar(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *running = esp_ota_get_running_partition();

    ESP_LOGI(TAG, "Firmware '%s' version '%s'", app->project_name, app->version);
    ESP_LOGI(TAG, "Ejecutando desde '%s' (0x%08" PRIx32 ")", running->label, running->address);

    esp_ota_img_states_t estado;
    if (esp_ota_get_state_partition(running, &estado) == ESP_OK) {
        if (estado == ESP_OTA_IMG_PENDING_VERIFY) {
            pendiente_verificar = true;
            ESP_LOGW(TAG, "Firmware nuevo A PRUEBA: se validara al conectar MQTT. "
                          "Si se reinicia antes, se volvera a la version anterior.");
        } else {
            ESP_LOGI(TAG, "Estado OTA: %d (2 = valido)", estado);
        }
    } else {
        ESP_LOGI(TAG, "Firmware grabado por USB (sin estado OTA)");
    }

    // ¿Venimos de un rollback? Apuntamos qué versión falló para no reinstalarla
    const esp_partition_t *invalida = esp_ota_get_last_invalid_partition();
    if (invalida != NULL) {
        esp_app_desc_t desc;
        if (esp_ota_get_partition_description(invalida, &desc) == ESP_OK) {
            snprintf(version_rechazada, sizeof(version_rechazada), "%s", desc.version);
            ESP_LOGW(TAG, "ROLLBACK detectado: la version %s no arranco bien y se volvio a esta",
                     version_rechazada);
        }
    }

    // Recursos de la descarga
    psa_crypto_init();
    sem_chunk = xSemaphoreCreateBinary();
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "ota", &lock_ota) != ESP_OK) {
        lock_ota = NULL;                       // sin gestión de energía: no hace falta
    }

    cliente_mqtt = mqtt_obtener_cliente();
    if (cliente_mqtt == NULL) {
        ESP_LOGE(TAG, "Cliente MQTT no creado; llama a ota_iniciar() tras mqtt_app_start()");
        return;
    }
    // Escuchamos TODOS los eventos (conexión, suscripción y datos)
    esp_mqtt_client_register_event(cliente_mqtt, ESP_EVENT_ANY_ID, ota_mqtt_handler, NULL);

    //reloj y tarea de la actualización programada
    iniciar_reloj();
    if (xTaskCreate(tarea_programada, "ota_prog", 4096, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "No se pudo crear la tarea de actualizacion programada");
    }
}
