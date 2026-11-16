#include <stddef.h>
#include <stdbool.h>
#include "esp_log.h"
#include "driver/uart.h"
#include "uart.h"
#include "board_pins.h"
//Esto se va a quitar, esta únicamente para probar el funcionamiento desde el ordenador
#include "servo_pwm.h"


const uart_port_t uart_num = UART_NUM_0; // Puerto 0 UART
const int uart_buffer_size = 256; //Tiene que ser mayor a 128
uint8_t buffer[7];


uart_config_t uart_config = {
.baud_rate = 115200,
.data_bits = UART_DATA_8_BITS,
.parity = UART_PARITY_DISABLE,
.stop_bits = UART_STOP_BITS_1,
.flow_ctrl = UART_HW_FLOWCTRL_DISABLE // Con esto activamos o deshabilitamos el Request To Send o el Clear to Send

};


void uart_init(void)
{
    // Configure UART parameters
    ESP_ERROR_CHECK(uart_param_config(uart_num, &uart_config));

    // Set UART pins
    ESP_ERROR_CHECK(uart_set_pin(UART_NUM_0, PIN_TX, PIN_RX, -1, -1));

    //const int uart_buffer_size = (32*5);
    QueueHandle_t uart_queue;
    // Install UART driver using an event queue here
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, uart_buffer_size, uart_buffer_size, 0, NULL, 0)); // Revisar tratamiento

} 

void test_arm_configuration(void)
{ uart_init();
  while (1) {
    int len = uart_read_bytes(uart_num, &buffer, sizeof(buffer), pdMS_TO_TICKS(100));
    if (len > 0) 
    {
      ESP_LOGI("UART", "Recibidos %d bytes", len);
      ESP_LOG_BUFFER_HEX("UART", buffer, len);
      servo_set_angle(GRIPPER_JOINT, *buffer, 1000);
    }
  }
}

