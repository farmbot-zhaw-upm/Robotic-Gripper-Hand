#pragma once
/*
 * nimble_gatt - Servicio GATT propio del brazo.
 * Normalmente no hace falta llamarlo desde fuera: ble_init() ya lo registra.
 */

/* Registra la tabla de servicios GATT en NimBLE. Llamar tras nimble_port_init()
 * y antes de arrancar la tarea del host. Devuelve 0 si todo va bien. */
int gatt_svc_init(void);
