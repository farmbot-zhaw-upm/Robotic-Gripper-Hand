#pragma once
/*
 * wifi_portal - Servidor web (esp_http_server) para elegir red y contrasena.
 * GET  /         -> formulario con las redes escaneadas
 * POST /guardar  -> guarda en NVS y reinicia el ESP32
 */
#include "esp_err.h"

esp_err_t wifi_portal_start(void);
void      wifi_portal_stop(void);
