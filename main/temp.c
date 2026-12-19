#include "temp.h"

#include <stdint.h>
#include "esp_log.h"
#include "driver/temperature_sensor.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "temp";

static temperature_sensor_handle_t s_tsens;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static int16_t s_temp_dc;            // cached temperature in 0.1 degC
static bool s_temp_valid;
static int16_t s_hist[TEMP_HISTORY_LEN];
static uint8_t s_hist_head;
static uint8_t s_hist_count;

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
    portENTER_CRITICAL(&s_mux);
    s_temp_dc = (int16_t)dc;
    s_temp_valid = true;
    s_hist[s_hist_head] = (int16_t)dc;
    s_hist_head = (uint8_t)((s_hist_head + 1) % TEMP_HISTORY_LEN);
    if (s_hist_count < TEMP_HISTORY_LEN) s_hist_count++;
    portEXIT_CRITICAL(&s_mux);
    return true;
}

bool temp_get_celsius(float *out)
{
    if (!out) return false;
    bool valid;
    int16_t dc;
    portENTER_CRITICAL(&s_mux);
    valid = s_temp_valid;
    dc = s_temp_dc;
    portEXIT_CRITICAL(&s_mux);
    if (!valid) return false;
    *out = (float)dc / 10.0f;
    return true;
}

int temp_history_snapshot(float *out, int max)
{
    if (!out || max <= 0) return 0;
    int n;
    int start;
    portENTER_CRITICAL(&s_mux);
    n = s_hist_count;
    if (n > max) n = max;
    start = (s_hist_head + TEMP_HISTORY_LEN - s_hist_count) % TEMP_HISTORY_LEN;
    // If the caller's buffer is smaller than the stored history, keep the newest samples.
    start = (start + (s_hist_count - n)) % TEMP_HISTORY_LEN;
    for (int i = 0; i < n; i++) {
        int16_t dc = s_hist[(start + i) % TEMP_HISTORY_LEN];
        out[i] = (float)dc / 10.0f;
    }
    portEXIT_CRITICAL(&s_mux);
    return n;
}
