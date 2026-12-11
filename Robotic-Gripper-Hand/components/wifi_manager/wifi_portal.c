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
static void url_decode(char *text)
{
    char *src = text;
    char *dst = text;
    while (*src) {
        if (*src == '%' && isxdigit((unsigned char)src[1]) &&
            isxdigit((unsigned char)src[2])) {
            char hex[3] = { src[1], src[2], '\0' };
            *dst++ = (char)strtol(hex, NULL, 16);
            src += 3;
        } else if (*src == '+') {
            *dst++ = ' ';
            src++;
        } else {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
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
    ESP_LOGI(TAG, "Scan completed. %d networks found.", ap_count);

    /* 2. Pagina a trozos (chunks) para no saturar la RAM */
    /* Trozo A: cabecera y apertura del formulario */
    const char *header =
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\"></head><body>"
        "<h1>Configure ESP32</h1><form action=\"/save\" method=\"POST\">"
        "<label>1. Choose your Wi-Fi network:</label><br><select name=\"ssid\">";
    httpd_resp_send_chunk(req, header, HTTPD_RESP_USE_STRLEN);

    /* Trozo B: cada red como <option>, reciclando un buffer pequeno */
    for (int i = 0; i < ap_count; i++) {
        char option[160];
        snprintf(option, sizeof(option),
                 "<option value=\"%s\">%s (Signal: %d)</option>",
                 (const char *)ap_info[i].ssid, (const char *)ap_info[i].ssid, ap_info[i].rssi);
        httpd_resp_send_chunk(req, option, HTTPD_RESP_USE_STRLEN);
    }

    /* Trozo C: campo contrasena y boton */
    const char *footer =
        "</select><br><br><label>2. Password:</label><br>"
        "<input type=\"password\" name=\"pass\"><br><br>"
        "<input type=\"submit\" value=\"Connect\"></form></body></html>";
    httpd_resp_send_chunk(req, footer, HTTPD_RESP_USE_STRLEN);

    /* Trozo D: vacio, avisa al navegador de que hemos terminado */
    httpd_resp_send_chunk(req, NULL, 0);

    /* Liberar la RAM del array de redes */
    free(ap_info);
    return ESP_OK;
}

/* POST /guardar : guarda la red en NVS y reinicia */
static esp_err_t save_post_handler(httpd_req_t *req)
{
    char received_data[128];
    /* truncamos si el cuerpo es mayor que el buffer */
    size_t recv_size = MIN(req->content_len, sizeof(received_data) - 1);

    int ret = httpd_req_recv(req, received_data, recv_size);
    if (ret <= 0) {
        if (ret == HTTPD_SOCK_ERR_TIMEOUT) {
            httpd_resp_send_408(req);
        }
        return ESP_FAIL;
    }

    received_data[ret] = '\0';
    char new_ssid[32] = {0};
    char new_pass[64] = {0};
    httpd_query_key_value(received_data, "ssid", new_ssid, sizeof(new_ssid));
    httpd_query_key_value(received_data, "pass", new_pass, sizeof(new_pass));
    url_decode(new_ssid);
    url_decode(new_pass);

    /* Guardar en NVS */
    nvs_handle_t wifi_nvs;
    if (nvs_open("WIFI", NVS_READWRITE, &wifi_nvs) == ESP_OK) {
        int32_t num_networks = 0;
        nvs_get_i32(wifi_nvs, "num_networks", &num_networks);

        char key_ssid[20];
        char key_pass[20];
        snprintf(key_ssid, sizeof(key_ssid), "ssid_%ld", (long)num_networks);
        snprintf(key_pass, sizeof(key_pass), "pass_%ld", (long)num_networks);

        nvs_set_str(wifi_nvs, key_ssid, new_ssid);
        nvs_set_str(wifi_nvs, key_pass, new_pass);
        nvs_set_i32(wifi_nvs, "num_networks", num_networks + 1);   /* una red mas */
        nvs_commit(wifi_nvs);
        nvs_close(wifi_nvs);

        ESP_LOGI(TAG, "Network saved successfully.");
    }

    /* Confirmacion al movil */
    const char *response =
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\"></head>"
        "<body><h1>Data saved</h1><p>The ESP32 is restarting to connect...</p></body></html>";
    httpd_resp_send(req, response, HTTPD_RESP_USE_STRLEN);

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
        ESP_LOGE(TAG, "Error starting the server!");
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
        .uri      = "/save",
        .method   = HTTP_POST,
        .handler  = save_post_handler,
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
