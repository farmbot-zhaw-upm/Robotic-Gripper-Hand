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


#define PIN_SERVO_GRIPPER 38
#define PIN_SERVO_ROTATION 37// Por definir todavía   
#define PIN_SERVO_WRIST 36
#define PIN_SERVO_ELBOW 35
#define PIN_SERVO_SHOULDER 45
#define PIN_SERVO_BASE 48

/*--- UART ---*/
#define PIN_TX 43
#define PIN_RX 44


#if CONFIG_APP_MODE_FULL && \
    ((PIN_SERVO_BASE == PIN_7SEG_A) || (PIN_SERVO_BASE == PIN_7SEG_B) || \
     (PIN_SERVO_BASE == PIN_7SEG_C) || (PIN_SERVO_BASE == PIN_7SEG_D))
#warning "PIN_SERVO_BASE matches a 7-segment pin: do not use the servo and the display at the same time"
#endif

/* --- LDR en ADC1 --- */
#define ADC1_CH_LDR  3   /* ADC1_CHANNEL_7 = GPIO4 en el ESP32  pagina 24 manual s3*/

/* --- I2C de la pantalla OLED (vienen de menuconfig / Kconfig de la libreria SSD1306) --- */
#ifdef CONFIG_SDA_GPIO
#define PIN_I2C_SDA  CONFIG_SDA_GPIO
#else
#define PIN_I2C_SDA  21
#warning "CONFIG_SDA_GPIO not defined: using GPIO21 for SDA. Check your Kconfig/sdkconfig"
#endif

#ifdef CONFIG_SCL_GPIO
#define PIN_I2C_SCL  CONFIG_SCL_GPIO
#else
#define PIN_I2C_SCL  22
#warning "CONFIG_SCL_GPIO not defined: using GPIO22 for SCL. Check your Kconfig/sdkconfig"
#endif
