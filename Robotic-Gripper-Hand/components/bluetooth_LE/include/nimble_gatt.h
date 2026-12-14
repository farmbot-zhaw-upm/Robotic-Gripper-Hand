#pragma once
/*
 * nimble_gatt - Servicio GATT propio del brazo.
 * Normalmente no hace falta llamarlo desde fuera: ble_init() ya lo registra.
 */
#include <stdbool.h>
#include <stdint.h>

/* Registra la tabla de servicios GATT en NimBLE. Llamar tras nimble_port_init()
 * y antes de arrancar la tarea del host. Devuelve 0 si todo va bien. */
int gatt_svc_init(void);

/* Llamado desde nimble_gap.c en BLE_GAP_EVENT_SUBSCRIBE. Si el cliente se suscribe
 * a STATUS, guarda el estado de suscripción y envía una notificación inicial. */
void gatt_on_subscribe(uint16_t conn_handle, uint16_t attr_handle, bool notify_enabled);

/* Llamado desde nimble_gap.c en BLE_GAP_EVENT_DISCONNECT para limpiar conexión y suscripción. */
void gatt_on_disconnect(void);
