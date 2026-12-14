#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

typedef enum
{
    STATUS_DONE,
    STATUS_BUSY,
    STATUS_IDLE,
    STATUS_ERROR
} status_t;


typedef struct { uint8_t gripper, rotation, wrist, elbow, shoulder, base; } telemetry_pose_t;

typedef struct
{
    status_t status;         /* estado actual del brazo (IDLE, BUSY, DONE, ERROR) */
    bool pose_valid;         /* false hasta que arm reporte una pose conocida */
    telemetry_pose_t arm;
    bool picked;
    uint8_t  battery;

} app_info_t;


esp_err_t telemetry_init(void);

/* Desde arm. pose = NULL si no se conoce: se conserva la última */
esp_err_t telemetry_report_arm(status_t status, int error, const telemetry_pose_t *pose);


esp_err_t telemetry_report_battery(uint8_t battery);


esp_err_t telemetry_report_picked(bool picked);
