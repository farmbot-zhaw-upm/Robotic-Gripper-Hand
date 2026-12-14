#pragma once
/*
 * adc_sensor - Lectura generica de sensores analogicos en ADC1.
 * Sirve para el LDR y para cualquier otro (presion, distancia...):
 * basta con llamar a adc_sensor_init() con otro canal.
 */
#include "esp_err.h"

/** Configura un canal de ADC1 (p.ej. 6 = ADC1_CHANNEL_6 = GPIO34). */
esp_err_t adc_sensor_init(int channel);

/** Lectura en bruto (0..4095 con 12 bits) del canal ya configurado. */
esp_err_t adc_sensor_read_raw(int channel, int *raw);

/** Pasa una lectura bruta a 0..levels-1 (p.ej. levels=10 -> 0..9). */
int adc_sensor_normalize(int raw, int levels);

esp_err_t gripped (int channel);

bool read_adc_status ();
