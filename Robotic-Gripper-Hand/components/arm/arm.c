#include <stddef.h>          /* NULL */
#include "arm.h"             /* siempre el primero */
#include "servo_pwm.h"       /* servo_set_angle, joints */
#include "board_pins.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"

#define ARM_DEMO_FADE_MS 5000
#define ARM_TASK_PRIORITY 5

static const char *TAG = "arm";
static QueueHandle_t command_queue;
static arm_pose_t rest_pose = { .gripper_angle = 140, .rotation_angle = 69, .wrist_angle = 150, .elbow_angle = 180, .shoulder_angle = 170, .base_angle = 60 };


void arm_task (void *arg)
{
    arm_cmd_t cmd;

    while(1)
    {
        xQueueReceive(command_queue, &cmd, portMAX_DELAY);
        //Informar del estado de si está IDLE o BUSY

        arm_pose_t pose = {
            .gripper_angle  = cmd.gripper_byte,
            .rotation_angle = cmd.rotation_byte,
            .wrist_angle    = cmd.wrist_byte,
            .elbow_angle    = cmd.elbow_byte,
            .shoulder_angle = cmd.shoulder_byte,
            .base_angle     = cmd.base_byte,
        };

        arm_set_pose(&pose, ARM_DEMO_FADE_MS);
        vTaskDelay(pdMS_TO_TICKS(ARM_DEMO_FADE_MS));

        //Informar del estado DONE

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

    servo_set_angle(BASE_JOINT, pose->base_angle, fade_ms);
    servo_set_angle(SHOULDER_JOINT, pose->shoulder_angle, fade_ms);
    servo_set_angle(ELBOW_JOINT, pose->elbow_angle, fade_ms);
    servo_set_angle(WRIST_JOINT, pose->wrist_angle, fade_ms);
    servo_set_angle(ROTATION_WRIST_JOINT, pose->rotation_angle, fade_ms);
    servo_set_angle(GRIPPER_JOINT, pose->gripper_angle, fade_ms);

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

// Provisional: saca un comando de la cola y mueve el brazo. No limita el ángulo.
/**
esp_err_t arm_process_next(void)
{
    arm_cmd_t cmd;

    if (command_queue == NULL)
        return ESP_ERR_INVALID_STATE;
    if (xQueueReceive(command_queue, &cmd, 0) != pdTRUE)
        return ESP_ERR_NOT_FOUND;

    arm_pose_t pose = {
        .gripper_angle  = cmd.gripper_byte,
        .rotation_angle = cmd.rotation_byte,
        .wrist_angle    = cmd.wrist_byte,
        .elbow_angle    = cmd.elbow_byte,
        .shoulder_angle = cmd.shoulder_byte,
        .base_angle     = cmd.base_byte,
    };

    esp_err_t err = arm_set_pose(&pose, ARM_DEMO_FADE_MS);
    vTaskDelay(pdMS_TO_TICKS(ARM_DEMO_FADE_MS));
    return err;
}**/