#include <stddef.h>
#include <stdbool.h>
#include "esp_log.h"
#include "driver/uart.h"


const uart_port_t uart_num = UART_NUM_0; // Puerto 0 UART
const int uart_buffer_size = (32*5);
const int uart_buffer_communication_size = (4*5);
uint32_t buffer[5];


uart_config_t uart_config = {
.baud_rate = 115200,
.data_bits = UART_DATA_8_BITS,
.parity = UART_PARITY_DISABLE,
.stop_bits = UART_STOP_BITS_1,
.flow_ctrl = UART_HW_FLOWCTRL_DISABLE // Con esto activamos o deshabilitamos el Request To Send o el Clear to Send

};


void uart_init ()
{
    // Configure UART parameters
    ESP_ERROR_CHECK(uart_param_config(uart_num, &uart_config));

    // Set UART pins
    ESP_ERROR_CHECK(uart_set_pin(UART_NUM_0, 43, 44, -1, -1));

    //const int uart_buffer_size = (32*5);
    QueueHandle_t uart_queue;
    // Install UART driver using an event queue here
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, uart_buffer_size, uart_buffer_size, 0, NULL, 0)); // Revisar tratamiento

    // Revisar en qué parte del manual aparece. Lo más parecido se encuentra en 1573 y 1590
   /** uart_intr_config_t uart_intr = 
    { .intr_enable_mask = UART_INTR_RXFIFO_FULL | UART_INTR_RXFIFO_TOUT,
      .rxfifo_full_thresh = 100,
      .rx_timeout_thresh = 10,    
    };  
    **/
    //ESP_ERROR_CHECK(uart_intr_config(uart_num, &uart_intr));
    //ESP_ERROR_CHECK(uart_enable_rx_intr(uart_num));
    //uart_read_bytes(UART_NUM_0, &uart_buffer_size, )

}

void test_arm_configuration ()
{ uart_init();
  uart_read_bytes(uart_num, buffer, sizeof(buffer), pdMS_TO_TICKS(100));
}
