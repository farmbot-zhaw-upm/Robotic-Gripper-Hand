#pragma once

/** Inicializa el bus I2C y la pantalla SSD1306 128x64 (pines en board_pins.h). */
void oled_view_init(void);

/**
 * Pinta "<label>:<nivel>" en grande y debajo una barra de progreso.
 * 'label' max. 3 caracteres (con la fuente x3 solo caben 5 por linea).
 * 'level' va de 0 a 'max_level' (max_level <= 9 para que el texto sea de 1 cifra).
 */
void oled_view_show_level(const char *label, int level, int max_level);
