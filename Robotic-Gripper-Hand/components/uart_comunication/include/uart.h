#pragma once

#include <stdint.h>
#include "esp_err.h"

void uart_init(void);


void test_arm_configuration(void);

// void uart_to_arm (void);


esp_err_t uart_send(char *data);

int uart_receive(uint8_t *buffer, size_t len, uint32_t timeout_ms);
