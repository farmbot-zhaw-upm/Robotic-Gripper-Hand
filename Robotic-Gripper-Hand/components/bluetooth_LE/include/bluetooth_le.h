#pragma once
/*
 * bluetooth_le - Bluetooth Low Energy con NimBLE.
 * Anuncia el dispositivo, acepta una conexión y vuelve a anunciarse
 * automáticamente cuando el cliente se desconecta.
 */
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* Quién trata las tramas de 7 bytes que llegan por BLE. Lo registra protocol
 * (cmd_to_arm), así bluetooth_LE no depende de protocol. */
typedef esp_err_t (*ble_rx_cb_t)(const uint8_t *data, int len);

/* Registra el callback de recepción. Llamarlo antes de ble_init(). */
void ble_set_rx_callback(ble_rx_cb_t cb);

/* Inicializa NVS (si hace falta), el stack NimBLE y lanza la tarea del host. */
esp_err_t ble_init(void);

/* true si hay un cliente BLE conectado ahora mismo. */
bool ble_is_connected(void);
