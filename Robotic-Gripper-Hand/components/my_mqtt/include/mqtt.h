#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

/*
 * Nombres propios (mqtt_*) y no telemetry_pose_t / app_info_t: esos ya existen en
 * telemetry.h, y telemetry.c incluye los dos .h. telemetry convierte de uno a otro,
 * igual que con ble_status_t.
 */

/** Ángulos COMANDADOS de cada servo (0..180). Los servos no dan realimentación. */
typedef struct { uint8_t gripper, rotation, wrist, elbow, shoulder, base; } mqtt_arm_pose_t;

/** Foto del estado que se manda al panel de ThingsBoard. */
typedef struct
{
    mqtt_arm_pose_t arm;
    bool picked;        // la pinza tiene el objeto
    uint8_t battery;    // % de batería (0..100)
} mqtt_app_info_t;


/**
 * Crea el cliente MQTT y registra su handler, sin conectar.
 * Sirve para que otro módulo (ota_start) registre su handler ANTES de que
 * llegue MQTT_EVENT_CONNECTED. Llamarla dos veces no hace nada.
 */
void mqtt_app_init(void);

/**
 * Arranca el cliente MQTT hacia ThingsBoard (lo crea si no se llamó a
 * mqtt_app_init). Requisito: el WiFi ya debe estar inicializado (NVS, netif
 * y event loop creados por el reto 3). Llamar una sola vez.
 */
void mqtt_app_start(void);

/**
 * Publica {"clave": valor} en la telemetría de ThingsBoard.
 * No hace nada si el cliente MQTT aún no está creado.
 */
void mqtt_publish_json(const char *key, int value);

/**
 * Publica todo el estado en un único mensaje de telemetría:
 * {"gripper":..,"rotation":..,"wrist":..,"elbow":..,"shoulder":..,"base":..,
 *  "picked":true|false,"battery":..}
 * Claves planas: en ThingsBoard cada una es una serie temporal y el panel
 * las lee con estos nombres exactos.
 * Devuelve ESP_ERR_INVALID_STATE si MQTT no está conectado, ESP_ERR_NO_MEM
 * si falla cJSON y ESP_FAIL si falla la publicación.
 */
esp_err_t mqtt_publish_app_info(const mqtt_app_info_t *info);
