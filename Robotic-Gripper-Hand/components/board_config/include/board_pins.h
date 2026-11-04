#pragma once
/*
 * Mapa de pines del entrenador, TODO EN UN SITIO.
 * Antes de conectar algo nuevo, mirad aqui que el pin no este ya usado.
 */
#include "sdkconfig.h"

/* --- Salida 7 segmentos (bits hacia el decodificador del entrenador) --- */
#define PIN_7SEG_A  18   /* LSB */
#define PIN_7SEG_B  19
#define PIN_7SEG_C  25
#define PIN_7SEG_D  26   /* MSB */

/* --- Servo base del brazo (PWM) --- */
/* !!! CONFLICTO: en el codigo original el servo usaba GPIO 18, el mismo que
 * PIN_7SEG_A. Cuando uneis brazo + sensores, cambiad uno de los dos. */
#define PIN_SERVO_SHOULDER  35
#define PIN_SERVO_ELBOW 36
#define PIN_SERVO_GRIPPER 37

#if CONFIG_APP_MODE_FULL && \
    ((PIN_SERVO_BASE == PIN_7SEG_A) || (PIN_SERVO_BASE == PIN_7SEG_B) || \
     (PIN_SERVO_BASE == PIN_7SEG_C) || (PIN_SERVO_BASE == PIN_7SEG_D))
#warning "PIN_SERVO_BASE coincide con un pin del 7 segmentos: no uses servo y display a la vez"
#endif

/* --- LDR en ADC1 --- */
#define ADC1_CH_LDR  6   /* ADC1_CHANNEL_6 = GPIO34 en el ESP32 */

/* --- I2C de la pantalla OLED (vienen de menuconfig / Kconfig de la libreria SSD1306) --- */
#ifdef CONFIG_SDA_GPIO
#define PIN_I2C_SDA  CONFIG_SDA_GPIO
#else
#define PIN_I2C_SDA  21
#warning "CONFIG_SDA_GPIO no definido: usando GPIO21 para SDA. Revisa tu Kconfig/sdkconfig"
#endif

#ifdef CONFIG_SCL_GPIO
#define PIN_I2C_SCL  CONFIG_SCL_GPIO
#else
#define PIN_I2C_SCL  22
#warning "CONFIG_SCL_GPIO no definido: usando GPIO22 para SCL. Revisa tu Kconfig/sdkconfig"
#endif
