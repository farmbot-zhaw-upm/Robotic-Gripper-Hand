#include "driver/gpio.h"
#include "board_pins.h"
#include "seven_seg.h"

esp_err_t seven_seg_init(void)
{
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << PIN_7SEG_A) | (1ULL << PIN_7SEG_B) |
                        (1ULL << PIN_7SEG_C) | (1ULL << PIN_7SEG_D),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = 0,
        .pull_down_en = 0,
        .intr_type    = GPIO_INTR_DISABLE
    };
    return gpio_config(&cfg);
}

void seven_seg_show(int value)
{
    gpio_set_level(PIN_7SEG_A, (value & 1) ? 1 : 0);   /* bit 0 (valor 1) */
    gpio_set_level(PIN_7SEG_B, (value & 2) ? 1 : 0);   /* bit 1 (valor 2) */
    gpio_set_level(PIN_7SEG_C, (value & 4) ? 1 : 0);   /* bit 2 (valor 4) */
    gpio_set_level(PIN_7SEG_D, (value & 8) ? 1 : 0);   /* bit 3 (valor 8) */
}
