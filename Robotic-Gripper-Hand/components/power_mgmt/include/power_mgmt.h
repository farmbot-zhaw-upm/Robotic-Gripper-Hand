#pragma once
#include "esp_err.h"

/** Activa DFS + light sleep. Requiere CONFIG_PM_ENABLE=y en menuconfig. */
esp_err_t power_mgmt_start(void);

/** Impide el light sleep (p.ej. mientras uses UART o Bluetooth). Cada block necesita su allow. */
esp_err_t power_mgmt_block_light_sleep(void);
esp_err_t power_mgmt_allow_light_sleep(void);
