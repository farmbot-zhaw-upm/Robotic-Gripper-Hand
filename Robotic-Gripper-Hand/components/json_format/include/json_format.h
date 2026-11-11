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

void json_format_build(void);
