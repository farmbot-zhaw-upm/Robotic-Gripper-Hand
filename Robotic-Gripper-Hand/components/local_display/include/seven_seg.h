#pragma once
#include "esp_err.h"

/** Configura los 4 GPIO de salida hacia el 7 segmentos (pines en board_pins.h). */
esp_err_t seven_seg_init(void);

/** Muestra 'value' (0..15) en binario: A = bit 0 (LSB) ... D = bit 3 (MSB). */
void seven_seg_show(int value);
