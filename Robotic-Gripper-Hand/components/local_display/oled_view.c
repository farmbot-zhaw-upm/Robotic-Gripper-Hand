#include <stdio.h>
#include <string.h>
#include "ssd1306.h"
#include "board_pins.h"
#include "oled_view.h"

/* Dimensiones y margenes de la barra (en pixeles) */
#define EJE_X_MAX   127
#define MAR_X_IZQ   4
#define MAR_X_DER   4
#define MAR_Y_ARB   58
#define MAR_Y_ABJ   27

static SSD1306_t s_dev;

void oled_view_init(void)
{
    i2c_master_init(&s_dev, PIN_I2C_SDA, PIN_I2C_SCL, -1);
    ssd1306_init(&s_dev, 128, 64);
    ssd1306_clear_screen(&s_dev, false);
}

void oled_view_show_level(const char *label, int level, int max_level)
{
    char texto[16];
    snprintf(texto, sizeof(texto), "%.3s:%1d", label, level);
    ssd1306_display_text_x3(&s_dev, 0, texto, strlen(texto), false);

    if (max_level <= 0) {
        max_level = 1;
    }

    int x_fin_pantalla = EJE_X_MAX - MAR_X_DER;
    int ancho_barra    = x_fin_pantalla - MAR_X_IZQ;
    int x_progreso     = MAR_X_IZQ + ((level * ancho_barra) / max_level);

    /* Dibujamos la barra linea a linea, de arriba a abajo */
    for (int y = MAR_Y_ABJ; y <= MAR_Y_ARB; y++) {
        /* Borramos la linea completa (negro = true) */
        _ssd1306_line(&s_dev, MAR_X_IZQ, y, x_fin_pantalla, y, true);

        /* Pintamos el progreso (blanco = false) */
        if (level > 0) {
            _ssd1306_line(&s_dev, MAR_X_IZQ, y, x_progreso, y, false);
        }
    }

    ssd1306_show_buffer(&s_dev);
}
