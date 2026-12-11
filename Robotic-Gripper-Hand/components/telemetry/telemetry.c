#include <stddef.h>
#include "telemetry.h"
#include "freertos/FreeRTOS.h" 
#include "freertos/task.h"     
#include "freertos/queue.h"    
#include "json_format.h"       
#include "cJSON.h"             
#include "uart.h"              
#include "esp_log.h"

static const char *TAG = "telemetry";

static const char *const status_str[] =
{
    [STATUS_DONE]  = "done",
    [STATUS_BUSY]  = "busy",
    [STATUS_IDLE]  = "idle",
    [STATUS_ERROR] = "error"
};


static QueueHandle_t status_queue;


static void state_task (void *arg)
{
    char data;

    while(1)
    {
        xQueueReceive(status_queue, &data, portMAX_DELAY);
        uart_send(data);


        ESP_LOGI(TAG, "Minimum free stack %u", uxTaskGetStackHighWaterMark(NULL));
    }
}

esp_err_t telemetry_init(void)
{
   status_queue = xQueueCreate (MAX_QUEUE_LENGTH, )); //queda definir el tamaño
    if (status_queue == NULL)
        return ESP_ERR_NO_MEM; 

    if(xTaskCreate(arm_task, "arm_cmd_task", 4096, NULL, ARM_TASK_PRIORITY, NULL) != pdPASS) //4096 hasta que tengamos la info de uxTaskGetStackHighWaterMark y lo restemos
    {
        vQueueDelete (status_queue);
        status_queue = NULL;
        return ESP_FAIL;
    }    

    return ESP_OK;
}


esp_err_t state_submit(const char *data)
{
    if (cmd == NULL || status_queue == NULL)
        return ESP_ERR_INVALID_STATE;
    if (xQueueSend(status_queue, data, 0) != pdTRUE)
        return ESP_ERR_NO_MEM;

    return ESP_OK;
}

