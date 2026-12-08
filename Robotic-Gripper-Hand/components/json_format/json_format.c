#include <stddef.h>
#include <stdbool.h>
#include <time.h>
#include "esp_log.h"
#include "cJSON.h"
#include "json_format.h"

static const char *TAG = "json_format";

static const char *const status_str[] =
{
    [STATUS_DONE]  = "done",
    [STATUS_BUSY]  = "busy",
    [STATUS_IDLE]  = "idle",
    [STATUS_ERROR] = "error"
};

#define STATUS_COUNT (sizeof(status_str) / sizeof(status_str[0])) 
static bool time_string(char *buf, size_t len)
{
    time_t t = time(NULL);
    struct tm tm_buf;

    if (localtime_r(&t, &tm_buf) == NULL)
        return false;

    return strftime(buf, len, "%H:%M:%S", &tm_buf) != 0;
}

char *json_format_build(status_t status_code, int error_code)
{
    if ((size_t)status_code >= STATUS_COUNT || status_str[status_code] == NULL)    
    {
        ESP_LOGE(TAG, "invalid status %d", (int)status_code);
        return NULL;
    }

    cJSON *root = cJSON_CreateObject();
    if (root == NULL)
        return NULL;

    cJSON_AddStringToObject(root, "status", status_str[status_code]);

    cJSON_AddNumberToObject(root, "error", error_code);   //código real por definir 


    char hour[9];
    if (time_string(hour, sizeof(hour)))
        cJSON_AddStringToObject(root, "time", hour);

    
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    return json;    // el que llama lo libera con cJSON_free() 
}

void json_format_free (char *json)
{
    cJSON_free(json);
}