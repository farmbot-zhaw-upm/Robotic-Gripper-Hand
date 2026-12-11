#include <stddef.h>
#include <stdbool.h>
#include "uart.h"
#include "arm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "json_format.h"
#include "telemetry.h"
#include "bluetooth_le.h"   /* ble_set_rx_callback */

static const char *TAG = "protocol";

#define UART_WAITING_TIME 100
#define UART_BUFFER_SIZE 256
#define PROTOCOL_TASK_PRIORITY 5

static esp_err_t cmd_to_arm(const uint8_t *data, int len);   // definida más abajo

static void protocol_task(void *arg)
{
    uint8_t buf[UART_BUFFER_SIZE];

    while(1)
    {
        int len = uart_receive(buf, sizeof(buf), UART_WAITING_TIME);
        if (len > 0)
            cmd_to_arm(buf, len);
    }
}

static esp_err_t parse_JSON (const uint8_t *data, int len, arm_cmd_t *cmd, bool *has_cmd)
{
    json_input_t in;

    esp_err_t err = json_format_parse((const char *)data, (size_t)len, &in);
    if (err != ESP_OK)
        return err;

    if (in.has_battery)
    {
        ESP_LOGI(TAG, "rover battery %d", in.battery);
        telemetry_report_battery((uint8_t)in.battery);
    }

    *has_cmd = in.has_coords;   // un JSON puede traer solo la batería
    if (in.has_coords)
    {
        ESP_LOGI(TAG, "coordinates x=%d y=%d z=%d", in.x, in.y, in.z);
        *cmd = (arm_cmd_t)
        {
            .type   = CMD_COORDS,
            .coords = { .x = in.x, .y = in.y, .z = in.z },
        };
    }

    return ESP_OK;
}


static esp_err_t parse_binary (const uint8_t *data, int len, arm_cmd_t *cmd)
{
    if (len != CMD_BYTES_LENGTH)
        return ESP_ERR_INVALID_SIZE;

    *cmd = (arm_cmd_t)
    {
        .type = CMD_POSE,
        .pose = {
            .gripper  = data[0],
            .rotation = data[1],
            .wrist    = data[2],
            .elbow    = data[3],
            .shoulder = data[4],
            .base     = data[5],
            .flags    = data[6],
        },
    };

    return ESP_OK;
}


static esp_err_t cmd_to_arm(const uint8_t *data, int len)
{
    if(len <= 0)
        return ESP_ERR_INVALID_ARG;

    arm_cmd_t cmd;
    bool has_cmd = false;
    esp_err_t err;

    if(data[0] == '{') // es un JSON
        err = parse_JSON(data, len, &cmd, &has_cmd);
    else
    {
        err = parse_binary(data, len, &cmd);
        has_cmd = true;
    }

    if (err != ESP_OK || !has_cmd)
        return err;

    return arm_submit(&cmd);
}



esp_err_t protocol_init(void)
{
    // El BLE llamará a cmd_to_arm por puntero: sigue siendo static y bluetooth_LE no incluye protocol.h
    ble_set_rx_callback(cmd_to_arm);

    if(xTaskCreate(protocol_task, "protocol_task", 4096, NULL, PROTOCOL_TASK_PRIORITY, NULL) != pdPASS) //4096 hasta medirlo con uxTaskGetStackHighWaterMark
        return ESP_FAIL;

    return ESP_OK;
}
