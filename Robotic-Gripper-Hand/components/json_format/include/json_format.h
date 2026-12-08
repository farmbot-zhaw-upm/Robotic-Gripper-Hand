#pragma once

/*
 * json_format - Construccion y lectura de los mensajes JSON de estado
 * (cJSON) que se envian y reciben.
 */

typedef enum
{
    STATUS_DONE,
    STATUS_BUSY,
    STATUS_IDLE,
    STATUS_ERROR
} status_t;

char *json_format_build(status_t status_code, int error_code);

void json_format_free (char *json);
