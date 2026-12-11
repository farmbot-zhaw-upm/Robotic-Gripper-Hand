#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

/*
 * json_format - Construccion y lectura de los mensajes JSON de estado
 * (cJSON) que se envian y reciben.
 */

/*
 * Lo que trae un JSON entrante, p. ej. {"x":120,"y":-40,"z":80,"battery":87}
 * Un campo que no llega no es un error: su has_ queda a false (se conserva
 * el último valor que hubiera). Las coordenadas llegan las tres o ninguna.
 */
typedef struct
{
    bool has_coords;    // true si llegaron x, y y z
    int  x, y, z;       // mm
    bool has_battery;
    int  battery;       // nivel de batería del rover
} json_input_t;

/* Parsea 'len' bytes de 'data' (no hace falta que acabe en '\0').
 * ESP_OK si es válido; ESP_ERR_INVALID_ARG si está mal formado, si un campo
 * no es un número o si faltan coordenadas. */
esp_err_t json_format_parse(const char *data, size_t len, json_input_t *out);

typedef enum
{
    STATUS_DONE,
    STATUS_BUSY,
    STATUS_IDLE,
    STATUS_ERROR
} status_t;

char *json_format_build(status_t status_code, int error_code);

void json_format_free (char *json);
