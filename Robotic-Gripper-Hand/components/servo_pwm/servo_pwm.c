#include <stddef.h>
#include <stdbool.h>
#include "esp_log.h"
#include "driver/ledc.h"
#include "servo_pwm.h"

static const char *TAG = "SERVO";

/* Anchura del pulso para los extremos del recorrido (valores de TU motor) */
#define PULSE_AT_MIN_DEG_US  500U    /* tiempo a 1 para el angulo minimo */
#define PULSE_AT_MAX_DEG_US  2500U   /* tiempo a 1 para el angulo maximo */ //Según lo hablado, debería de ser hasta 2ms o 2000us. Lo he cambiado de 2500 a 2000 pero lo dejo indicado por si acaso.

/* Parametros de la señal PWM */
#define SERVO_FREQ_HZ        50
#define SERVO_PERIOD_US      20000U
#define SERVO_DUTY_BITS      14
#define SERVO_DUTY_COUNTS    (1UL << SERVO_DUTY_BITS)   /* 2^resolucion */


static bool s_driver_ready = false;   /* timer + fade se configuran una sola vez */
static int s_gpio_map[TOTAL_JOINTS];

static uint32_t degrees_to_duty(int degrees)
{
    float fraction = ((float)degrees - SERVO_ANGLE_MIN_DEG) /
                     (SERVO_ANGLE_MAX_DEG - SERVO_ANGLE_MIN_DEG);

    float pulse_us = PULSE_AT_MIN_DEG_US +
                     fraction * (PULSE_AT_MAX_DEG_US - PULSE_AT_MIN_DEG_US);

    return (uint32_t)(pulse_us * SERVO_DUTY_COUNTS / SERVO_PERIOD_US);
}

static esp_err_t driver_setup(void)
{
    ledc_timer_config_t timer = 
    {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_14_BIT,
        .timer_num       = LEDC_TIMER_0,
        .freq_hz         = SERVO_FREQ_HZ,
        .clk_cfg         = LEDC_AUTO_CLK
    };
    esp_err_t err = ledc_timer_config(&timer);
    if (err != ESP_OK) 
    {
        return err;
    }

    /* INVALID_STATE = el servicio de fade ya estaba instalado (otro modulo): no es un error */
    err = ledc_fade_func_install(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) 
    {
        return err;
    }

    s_driver_ready = true;
    return ESP_OK;
}

esp_err_t servo_init(servo_joint_t joint, int gpio)
{
    
    if ((joint < 0) || (joint >= TOTAL_JOINTS))
        return ESP_ERR_INVALID_ARG;

    if (!s_driver_ready) 
    {
        esp_err_t err = driver_setup();
        if (err != ESP_OK) 
        {
            return err;
        }
    }

    ledc_channel_config_t channel = 
    {
        .gpio_num   = gpio,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = (ledc_channel_t)joint,
        .intr_type  = LEDC_INTR_DISABLE,
        .timer_sel  = LEDC_TIMER_0,
        .duty       = 0,
        .hpoint     = 0
    };
    esp_err_t err = ledc_channel_config(&channel);
    if (err != ESP_OK) 
    {
        return err;
    }

    s_gpio_map[joint] = gpio;
    ESP_LOGI(TAG, "Servo on GPIO %d, LEDC channel %d", gpio, (int)joint);
    return ESP_OK;
}

esp_err_t servo_set_angle(servo_joint_t joint, int degrees, uint32_t fade_ms)
{   
    if ((joint < 0) || (joint >= TOTAL_JOINTS))
        return ESP_ERR_INVALID_ARG;
    
    uint32_t duty = degrees_to_duty(degrees);
    ledc_channel_t ch = (ledc_channel_t)joint;

    if (fade_ms == 0) 
    {
        esp_err_t err = ledc_set_duty(LEDC_LOW_SPEED_MODE, ch, duty);
        if (err != ESP_OK) 
        {
            return err;
        }
        return ledc_update_duty(LEDC_LOW_SPEED_MODE, ch);
    }

    esp_err_t err = ledc_set_fade_with_time(LEDC_LOW_SPEED_MODE, ch, duty, fade_ms);
    if (err != ESP_OK) 
    {
        return err;
    }
    return ledc_fade_start(LEDC_LOW_SPEED_MODE, ch, LEDC_FADE_NO_WAIT);
}

/**
 * vg
 */
esp_err_t servo_set_pose(arm_pose_t *pose, uint32_t fade_ms)
{
    if (pose == NULL)
        return ESP_ERR_INVALID_ARG;

    servo_set_angle(SHOULDER_JOINT, pose->shoulder_angle, fade_ms);
    servo_set_angle(ELBOW_JOINT, pose->elbow_angle, fade_ms);
    servo_set_angle(GRIPPER_JOINT, pose->gripper_angle, fade_ms);

    return ESP_OK;

}