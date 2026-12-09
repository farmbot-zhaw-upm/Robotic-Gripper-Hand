#include <stddef.h>
#include "uart.h"
#include "arm.h"

#define UART_WAITING_TIME 100
#define UART_BUFFER_SIZE 256
#define CMD_BYTES_LENGTH 7



static void protocol_task(void *arg)
{
    uint8_t buf[UART_BUFFER_SIZE];     

    fwhile(1)
    {
        int len = uart_receive(buf, sizeof(buf), UART_WAITING_TIME);
        if (len > 0)
            cmd_to_arm(buf, len);
    }
}

esp_err_t cmd_to_arm(const uint8_t *data, int len)
{
    if (len != CMD_BYTES_LENGTH)
        return ESP_ERR_INVALID_SIZE;

    arm_cmd_t cmd = {
        .gripper_byte  = data[0],
        .rotation_byte = data[1],
        
        .flags_byte    = data[6],
    };

    return arm_submit(&cmd);
}