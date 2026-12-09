#pragma once

/* Configures UART0 (TX 43 / RX 44, 115200 8N1) and installs the driver */
void uart_init(void);

/* Test loop: initializes the UART and logs every received frame in hex.
 * Never returns. */
void test_arm_configuration(void);

// void uart_to_arm (void);


esp_err_t uart_send(char *data);

int uart_receive(uint8_t *buffer, size_t len, uint32_t timeout_ms);
