#pragma once
/*
 * servo_pwm - Control de servos por PWM (LEDC, 50 Hz, 16 bits).
 * Soporta varios servos (uno por articulacion): comparten el timer y cada
 * uno recibe un canal LEDC distinto de forma automatica.
 */
#include <stdint.h>
#include "esp_err.h"

#define SERVO_ANGLE_MIN_DEG   0
#define SERVO_ANGLE_MAX_DEG   180
#define TOTAL_JOINTS    6  //Creo que no vamos a necesitar más que 6

typedef enum 
{   
    GRIPPER_JOINT,
    ROTATION_WRIST_JOINT, 
    WRIST_JOINT,
    ELBOW_JOINT, 
    SHOULDER_JOINT,
    BASE_JOINT
} servo_joint_t;

typedef struct 
{
    int gpio;
    int channel;     /* canal LEDC asignado por servo_init() */
    servo_joint_t joint;
} servo_t;

typedef enum 
{
    GRIPPER_OPEN,
    GRIPPER_CLOSE
}gripper_pose;

/** Configura el PWM en 'gpio' y rellena 'servo'. Se puede llamar una vez por servo. */
esp_err_t servo_init(servo_joint_t joint, int gpio);

/**
 * Mueve el servo a 'degrees' (0..SERVO_ANGLE_MAX_DEG) en 'fade_ms' milisegundos.
 * No bloquea: devuelve en cuanto arranca el movimiento. fade_ms = 0 -> salto directo.
 */
esp_err_t servo_set_angle(servo_joint_t joint, float degrees, uint32_t fade_ms);

esp_err_t servo_controled_movement(servo_joint_t joint, float degrees, uint32_t fade_ms);

/** Ajusta 'degrees' a los límites físicos de cada articulación. */
float limit_range(servo_joint_t joint, float degrees);

/** Último ángulo mandado a la articulación (los servos no dan realimentación). */
float servo_get_angle(servo_joint_t joint);


