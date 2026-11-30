#include <stddef.h>
#include <stdbool.h>
#include <time.h>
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

void json_format_build(status_t status_code)
{
    cJSON *root = cJSON_CreateObject();

    cJSON_AddStringToObject(root, "status", status_code); //Aquí pon el estado


    if(status_code == STATUS_ERROR)
    {
        //cJSON_AddNumberToObject(root, "error", ); Por definir
    }
    else
    { 
        cJSON_AddNumberToObject(root, "error", 0);
    }

    cJSON_Delete (root);
    
}
