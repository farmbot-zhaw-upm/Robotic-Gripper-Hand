#pragma once
/*
 * wifi_manager - Conexion WiFi: STA con redes guardadas en NVS y modo AP de configuracion.
 * El portal web para añadir redes esta en wifi_portal.h.
 */
#include <stdbool.h>

#define WIFI_AP_SSID  "ESP32_Configuracion"

/** NVS + pila TCP/IP + event loop + driver WiFi. Llamar UNA sola vez al arrancar. */
void wifi_manager_init(void);

/** Prueba una a una las redes guardadas en NVS (namespace "WIFI"). true si alguna conecta. */
bool wifi_manager_connect_saved(void);

/** Intenta conectar a una red concreta (bloquea hasta conectar o agotar reintentos). */
bool wifi_manager_connect(const char *ssid, const char *password);

/** Arranca el AP abierto "ESP32_Configuracion" en modo AP+STA. */
void wifi_manager_start_ap(void);
