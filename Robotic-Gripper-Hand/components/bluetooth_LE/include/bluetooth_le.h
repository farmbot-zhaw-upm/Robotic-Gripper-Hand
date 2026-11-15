#pragma once
/*
 * bluetooth_le - Bluetooth Low Energy con NimBLE.
 * Anuncia el dispositivo, acepta una conexión y vuelve a anunciarse
 * automáticamente cuando el cliente se desconecta.
 */
#include <stdbool.h>
#include "esp_err.h"

/* Inicializa NVS (si hace falta), el stack NimBLE y lanza la tarea del host. */
esp_err_t ble_init(void);

/* true si hay un cliente BLE conectado ahora mismo. */
bool ble_is_connected(void);
