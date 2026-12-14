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

/* Estado del brazo visto por BLE (mismos estados que telemetry) */
typedef enum {
    BLE_ARM_IDLE = 0,
    BLE_ARM_BUSY,
    BLE_ARM_DONE,
    BLE_ARM_ERROR,
} ble_arm_state_t;

/* Última pose conocida del brazo (grados 0..180) */
typedef struct {
    uint8_t gripper;
    uint8_t rotation;
    uint8_t wrist;
    uint8_t elbow;
    uint8_t shoulder;
    uint8_t base;
} ble_arm_pose_t;

/* Foto completa del estado que telemetría entrega a BLE */
typedef struct {
    ble_arm_state_t state;   /* IDLE, BUSY, DONE o ERROR */
    bool moving;             /* true cuando el brazo está en movimiento (BUSY) */
    bool pose_valid;         /* false hasta recibir la primera pose conocida */
    ble_arm_pose_t pose;     /* última pose transmitida/alcanzada */
    uint8_t battery;         /* batería recibida (0..100) */
    bool picked;             /* true si la pinza detecta objeto */
} ble_status_t;

/* Actualiza la copia interna de estado (thread-safe; se puede llamar antes de ble_init). */
esp_err_t ble_update_status(const ble_status_t *status);

/* Lee una copia coherente del último estado guardado (thread-safe). */
esp_err_t ble_get_status(ble_status_t *out);

/* Inicializa NVS (si hace falta), el stack NimBLE y lanza la tarea del host. */
esp_err_t ble_init(void);

/* true si hay un cliente BLE conectado ahora mismo. */
bool ble_is_connected(void);
