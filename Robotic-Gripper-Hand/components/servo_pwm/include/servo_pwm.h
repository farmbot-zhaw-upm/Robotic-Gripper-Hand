#pragma once
/*
 * servo_pwm - Control de servos por PWM (LEDC, 50 Hz, 16 bits).
 * Soporta varios servos (uno por articulacion): comparten el timer y cada
 * uno recibe un canal LEDC distinto de forma automatica.
 */
#include <stdint.h>
#include "esp_err.h"

#define SERVO_ANGLE_MIN_DEG   0
#define SERVO_ANGLE_MAX_DEG   225
// Lo mismo debería de poner aquí el número total de articulaciones


typedef enum 
{   
    GRIPPER_JOINT,  
    ELBOW_JOINT, 
    SHOULDER_JOINT
}servo_joint_t;

typedef struct 
{
    int gpio;
    int channel;     /* canal LEDC asignado por servo_init() */
    servo_joint_t joint;
} servo_t;

/** Configura el PWM en 'gpio' y rellena 'servo'. Se puede llamar una vez por servo. */
esp_err_t servo_init(servo_t *servo, int gpio);

/**
 * Mueve el servo a 'degrees' (0..SERVO_ANGLE_MAX_DEG) en 'fade_ms' milisegundos.
 * No bloquea: devuelve en cuanto arranca el movimiento. fade_ms = 0 -> salto directo.
 */
esp_err_t servo_set_angle(const servo_t *servo, int degrees, uint32_t fade_ms);
