#include "temp.h"

#include "esp_log.h"
#include "driver/temperature_sensor.h"

static const char *TAG = "temp";

static temperature_sensor_handle_t s_tsens;
static volatile int16_t s_temp_dc;   // cached temperature in 0.1 degC
static volatile bool s_temp_valid;

bool temp_init(void)
{
    if (s_tsens) return true;
    temperature_sensor_config_t cfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    esp_err_t err = temperature_sensor_install(&cfg, &s_tsens);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "temperature sensor install failed: %s", esp_err_to_name(err));
        s_tsens = NULL;
        return false;
    }
    err = temperature_sensor_enable(s_tsens);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "temperature sensor enable failed: %s", esp_err_to_name(err));
        temperature_sensor_uninstall(s_tsens);
        s_tsens = NULL;
        return false;
    }
    ESP_LOGI(TAG, "internal temperature sensor ready");
    return true;
}

bool temp_update(void)
{
    if (!s_tsens) return false;
    float c;
    if (temperature_sensor_get_celsius(s_tsens, &c) != ESP_OK) return false;
    if (!(c > -40.0f && c < 120.0f)) return false;
    int dc = (int)(c * 10.0f + (c >= 0.0f ? 0.5f : -0.5f));
    if (dc < -400) dc = -400;
    if (dc > 1200) dc = 1200;
    s_temp_dc = (int16_t)dc;
    s_temp_valid = true;
    return true;
}

bool temp_get_celsius(float *out)
{
    if (!out || !s_temp_valid) return false;
    *out = (float)s_temp_dc / 10.0f;
    return true;
}
