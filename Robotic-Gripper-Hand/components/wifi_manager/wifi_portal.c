#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include "sys/param.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "wifi_portal.h"

static const char *TAG = "wifi_portal";
static httpd_handle_t s_server = NULL;

/* El navegador manda el formulario codificado (%XX y '+') y httpd_query_key_value no lo
 * decodifica. Sin esto una contrasena como "SBCwifi$" se guardaria como "SBCwifi%24".
 * Se decodifica sobre el mismo buffer. */
static void decodificar_url(char *texto)
{
    char *lectura = texto;
    char *escritura = texto;
    while (*lectura) {
        if (*lectura == '%' && isxdigit((unsigned char)lectura[1]) &&
            isxdigit((unsigned char)lectura[2])) {
            char hex[3] = { lectura[1], lectura[2], '\0' };
            *escritura++ = (char)strtol(hex, NULL, 16);
            lectura += 3;
        } else if (*lectura == '+') {
            *escritura++ = ' ';
            lectura++;
        } else {
            *escritura++ = *lectura++;
        }
    }
    *escritura = '\0';
}

/* GET / : escanea redes y manda el formulario */
static esp_err_t get_handler_HTTP(httpd_req_t *req)
{
    /* 1. Escaneo de redes disponibles */
    wifi_scan_config_t scan_config = {
        .ssid = 0,
        .bssid = 0,
        .channel = 0,
        .show_hidden = false
    };
    ESP_ERROR_CHECK(esp_wifi_scan_start(&scan_config, true));

    uint16_t ap_count = 0;
    esp_wifi_scan_get_ap_num(&ap_count);

    wifi_ap_record_t *ap_info = NULL;
    if (ap_count > 0) {
        ap_info = malloc(sizeof(wifi_ap_record_t) * ap_count);
        if (ap_info == NULL) {
            httpd_resp_send_500(req);
            return ESP_FAIL;
        }
        ESP_ERROR_CHECK(esp_wifi_scan_get_ap_records(&ap_count, ap_info));
    }
    ESP_LOGI(TAG, "Escaneo completado. %d redes encontradas.", ap_count);

    /* 2. Pagina a trozos (chunks) para no saturar la RAM */
    /* Trozo A: cabecera y apertura del formulario */
    const char *cabecera =
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\"></head><body>"
        "<h1>Configurar ESP32</h1><form action=\"/guardar\" method=\"POST\">"
        "<label>1. Elige tu red Wi-Fi:</label><br><select name=\"ssid\">";
    httpd_resp_send_chunk(req, cabecera, HTTPD_RESP_USE_STRLEN);

    /* Trozo B: cada red como <option>, reciclando un buffer pequeno */
    for (int i = 0; i < ap_count; i++) {
        char opcion[160];
        snprintf(opcion, sizeof(opcion),
                 "<option value=\"%s\">%s (Senal: %d)</option>",
                 (const char *)ap_info[i].ssid, (const char *)ap_info[i].ssid, ap_info[i].rssi);
        httpd_resp_send_chunk(req, opcion, HTTPD_RESP_USE_STRLEN);
    }

    /* Trozo C: campo contrasena y boton */
    const char *pie =
        "</select><br><br><label>2. Contrasena:</label><br>"
        "<input type=\"password\" name=\"pass\"><br><br>"
        "<input type=\"submit\" value=\"Conectar\"></form></body></html>";
    httpd_resp_send_chunk(req, pie, HTTPD_RESP_USE_STRLEN);

    /* Trozo D: vacio, avisa al navegador de que hemos terminado */
    httpd_resp_send_chunk(req, NULL, 0);

    /* Liberar la RAM del array de redes */
    free(ap_info);
    return ESP_OK;
}

/* POST /guardar : guarda la red en NVS y reinicia */
static esp_err_t guardar_post_handler(httpd_req_t *req)
{
    char datos_recibidos[128];
    /* truncamos si el cuerpo es mayor que el buffer */
    size_t recv_size = MIN(req->content_len, sizeof(datos_recibidos) - 1);

    int ret = httpd_req_recv(req, datos_recibidos, recv_size);
    if (ret <= 0) {
        if (ret == HTTPD_SOCK_ERR_TIMEOUT) {
            httpd_resp_send_408(req);
        }
        return ESP_FAIL;
    }

    datos_recibidos[ret] = '\0';
    char ssid_nuevo[32] = {0};
    char pass_nuevo[64] = {0};
    httpd_query_key_value(datos_recibidos, "ssid", ssid_nuevo, sizeof(ssid_nuevo));
    httpd_query_key_value(datos_recibidos, "pass", pass_nuevo, sizeof(pass_nuevo));
    decodificar_url(ssid_nuevo);
    decodificar_url(pass_nuevo);

    /* Guardar en NVS */
    nvs_handle_t ficherowifi;
    if (nvs_open("WIFI", NVS_READWRITE, &ficherowifi) == ESP_OK) {
        int32_t num_redes = 0;
        nvs_get_i32(ficherowifi, "num_redes", &num_redes);

        char key_ssid[20];
        char key_pass[20];
        snprintf(key_ssid, sizeof(key_ssid), "ssid_%ld", (long)num_redes);
        snprintf(key_pass, sizeof(key_pass), "pass_%ld", (long)num_redes);

        nvs_set_str(ficherowifi, key_ssid, ssid_nuevo);
        nvs_set_str(ficherowifi, key_pass, pass_nuevo);
        nvs_set_i32(ficherowifi, "num_redes", num_redes + 1);   /* una red mas */
        nvs_commit(ficherowifi);
        nvs_close(ficherowifi);

        ESP_LOGI(TAG, "Red guardada correctamente.");
    }

    /* Confirmacion al movil */
    const char *respuesta =
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\"></head>"
        "<body><h1>Datos guardados</h1><p>El ESP32 se esta reiniciando para conectarse...</p></body></html>";
    httpd_resp_send(req, respuesta, HTTPD_RESP_USE_STRLEN);

    /* 2 s de margen para que el movil reciba la pagina, y reiniciamos */
    vTaskDelay(2000 / portTICK_PERIOD_MS);
    esp_restart();
    return ESP_OK;
}

esp_err_t wifi_portal_start(void)
{
    if (s_server != NULL) {
        return ESP_OK;   /* ya arrancado */
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    esp_err_t err = httpd_start(&s_server, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Error iniciando el servidor!");
        s_server = NULL;
        return err;
    }

    httpd_uri_t uri_get = {
        .uri      = "/",
        .method   = HTTP_GET,
        .handler  = get_handler_HTTP,
        .user_ctx = NULL
    };
    httpd_uri_t uri_post = {
        .uri      = "/guardar",
        .method   = HTTP_POST,
        .handler  = guardar_post_handler,
        .user_ctx = NULL
    };
    httpd_register_uri_handler(s_server, &uri_get);
    httpd_register_uri_handler(s_server, &uri_post);
    return ESP_OK;
}

void wifi_portal_stop(void)
{
    if (s_server != NULL) {
        httpd_stop(s_server);
        s_server = NULL;
    }
}
