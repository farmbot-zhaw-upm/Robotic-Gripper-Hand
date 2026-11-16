#pragma once
/*
 * arm - Control del brazo completo (poses de varias articulaciones).
 * Se apoya en servo_pwm, que mueve un servo individual.
 */
#include <stdint.h>
#include "esp_err.h"

typedef struct
{
    int gripper_angle;
    int rotation_angle;
    int wrist_angle;
    int elbow_angle;
    int shoulder_angle;
    int base_angle;
} arm_pose_t;

// Definición de poses para la prueba del brazo
#define POSE_STANDARD (arm_pose_t){ .gripper_angle = 0, .rotation_angle = 0, .wrist_angle = 0, \
                                    .elbow_angle = 0, .shoulder_angle = 0, .base_angle = 0 }

/** Mueve el brazo a la pose indicada en 'fade_ms' milisegundos. */
esp_err_t arm_set_pose(arm_pose_t *pose, uint32_t fade_ms);
