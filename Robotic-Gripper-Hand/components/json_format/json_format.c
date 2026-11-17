#include <stddef.h>
#include <stdbool.h>
#include "esp_log.h"
#include "cJSON.h"
#include "json_format.h"

static const char *const status_str[] =
{
    [STATUS_DONE]  = "done",
    [STATUS_BUSY]  = "busy",
    [STATUS_IDLE]  = "idle",
    [STATUS_ERROR] = "error"
};

void json_format_build(void)
{
    cJSON *root = cJSON_CreateObject();

    cJSON_AddStringToObject(root, "status", status_str[STATUS_DONE]); //Aquí pon el estado
    //cJSON_AddStringToObject(root, "error", );
}
