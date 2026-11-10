#include <stddef.h>
#include "esp_pm.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "power_mgmt.h"

static const char *TAG = "POWER";

/* Candado "no light sleep" (antes era la variable global 'candado') */
static esp_pm_lock_handle_t s_lock = NULL;

esp_err_t power_mgmt_start(void)
{
    esp_pm_config_t pm_config = {
        .max_freq_mhz       = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz       = CONFIG_XTAL_FREQ,
        .light_sleep_enable = true,
    };

    esp_err_t err = esp_pm_configure(&pm_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_pm_configure failed: %s", esp_err_to_name(err));
        return err;
    }

    if (s_lock == NULL) {
        err = esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "no_sleep", &s_lock);
    }
    return err;
}

esp_err_t power_mgmt_block_light_sleep(void)
{
    return s_lock ? esp_pm_lock_acquire(s_lock) : ESP_ERR_INVALID_STATE;
}

esp_err_t power_mgmt_allow_light_sleep(void)
{
    return s_lock ? esp_pm_lock_release(s_lock) : ESP_ERR_INVALID_STATE;
}
