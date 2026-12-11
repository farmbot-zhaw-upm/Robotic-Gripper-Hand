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

/* Lee un campo numérico. Si no está (o es null) no es error: present = false.
 * Si está pero no es un número, sí lo es. */
static esp_err_t read_number(const cJSON *root, const char *key, bool *present, int *value)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);

    if (item == NULL || cJSON_IsNull(item))
    {
        *present = false;
        return ESP_OK;
    }

    if (!cJSON_IsNumber(item))
    {
        ESP_LOGW(TAG, "\"%s\" is not a number", key);
        return ESP_ERR_INVALID_ARG;
    }

    *present = true;
    *value = item->valueint;
    return ESP_OK;
}

esp_err_t json_format_parse(const char *data, size_t len, json_input_t *out)
{
    if (data == NULL || out == NULL)
        return ESP_ERR_INVALID_ARG;

    *out = (json_input_t){0};

    cJSON *root = cJSON_ParseWithLength(data, len);
    if (root == NULL)
    {
        ESP_LOGW(TAG, "malformed JSON");
        return ESP_ERR_INVALID_ARG;
    }

    bool has_x = false, has_y = false, has_z = false;
    esp_err_t err = cJSON_IsObject(root) ? ESP_OK : ESP_ERR_INVALID_ARG;

    if (err == ESP_OK) err = read_number(root, "x", &has_x, &out->x);
    if (err == ESP_OK) err = read_number(root, "y", &has_y, &out->y);
    if (err == ESP_OK) err = read_number(root, "z", &has_z, &out->z);
    if (err == ESP_OK) err = read_number(root, "battery", &out->has_battery, &out->battery);

    cJSON_Delete(root);     // los valores ya están copiados en 'out'

    if (err != ESP_OK)
        return err;

    if (has_x || has_y || has_z)
    {
        if (!(has_x && has_y && has_z))
        {
            ESP_LOGW(TAG, "incomplete coordinates (x, y and z required)");
            return ESP_ERR_INVALID_ARG;
        }
        out->has_coords = true;
    }

    return ESP_OK;
}