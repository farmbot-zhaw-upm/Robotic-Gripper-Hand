/*
 * main.c - Orquesta los modulos. Aqui no hay logica de bajo nivel:
 * cada cosa vive en su componente dentro de components/.
 *
 * El modo de arranque se elige en: idf.py menuconfig
 *   -> "Proyecto brazo robotico" -> "Modo de arranque"
 */
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "sdkconfig.h"

// Component includes
#include "board_pins.h"
#include "wifi_manager.h"
#include "wifi_portal.h"
#include "power_mgmt.h"
#include "adc_sensor.h"
#include "seven_seg.h"
#include "oled_view.h"
#include "servo_pwm.h"

/* Modulos reutilizados del hito anterior (NO incluidos en este zip) */
#include <my_ota.h>
#include "mqtt.h"

static const char *TAG = "MAIN";

#define NIVELES_REPRESENTACION 10   /* el LDR se normaliza a 0..9 */

/* ---------------------------------------------------------------------- */
/* Prueba del servo: barrido entre los dos extremos                        */
/* ---------------------------------------------------------------------- */
#if CONFIG_APP_MODE_TEST_SERVO
static void test_servo(void)
{
    servo_t brazo;
    ESP_ERROR_CHECK(servo_init(&brazo, PIN_SERVO_BASE));
    ESP_LOGI(TAG, "Servo configurado en GPIO %d", PIN_SERVO_BASE);

    while (1) {
        servo_set_angle(&brazo, SERVO_ANGLE_MIN_DEG, 3000);
        ESP_LOGI(TAG, "-> %d grados", SERVO_ANGLE_MIN_DEG);
        vTaskDelay(pdMS_TO_TICKS(5000));

        servo_set_angle(&brazo, SERVO_ANGLE_MAX_DEG, 3000);
        ESP_LOGI(TAG, "-> %d grados", SERVO_ANGLE_MAX_DEG);
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
#endif

/* ---------------------------------------------------------------------- */
/* Bucle de sensores: LDR -> 7 segmentos + OLED (+ MQTT en modo completo)  */
/* ---------------------------------------------------------------------- */
#if CONFIG_APP_MODE_FULL || CONFIG_APP_MODE_TEST_SENSORS
static void sensor_loop(void)
{
    ESP_ERROR_CHECK(seven_seg_init());
    ESP_ERROR_CHECK(adc_sensor_init(ADC1_CH_LDR));
    oled_view_init();

#if CONFIG_APP_MODE_FULL
    mqtt_app_start();
    ota_iniciar();
#endif

    while (1) {
        int bruto = 0;
        if (adc_sensor_read_raw(ADC1_CH_LDR, &bruto) == ESP_OK) {
            int nivel = adc_sensor_normalize(bruto, NIVELES_REPRESENTACION);
            ESP_LOGI(TAG, "Sensor -> bruto: %d | normalizado: %d", bruto, nivel);

            seven_seg_show(nivel);
            oled_view_show_level("Luz", nivel, NIVELES_REPRESENTACION - 1);
#if CONFIG_APP_MODE_FULL
            publicar_datos_JSON("luz", bruto);
#endif
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
#endif

/* ---------------------------------------------------------------------- */
/* app_main                                                                */
/* ---------------------------------------------------------------------- */
void app_main(void)
{
#if CONFIG_APP_MODE_TEST_SERVO
    test_servo();

#elif CONFIG_APP_MODE_TEST_SENSORS
    sensor_loop();

#elif CONFIG_APP_MODE_TEST_PORTAL
    wifi_manager_init();
    wifi_manager_start_ap();
    wifi_portal_start();

#else /* APP_MODE_FULL */
    wifi_manager_init();

    if (wifi_manager_connect_saved()) {
        ESP_LOGI(TAG, "Conectado en modo STA. Iniciando monitorizacion...");
        if (power_mgmt_start() != ESP_OK) {
            ESP_LOGW(TAG, "Ahorro de energia no disponible (CONFIG_PM_ENABLE?)");
        }

        /* TODO brazo: aqui se inicializara servo_pwm y el control remoto
         * (BT / UART / MQTT). Ojo con PIN_SERVO_BASE, ver board_pins.h */

        sensor_loop();   /* no vuelve */
    } else {
        ESP_LOGI(TAG, "No hay conexion valida. Arrancando modo AP...");
        wifi_manager_start_ap();
        wifi_portal_start();
    }
#endif
}
