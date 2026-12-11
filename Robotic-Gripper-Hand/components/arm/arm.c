#include <stddef.h>          /* NULL */
#include "arm.h"             /* siempre el primero */
#include "servo_pwm.h"       /* servo_set_angle, joints */
#include "board_pins.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "telemetry.h"         /* telemetry_report_arm, status_t */

#define ARM_DEMO_FADE_MS 2000
#define ARM_COORDS_FADE_MS 5000   // el fade que usa servo_set_coordenates por dentro
#define ARM_TASK_PRIORITY 5

// Códigos de error que se reportan a telemetry
#define NO_ERROR            0
#define ARM_ERR_UNREACHABLE 1   // coordenadas fuera del alcance
#define ARM_ERR_UNKNOWN_CMD 2   // type desconocido

static const char *TAG = "arm";
static QueueHandle_t command_queue;
static arm_pose_t rest_pose = { .gripper_angle = 140, .rotation_angle = 69, .wrist_angle = 150, .elbow_angle = 180, .shoulder_angle = 170, .base_angle = 60 };


static void report(status_t status, int error, const arm_pose_t *pose)
{
    if (pose == NULL)
    {
        telemetry_report_arm(status, error, NULL);
        return;
    }

    telemetry_pose_t p =
    {
        .gripper  = pose->gripper_angle,
        .rotation = pose->rotation_angle,
        .wrist    = pose->wrist_angle,
        .elbow    = pose->elbow_angle,
        .shoulder = pose->shoulder_angle,
        .base     = pose->base_angle,
    };
    telemetry_report_arm(status, error, &p);
}

static void arm_task (void *arg)
{
    arm_cmd_t cmd;

    report(STATUS_IDLE, NO_ERROR, NULL);   
    while(1)
    {
        xQueueReceive(command_queue, &cmd, portMAX_DELAY);

        switch (cmd.type)
        {
            case CMD_POSE:
            {
                arm_pose_t pose =
                {
                    .gripper_angle  = cmd.pose.gripper,
                    .rotation_angle = cmd.pose.rotation,
                    .wrist_angle    = cmd.pose.wrist,
                    .elbow_angle    = cmd.pose.elbow,
                    .shoulder_angle = cmd.pose.shoulder,
                    .base_angle     = cmd.pose.base,
                };

                report(STATUS_BUSY, NO_ERROR, &pose);    // empieza a moverse hacia pose
                arm_set_pose(&pose, ARM_DEMO_FADE_MS);
                vTaskDelay(pdMS_TO_TICKS(ARM_DEMO_FADE_MS));
                report(STATUS_DONE, NO_ERROR, &pose);    // ha llegado
                break;
            }

            case CMD_COORDS:
                report(STATUS_BUSY, NO_ERROR, NULL);
                // Provisional: el FABRIK sigue en servo_pwm (punto 13: moverlo a arm)
                if (servo_set_coordenates(cmd.coords.x, cmd.coords.y, cmd.coords.z) != ESP_OK) // Función que irá en el arm
                {
                    ESP_LOGW(TAG, "unreachable point x=%d y=%d z=%d", cmd.coords.x, cmd.coords.y, cmd.coords.z);
                    report(STATUS_ERROR, ARM_ERR_UNREACHABLE, NULL);
                }
                else
                {
                    vTaskDelay(pdMS_TO_TICKS(ARM_COORDS_FADE_MS));
                    report(STATUS_DONE, NO_ERROR, NULL);
                }
                break;

            default:
                ESP_LOGW(TAG, "unknown command type %d", (int)cmd.type);
                report(STATUS_ERROR, ARM_ERR_UNKNOWN_CMD, NULL);
                break;
        }

        // Si no queda nada en la cola, el brazo pasa a estar parado
        if (uxQueueMessagesWaiting(command_queue) == 0)
            report(STATUS_IDLE, NO_ERROR, NULL);

        ESP_LOGI(TAG, "Minimum free stack %u", uxTaskGetStackHighWaterMark(NULL));
    }
}


esp_err_t arm_init(void)
{
    servo_init(GRIPPER_JOINT,  PIN_SERVO_GRIPPER);
    servo_init(ELBOW_JOINT,    PIN_SERVO_ELBOW);
    servo_init(SHOULDER_JOINT, PIN_SERVO_SHOULDER);
    servo_init(BASE_JOINT, PIN_SERVO_BASE);
    servo_init(ROTATION_WRIST_JOINT, PIN_SERVO_ROTATION);
    servo_init(WRIST_JOINT, PIN_SERVO_WRIST);

    command_queue = xQueueCreate (MAX_QUEUE_LENGTH, sizeof(arm_cmd_t));
    if (command_queue == NULL)
        return ESP_ERR_NO_MEM; 

    if(xTaskCreate(arm_task, "arm_cmd_task", 4096, NULL, ARM_TASK_PRIORITY, NULL) != pdPASS) //4096 hasta que tengamos la info de uxTaskGetStackHighWaterMark y lo restemos
    {
        vQueueDelete (command_queue);
        command_queue = NULL;
        return ESP_FAIL;
    }    

    return ESP_OK;
}


esp_err_t arm_set_pose(arm_pose_t *pose, uint32_t fade_ms)
{
    if (pose == NULL)
        return ESP_ERR_INVALID_ARG;

    servo_controled_movement(BASE_JOINT, pose->base_angle, fade_ms);
    servo_controled_movement(SHOULDER_JOINT, pose->shoulder_angle, fade_ms);
    servo_controled_movement(ELBOW_JOINT, pose->elbow_angle, fade_ms);
    servo_controled_movement(WRIST_JOINT, pose->wrist_angle, fade_ms);
    servo_controled_movement(ROTATION_WRIST_JOINT, pose->rotation_angle, fade_ms);
    servo_controled_movement(GRIPPER_JOINT, pose->gripper_angle, fade_ms);

    return ESP_OK;
}

esp_err_t arm_submit(const arm_cmd_t *cmd)
{ 
    if (cmd == NULL || command_queue == NULL)
        return ESP_ERR_INVALID_STATE;
    if (xQueueSend(command_queue, cmd, 0) != pdTRUE)
        return ESP_ERR_NO_MEM;

    return ESP_OK;
}
