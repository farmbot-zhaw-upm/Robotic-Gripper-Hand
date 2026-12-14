#include <stddef.h>
#include "telemetry.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "json_format.h"
#include "uart.h"
#include "bluetooth_le.h"
#include "esp_log.h"

#define TELEMETRY_QUEUE_LENGTH   10     // cambios pendientes de enviar
#define TELEMETRY_TASK_PRIORITY  4      // por debajo de arm_task (5): enviar no es urgente
#define TELEMETRY_TASK_STACK     4096   // hasta medirlo con uxTaskGetStackHighWaterMark

static const char *TAG = "telemetry";

/* Texto de cada estado para el JSON de la UART */
static const char *const status_str[] =
{
    [STATUS_DONE]  = "done",
    [STATUS_BUSY]  = "busy",
    [STATUS_IDLE]  = "idle",
    [STATUS_ERROR] = "error"
};

#define STATUS_COUNT (sizeof(status_str) / sizeof(status_str[0]))

/* Quién informa: dice qué parte de la unión es válida */
typedef enum { TLM_ARM, TLM_BATTERY, TLM_PICKED } telemetry_kind_t;


typedef struct
{
    telemetry_kind_t kind;
    union
    {
        struct
        {
            status_t status;
            int error;
            bool has_pose;              // false si arm no conoce la pose (coordenadas)
            telemetry_pose_t pose;
        } arm;                          // TLM_ARM
        uint8_t battery;                // TLM_BATTERY
        bool picked;                    // TLM_PICKED
    };
} telemetry_msg_t;

static QueueHandle_t telemetry_queue;

static app_info_t app_info = {
    .status = STATUS_IDLE,
    .pose_valid = false,
};




static void send_uart_status(status_t status, int error)
{
    char *json = json_format_build(status_str[status], error);
    if (json == NULL)
    {
        ESP_LOGW(TAG, "could not build the status JSON");
        return;
    }

    uart_send(json);
    uart_send("\n");
    json_format_free(json);
}


static ble_arm_state_t to_ble_arm_state(status_t status)
{
    switch (status)
    {
        case STATUS_BUSY:  return BLE_ARM_BUSY;
        case STATUS_DONE:  return BLE_ARM_DONE;
        case STATUS_ERROR: return BLE_ARM_ERROR;
        case STATUS_IDLE:
        default:           return BLE_ARM_IDLE;
    }
}

static void send_ble_app_info(const app_info_t *info)
{
    ble_status_t ble_st =
    {
        .state      = to_ble_arm_state(info->status),
        .moving     = (info->status == STATUS_BUSY),
        .pose_valid = info->pose_valid,
        .pose =
        {
            .gripper  = info->arm.gripper,
            .rotation = info->arm.rotation,
            .wrist    = info->arm.wrist,
            .elbow    = info->arm.elbow,
            .shoulder = info->arm.shoulder,
            .base     = info->arm.base,
        },
        .battery = info->battery,
        .picked  = info->picked,
    };

    esp_err_t err = ble_update_status(&ble_st);
    if (err != ESP_OK)
        ESP_LOGW(TAG, "could not update BLE status; err=%s", esp_err_to_name(err));
}

static void send_mqtt_app_info(const app_info_t *info)
{
    
}




static void telemetry_task(void *arg)
{
    telemetry_msg_t msg;

    while (1)
    {
        xQueueReceive(telemetry_queue, &msg, portMAX_DELAY);

        switch (msg.kind)
        {
            case TLM_ARM:
                send_uart_status(msg.arm.status, msg.arm.error);
                app_info.status = msg.arm.status;
                if (msg.arm.has_pose)
                {
                    app_info.arm = msg.arm.pose;
                    app_info.pose_valid = true;
                }
                send_ble_app_info(&app_info);
                send_mqtt_app_info(&app_info);
                break;

            case TLM_BATTERY:
                app_info.battery = msg.battery;
                send_ble_app_info(&app_info);
                send_mqtt_app_info(&app_info);
                break;

            case TLM_PICKED:
                app_info.picked = msg.picked;
                send_ble_app_info(&app_info);
                send_mqtt_app_info(&app_info);
                break;

            default:
                ESP_LOGW(TAG, "unknown message kind %d", (int)msg.kind);
                break;
        }

        ESP_LOGD(TAG, "Minimum free stack %u", uxTaskGetStackHighWaterMark(NULL));
    }
}


esp_err_t telemetry_init(void)
{
    telemetry_queue = xQueueCreate(TELEMETRY_QUEUE_LENGTH, sizeof(telemetry_msg_t));
    if (telemetry_queue == NULL)
        return ESP_ERR_NO_MEM;

    if (xTaskCreate(telemetry_task, "telemetry_task", TELEMETRY_TASK_STACK, NULL, TELEMETRY_TASK_PRIORITY, NULL) != pdPASS)
    {
        vQueueDelete(telemetry_queue);
        telemetry_queue = NULL;
        return ESP_FAIL;
    }

    return ESP_OK;
}

/* Las tres report_* acaban aquí: encolar sin esperar, para no frenar a quien informa */
static esp_err_t queue_msg(const telemetry_msg_t *msg)
{
    if (telemetry_queue == NULL)
        return ESP_ERR_INVALID_STATE;       // falta telemetry_init()

    if (xQueueSend(telemetry_queue, msg, 0) != pdTRUE)
        return ESP_ERR_NO_MEM;              // cola llena: el cambio se pierde

    return ESP_OK;
}

esp_err_t telemetry_report_arm(status_t status, int error, const telemetry_pose_t *pose)
{
    if ((size_t)status >= STATUS_COUNT)
        return ESP_ERR_INVALID_ARG;

    telemetry_msg_t msg =
    {
        .kind = TLM_ARM,
        .arm  = { .status = status, .error = error, .has_pose = (pose != NULL) },
    };
    if (pose != NULL)
        msg.arm.pose = *pose;

    return queue_msg(&msg);
}

esp_err_t telemetry_report_battery(uint8_t battery)
{
    telemetry_msg_t msg = { .kind = TLM_BATTERY, .battery = battery };
    return queue_msg(&msg);
}

esp_err_t telemetry_report_picked(bool picked)
{
    telemetry_msg_t msg = { .kind = TLM_PICKED, .picked = picked };
    return queue_msg(&msg);
}
