#include <stddef.h>
#include "esp_adc/adc_oneshot.h"
#include "adc_sensor.h"
#include "esp_log.h"
#include "telemetry.h" 
#include "board_pins.h"

#define ADC_FULL_SCALE  4095   /* 12 bits */


/* La unidad ADC1 solo se puede crear UNA vez: la comparten todos los sensores */
static adc_oneshot_unit_handle_t s_adc1 = NULL;

bool adc_status = false; 

esp_err_t adc_sensor_init(int channel)
{
    if (s_adc1 == NULL) {
        adc_oneshot_unit_init_cfg_t unit_cfg = {
            .unit_id  = ADC_UNIT_1,
            .clk_src  = 0,                      /* por defecto */
            .ulp_mode = ADC_ULP_MODE_DISABLE
        };
        esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &s_adc1);
        if (err != ESP_OK) {
            s_adc1 = NULL;
            return err;
        }
    }

    adc_oneshot_chan_cfg_t ch_cfg = {
        .atten    = ADC_ATTEN_DB_12,            /* maxima atenuacion: mide casi hasta VDD */
        .bitwidth = ADC_BITWIDTH_DEFAULT        /* el maximo que soporte el chip */
    };
    return adc_oneshot_config_channel(s_adc1, (adc_channel_t)channel, &ch_cfg);
}

esp_err_t adc_sensor_read_raw(int channel, int *raw)
{
    if (s_adc1 == NULL || raw == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return adc_oneshot_read(s_adc1, (adc_channel_t)channel, raw);
}

int adc_sensor_normalize(int raw, int levels)
{
    if (raw < 0) {
        raw = 0;
    }

    return (raw > (ADC_FULL_SCALE/2)) ?  1 : 0;
}


esp_err_t gripped (int channel){
    int raw = 0;
    int value = 0; 
    adc_sensor_read_raw(channel, &raw);
    value = adc_sensor_normalize(raw, 1);
    if(value == 1)
    {
        adc_status = true;

    }else
    {
        adc_status = false;
    }
    return ESP_OK;


}

bool read_adc_status ()
{
    esp_err_t error = gripped(ADC1_CH_LDR);
        
    return adc_status;

}
