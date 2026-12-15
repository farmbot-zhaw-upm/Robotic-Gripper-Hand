#pragma once
/*
 * arm - Control del brazo completo (poses de varias articulaciones).
 * Se apoya en servo_pwm, que mueve un servo individual.
 */
#include <stdint.h>
#include "esp_err.h"

#define MAX_QUEUE_LENGTH 10
#define CMD_BYTES_LENGTH 7

typedef struct
{
    uint8_t gripper_angle;
    uint8_t rotation_angle;
    uint8_t wrist_angle;
    uint8_t elbow_angle;
    uint8_t shoulder_angle;
    uint8_t base_angle;
} arm_pose_t;

/*
 * Lo que va a almacenar la cola. Orden de los bytes en la trama (7 bytes):
 *   [0] gripper (menos significativo), [1] rotation, [2] wrist,
 *   [3] elbow, [4] shoulder, [5] base, [6] flags (más significativo)
 */
typedef enum { CMD_POSE, CMD_COORDS, CMD_GRIPPER } arm_cmd_type_t;


typedef struct
{
    arm_cmd_type_t type;
    union
    {
        struct { uint8_t gripper, rotation, wrist, elbow, shoulder, base, flags; } pose;  // CMD_POSE
        struct { int16_t x, y, z; } coords;                                              // CMD_COORDS (mm)
        uint8_t gripper;                                                                 // CMD_GRIPPER (grados 0..180)
    };
} arm_cmd_t;


// Definición de poses para la prueba del brazo
#define POSE_STANDARD (arm_pose_t){ .gripper_angle = 0, .rotation_angle = 0, .wrist_angle = 0, \
                                    .elbow_angle = 0, .shoulder_angle = 0, .base_angle = 0 }


esp_err_t arm_init(void);

/** Mueve el brazo a la pose indicada en 'fade_ms' milisegundos. */
esp_err_t arm_set_pose(arm_pose_t *pose, uint32_t fade_ms);

/** Mueve solo la pinza (grados 0..180) con gripper_movement: al cerrar se para al detectar el objeto. fade_ms no se usa. */
esp_err_t arm_set_gripper(uint8_t angle, uint32_t fade_ms);

/** Cinemática inversa (FABRIK): lleva la punta de la pinza a (x, y, z) en mm,
 *  origen en el eje del hombro. ESP_ERR_INVALID_ARG si no es alcanzable. */
esp_err_t arm_set_coordinates(float x, float y, float z);

esp_err_t arm_submit (const arm_cmd_t *cmd);

// Provisional: procesa un comando de la cola. Esto lo hará una tarea próximamente.
//esp_err_t arm_process_next(void);
