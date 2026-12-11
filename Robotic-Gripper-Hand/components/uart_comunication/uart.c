#include <stddef.h>
#include <stdbool.h>
#include <string.h>          /* strlen */
#include "esp_log.h"
#include "driver/uart.h"
#include "uart.h"
#include "board_pins.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"



const uart_port_t uart_num = UART_NUM_0; // Puerto 0 UART
const int uart_buffer_size = 256; //Tiene que ser mayor a 128



static uart_config_t uart_config = {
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
esp_err_t uart_send(char *data)
{
  if (uart_write_bytes(uart_num, data, strlen(data)) == -1)
    return ESP_FAIL; 
  //Prototipo: xQueueSend(xQueue, pvItemToQueue, xTicksToWait)
  return ESP_OK;
}

int uart_receive(uint8_t *buffer, size_t len, uint32_t timeout_ms)
{
  int bytes_read = uart_read_bytes(uart_num, buffer, len, pdMS_TO_TICKS(timeout_ms));
  if (bytes_read > 0)
  {
    ESP_LOGI("UART", "Received %d bytes", bytes_read);
    ESP_LOG_BUFFER_HEX("UART", buffer, bytes_read);
  }
  
  return bytes_read;
}




