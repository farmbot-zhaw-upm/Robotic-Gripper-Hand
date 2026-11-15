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
#include "uart.h"
#include "bluetooth_le.h"

/* Modulos reutilizados del hito anterior (NO incluidos en este zip) */
#include <my_ota.h>
#include "mqtt.h"

static const char *TAG = "MAIN";
arm_pose_t mi_pose = POSE_STANDARD;

#define NIVELES_REPRESENTACION 10   /* el LDR se normaliza a 0..9 */

/* ---------------------------------------------------------------------- */
/* Prueba del servo: barrido entre los dos extremos                        */
/* ---------------------------------------------------------------------- */
#if CONFIG_APP_MODE_TEST_SERVO
static void test_servo(void)
{
    // La variable se declara de forma local para evitar advertencias globales
    arm_pose_t mi_pose = POSE_STANDARD; 

    servo_init(GRIPPER_JOINT,  PIN_SERVO_GRIPPER);
    servo_init(ELBOW_JOINT,    PIN_SERVO_ELBOW);
    servo_init(SHOULDER_JOINT, PIN_SERVO_SHOULDER);

    while (1) 
    {
        // Posición 1: Extremo A (por ejemplo, 90 grados)
        mi_pose = POSE_STANDARD;
        ESP_LOGI("MOTOMAMI", "set angle 0");
        servo_set_pose(&mi_pose, 1000);
        

        // Posición 2: Extremo B (vuelve a 0 grados usando la macro original)
        //mi_pose = POSE_STANDARD;
        mi_pose.gripper_angle = 180;
        mi_pose.elbow_angle = 180;
        mi_pose.shoulder_angle = 180;
        ESP_LOGI("MOTOMAMI", "set angle 180"); 
        servo_set_pose(&mi_pose, 1000);
        vTaskDelay(pdMS_TO_TICKS(3000)); // Espera a que llegue y repose

        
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
/* Prueba de Bluetooth LE: solo GAP (anunciarse y aceptar conexiones)      */
/* ---------------------------------------------------------------------- */
#if CONFIG_APP_MODE_TEST_BLE
static void test_ble(void)
{
    ESP_ERROR_CHECK(ble_init());

    while (1) {
        ESP_LOGI(TAG, "BLE %s", ble_is_connected() ? "conectado" : "anunciando...");
        vTaskDelay(pdMS_TO_TICKS(2000));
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

#elif CONFIG_APP_MODE_TEST_BLE
    test_ble();

#else /* APP_MODE_FULL */
    wifi_manager_init();

    if (wifi_manager_connect_saved()) {
        ESP_LOGI(TAG, "Conectado en modo STA. Iniciando monitorizacion...");
        if (power_mgmt_start() != ESP_OK) {
            ESP_LOGW(TAG, "Ahorro de energia no disponible (CONFIG_PM_ENABLE?)");
        }

        if (ble_init() != ESP_OK) {
            ESP_LOGW(TAG, "Bluetooth LE no disponible");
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
