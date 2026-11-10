#include <stdio.h>
#include <string.h>
#include "ssd1306.h"
#include "board_pins.h"
#include "oled_view.h"

/* Dimensiones y margenes de la barra (en pixeles) */
#define X_AXIS_MAX   127
#define MARGIN_X_LEFT   4
#define MARGIN_X_RIGHT   4
#define MARGIN_Y_TOP   58
#define MARGIN_Y_BOTTOM   27

static SSD1306_t s_dev;

void oled_view_init(void)
{
    i2c_master_init(&s_dev, PIN_I2C_SDA, PIN_I2C_SCL, -1);
    ssd1306_init(&s_dev, 128, 64);
    ssd1306_clear_screen(&s_dev, false);
}

void oled_view_show_level(const char *label, int level, int max_level)
{
    char text[16];
    snprintf(text, sizeof(text), "%.3s:%1d", label, level);
    ssd1306_display_text_x3(&s_dev, 0, text, strlen(text), false);

    if (max_level <= 0) {
        max_level = 1;
    }

    int x_screen_end = X_AXIS_MAX - MARGIN_X_RIGHT;
    int bar_width    = x_screen_end - MARGIN_X_LEFT;
    int x_progress     = MARGIN_X_LEFT + ((level * bar_width) / max_level);

    /* Dibujamos la barra linea a linea, de arriba a abajo */
    for (int y = MARGIN_Y_BOTTOM; y <= MARGIN_Y_TOP; y++) {
        /* Borramos la linea completa (negro = true) */
        _ssd1306_line(&s_dev, MARGIN_X_LEFT, y, x_screen_end, y, true);

        /* Pintamos el progreso (blanco = false) */
        if (level > 0) {
            _ssd1306_line(&s_dev, MARGIN_X_LEFT, y, x_progress, y, false);
        }
    }

    ssd1306_show_buffer(&s_dev);
}
