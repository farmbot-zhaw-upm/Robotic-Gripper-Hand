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
#include "arm.h"
#include "uart.h"
#include "protocol.h"
#include "telemetry.h"
#include "bluetooth_le.h"


/* Modulos reutilizados del hito anterior (NO incluidos en este zip) */
#include <my_ota.h>
#include "mqtt.h"

static const char *TAG = "MAIN";
arm_pose_t my_pose = POSE_STANDARD;

#define DISPLAY_LEVELS 10   /* el LDR se normaliza a 0..9 */

/* ---------------------------------------------------------------------- */
/* Prueba del servo: barrido entre los dos extremos                        */
/* ---------------------------------------------------------------------- */
#if CONFIG_APP_MODE_TEST_SERVO
static void test_servo(void)
{
    // La variable se declara de forma local para evitar advertencias globales
    arm_pose_t my_pose = POSE_STANDARD; 

    servo_init(GRIPPER_JOINT,  PIN_SERVO_GRIPPER);
    servo_init(ELBOW_JOINT,    PIN_SERVO_ELBOW);
    servo_init(SHOULDER_JOINT, PIN_SERVO_SHOULDER);
    servo_init(BASE_JOINT, PIN_SERVO_BASE);
    servo_init(ROTATION_WRIST_JOINT, PIN_SERVO_ROTATION);
    servo_init(WRIST_JOINT, PIN_SERVO_WRIST);

    while (1) 
    {
        // Posición 1: Extremo A (por ejemplo, 90 grados)
        servo_set_angle(GRIPPER_JOINT, 80, 1000);
        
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
    ota_start();
#endif

    while (1) {
        int raw = 0;
        if (adc_sensor_read_raw(ADC1_CH_LDR, &raw) == ESP_OK) {
            int level = adc_sensor_normalize(raw, DISPLAY_LEVELS);
            ESP_LOGI(TAG, "Sensor -> raw: %d | normalized: %d", raw, level);

            seven_seg_show(level);
            oled_view_show_level("LDR", level, DISPLAY_LEVELS - 1);
#if CONFIG_APP_MODE_FULL
            mqtt_publish_json("light", raw);
#endif
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
#endif

/* ---------------------------------------------------------------------- */
/* Prueba de Bluetooth LE: GAP + comandos GATT -> cola del brazo           */
/* Guía de prueba (nRF Connect + multímetro): components/bluetooth_LE/TEST_BLE.md */
/* ---------------------------------------------------------------------- */
#if CONFIG_APP_MODE_TEST_BLE
static void test_ble(void)
{
    uart_init();                        // salida del JSON de estado
    ESP_ERROR_CHECK(telemetry_init());  // antes que arm: arm_task informa nada más arrancar
    ESP_ERROR_CHECK(arm_init());   // crea la cola y arm_task ANTES de que lleguen comandos
    ESP_ERROR_CHECK(protocol_init());   // registra cmd_to_arm en el BLE antes de que lleguen comandos
    ESP_ERROR_CHECK(ble_init());

    // arm_task consume la cola y mueve el brazo; aquí solo se informa de la conexión
    while (1) {
        ESP_LOGI(TAG, "BLE %s", ble_is_connected() ? "connected" : "advertising...");
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
#endif
#if CONFIG_ADC_SENSOR
static void test_sensor (){
    uart_init();
    ESP_ERROR_CHECK(telemetry_init());  // gripped() informa a telemetry
    adc_sensor_init(ADC1_CH_LDR);
    while(1){
        gripped(ADC1_CH_LDR);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    

}

#endif

/* ---------------------------------------------------------------------- */
/* Prueba de integración: todo lo que hemos ido tocando a la vez           */
/*   UART / BLE -> protocol -> cola del brazo -> arm_task -> telemetry      */
/*   El sensor de la pinza lo lee arm (gripper_movement), no main           */
/* ---------------------------------------------------------------------- */
/* Con APP_MODE_TEST_INTEGRATION_MQTT, además: Wi-Fi + MQTT -> panel ThingsBoard */
/* Con APP_MODE_INTEGRATION_OTA, además: OTA desde ThingsBoard (el proyecto entero) */
#if CONFIG_APP_MODE_TEST_INTEGRATION || CONFIG_APP_MODE_TEST_INTEGRATION_MQTT || CONFIG_APP_MODE_INTEGRATION_OTA
#define INTEGRATION_LOG_PERIOD_MS 500

static void test_integration(void)
{
#if CONFIG_APP_MODE_TEST_INTEGRATION_MQTT || CONFIG_APP_MODE_INTEGRATION_OTA
    // MQTT necesita Wi-Fi. Si no conecta, portal para configurarla; el resto sigue funcionando sin panel
    wifi_manager_init();
    if (wifi_manager_connect_saved())
    {
#if CONFIG_APP_MODE_INTEGRATION_OTA
        // Crear el cliente sin conectar y registrar la OTA ANTES de arrancarlo:
        // si conecta antes, la OTA se pierde MQTT_EVENT_CONNECTED (versión + suscripciones)
        mqtt_app_init();
        ota_start();
#endif
        mqtt_app_start();                           // telemetry publica en cuanto MQTT conecte
    }
    else
    {
        ESP_LOGW(TAG, "No saved WiFi network: starting config portal (%s)", WIFI_AP_SSID);
        wifi_manager_start_ap();                    // red abierta para el móvil
        wifi_portal_start();                        // al guardar la red reinicia y ya entra por el if
    }
#endif

    uart_init();                                    // entrada (protocol) y salida (telemetry)
    ESP_ERROR_CHECK(telemetry_init());              // antes que arm y sensor: los dos informan nada más arrancar
    ESP_ERROR_CHECK(adc_sensor_init(ADC1_CH_LDR));  // lo usa arm al cerrar la pinza
    ESP_ERROR_CHECK(arm_init());                    // cola + arm_task antes de que lleguen comandos
    ESP_ERROR_CHECK(protocol_init());               // registra cmd_to_arm en el BLE: antes de ble_init
    ESP_ERROR_CHECK(ble_init());

    bool last_connected = !ble_is_connected();     // distinto a propósito: fuerza el primer log

    // Las tareas hacen el trabajo; aquí solo se informa de la conexión BLE
    while (1)
    {
        bool connected = ble_is_connected();
        if (connected != last_connected)
        {
            last_connected = connected;
            ESP_LOGI(TAG, "BLE %s", connected ? "connected" : "advertising...");
        }

        vTaskDelay(pdMS_TO_TICKS(INTEGRATION_LOG_PERIOD_MS));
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

#elif CONFIG_APP_MODE_TEST_UART
    uart_init();                        // entrada (protocol) y salida (telemetry)
    ESP_ERROR_CHECK(telemetry_init());  // antes que arm: arm_task informa nada más arrancar
    ESP_ERROR_CHECK(arm_init());
    ESP_ERROR_CHECK(protocol_init());   // arranca protocol_task y vuelve

#elif CONFIG_APP_MODE_TEST_ALGORITHM
    uart_init();
    ESP_ERROR_CHECK(telemetry_init());
    ESP_ERROR_CHECK(arm_init());
    arm_set_coordinates(50, 50, 50);
    vTaskDelay(pdMS_TO_TICKS(3000));
    arm_set_coordinates(-50, -50, 50);
    vTaskDelay(pdMS_TO_TICKS(3000));
    
#elif CONFIG_APP_MODE_TEST_BLE
    test_ble();

#elif CONFIG_ADC_SENSOR
    test_sensor();

#elif CONFIG_APP_MODE_TEST_INTEGRATION || CONFIG_APP_MODE_TEST_INTEGRATION_MQTT || CONFIG_APP_MODE_INTEGRATION_OTA
    test_integration();

#else /* APP_MODE_FULL */
    wifi_manager_init();

    if (wifi_manager_connect_saved()) {
        ESP_LOGI(TAG, "Connected in STA mode. Starting monitoring...");
        if (power_mgmt_start() != ESP_OK) {
            ESP_LOGW(TAG, "Power saving not available (CONFIG_PM_ENABLE?)");
        }

        if (ble_init() != ESP_OK) {
            ESP_LOGW(TAG, "Bluetooth LE not available");
        }

        /* TODO brazo: aqui se inicializara servo_pwm y el control remoto

         * (BT / UART / MQTT). Ojo con PIN_SERVO_BASE, ver board_pins.h */

        //sensor_loop();   /* no vuelve */
    } else {
        ESP_LOGI(TAG, "No valid connection. Starting AP mode...");
        //wifi_manager_start_ap();
        wifi_portal_start();
    }
#endif
}
