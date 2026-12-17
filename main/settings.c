#include "settings.h"
#include "config.h"

#include <string.h>
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "settings";

// ESP32-C3 pins usable for I2C: GPIO0-10, GPIO20-21 (12-17 are flash, 18/19 USB,
// 11 is not exposed on most modules). VCC/GND of the OLED are fixed to 3V3/GND.
bool settings_valid_pin(int pin)
{
    return (pin >= 0 && pin <= 10) || pin == 20 || pin == 21;
}

bool settings_valid_oled(uint8_t addr, int sda, int scl)
{
    if (addr < OLED_ADDR_MIN || addr > OLED_ADDR_MAX) return false;
    if (!settings_valid_pin(sda) || !settings_valid_pin(scl)) return false;
    return sda != scl;
}
static const char *NS = "ocmon";

static settings_t s_settings;
static SemaphoreHandle_t s_mtx;

static void load_locked(void)
{
    memset(&s_settings, 0, sizeof(s_settings));
    s_settings.refresh_sec = DEFAULT_REFRESH_SEC;
    s_settings.rotate_sec = DEFAULT_ROTATE_SEC;
    s_settings.lang = LANG_ZH;
    s_settings.led_mode = LED_MODE_STATUS;
    s_settings.led_brightness = 50;
    s_settings.screen_contrast = 207;
    s_settings.clock_timeout_sec = 30;
    s_settings.standby_mode = STANDBY_BOTH;
    s_settings.screen_timeout_sec = 0;
    s_settings.tz_offset = 8;
    s_settings.oled_addr = OLED_I2C_ADDR;
    s_settings.oled_sda = PIN_I2C_SDA;
    s_settings.oled_scl = PIN_I2C_SCL;
    s_settings.display_flags = DISP_FLAG_DEFAULT;
    s_settings.face_mask = FACE_MASK_DEFAULT;

    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {
        ESP_LOGI(TAG, "no saved settings, using defaults");
        return;
    }

    size_t len;
    len = sizeof(s_settings.ssid);
    nvs_get_str(h, "ssid", s_settings.ssid, &len);
    len = sizeof(s_settings.pass);
    nvs_get_str(h, "pass", s_settings.pass, &len);

    uint32_t v;
    if (nvs_get_u32(h, "refresh", &v) == ESP_OK) {
        if (v < MIN_REFRESH_SEC) v = MIN_REFRESH_SEC;
        if (v > MAX_REFRESH_SEC) v = MAX_REFRESH_SEC;
        s_settings.refresh_sec = v;
    }
    uint16_t rot;
    if (nvs_get_u16(h, "rotate", &rot) == ESP_OK) {
        if (rot < MIN_ROTATE_SEC) rot = MIN_ROTATE_SEC;
        if (rot > MAX_ROTATE_SEC) rot = MAX_ROTATE_SEC;
        s_settings.rotate_sec = rot;
    }
    uint8_t lang;
    if (nvs_get_u8(h, "lang", &lang) == ESP_OK && lang <= 1) {
        s_settings.lang = lang;
    }
    uint8_t u8;
    if (nvs_get_u8(h, "ledm", &u8) == ESP_OK && u8 <= 4) s_settings.led_mode = u8;
    if (nvs_get_u8(h, "ledbr", &u8) == ESP_OK) {
        if (u8 < 5) u8 = 5;
        if (u8 > 100) u8 = 100;
        s_settings.led_brightness = u8;
    }
    if (nvs_get_u8(h, "scr_c", &u8) == ESP_OK) {
        if (u8 < 20) u8 = 20;
        s_settings.screen_contrast = u8;
    }
    uint16_t u16;
    if (nvs_get_u16(h, "clk_to", &u16) == ESP_OK && u16 <= 3600) {
        s_settings.clock_timeout_sec = u16;
    }
    if (nvs_get_u8(h, "stby", &u8) == ESP_OK && u8 <= STANDBY_BOTH) {
        s_settings.standby_mode = u8;
    }
    if (nvs_get_u16(h, "scr_to", &u16) == ESP_OK && u16 <= 3600) {
        s_settings.screen_timeout_sec = u16;
    }
    int8_t tz;
    if (nvs_get_i8(h, "tz", &tz) == ESP_OK && tz >= -12 && tz <= 14) {
        s_settings.tz_offset = tz;
    }
    uint8_t oa;
    int8_t osda, oscl;
    if (nvs_get_u8(h, "oled_a", &oa) == ESP_OK &&
        nvs_get_i8(h, "oled_s", &osda) == ESP_OK &&
        nvs_get_i8(h, "oled_c", &oscl) == ESP_OK &&
        settings_valid_oled(oa, osda, oscl)) {
        s_settings.oled_addr = oa;
        s_settings.oled_sda = osda;
        s_settings.oled_scl = oscl;
    }
    if (nvs_get_u8(h, "face", &u8) == ESP_OK) {
        uint8_t mask = (uint8_t)(u8 & (FACE_MASK_MOODS | FACE_MASK_RACING));
        if (mask & FACE_MASK_MOODS) s_settings.face_mask = mask;
    }
    if (nvs_get_u8(h, "disp", &u8) == ESP_OK) {
        s_settings.display_flags = (uint8_t)(u8 & DISP_FLAG_ALL);
        if (!(s_settings.display_flags & (DISP_FLAG_ROLLING | DISP_FLAG_WEEKLY | DISP_FLAG_MONTHLY))) {
            s_settings.display_flags |= DISP_FLAG_ROLLING;
        }
    }

    // Accounts are stored as a compact blob: type(1) + name(24) + key(160).
    uint8_t cnt = 0;
    len = sizeof(s_settings.accounts);
    esp_err_t aerr = nvs_get_blob(h, "accs", s_settings.accounts, &len);
    if (aerr == ESP_OK) {
        if (nvs_get_u8(h, "acount", &cnt) == ESP_OK && cnt <= MAX_ACCOUNTS) {
            s_settings.account_count = cnt;
        }
    }

    // Migrate the legacy single key ("key") into the first account.
    if (s_settings.account_count == 0) {
        char legacy[160] = "";
        size_t klen = sizeof(legacy);
        if (nvs_get_str(h, "key", legacy, &klen) == ESP_OK && legacy[0]) {
            account_t *a = &s_settings.accounts[0];
            a->type = ACC_TYPE_OPENCODE;
            strncpy(a->name, "OpenCode Go", sizeof(a->name) - 1);
            strncpy(a->api_key, legacy, sizeof(a->api_key) - 1);
            s_settings.account_count = 1;
            ESP_LOGI(TAG, "migrated legacy key into account 1");
        }
    }
    nvs_close(h);

    ESP_LOGI(TAG, "loaded ssid='%s' refresh=%lu rotate=%u lang=%u accounts=%u",
             s_settings.ssid, (unsigned long)s_settings.refresh_sec,
             s_settings.rotate_sec, s_settings.lang, s_settings.account_count);
}

static bool save_locked(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed");
        return false;
    }
    nvs_set_str(h, "ssid", s_settings.ssid);
    nvs_set_str(h, "pass", s_settings.pass);
    nvs_set_u32(h, "refresh", s_settings.refresh_sec);
    nvs_set_u16(h, "rotate", s_settings.rotate_sec);
    nvs_set_u8(h, "lang", s_settings.lang);
    nvs_set_u8(h, "ledm", s_settings.led_mode);
    nvs_set_u8(h, "ledbr", s_settings.led_brightness);
    nvs_set_u8(h, "scr_c", s_settings.screen_contrast);
    nvs_set_u16(h, "clk_to", s_settings.clock_timeout_sec);
    nvs_set_u8(h, "stby", s_settings.standby_mode);
    nvs_set_u16(h, "scr_to", s_settings.screen_timeout_sec);
    nvs_set_i8(h, "tz", s_settings.tz_offset);
    nvs_set_u8(h, "disp", s_settings.display_flags);
    nvs_set_u8(h, "face", s_settings.face_mask);
    nvs_set_u8(h, "oled_a", s_settings.oled_addr);
    nvs_set_i8(h, "oled_s", s_settings.oled_sda);
    nvs_set_i8(h, "oled_c", s_settings.oled_scl);
    nvs_set_u8(h, "acount", s_settings.account_count);
    nvs_set_blob(h, "accs", s_settings.accounts, sizeof(s_settings.accounts));
    // drop legacy key once accounts are stored
    nvs_erase_key(h, "key");
    esp_err_t err = nvs_commit(h);
    nvs_close(h);
    return err == ESP_OK;
}

void settings_init(void)
{
    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    load_locked();
    xSemaphoreGive(s_mtx);
}

void settings_get(settings_t *out)
{
    if (!s_mtx) {
        *out = s_settings;
        return;
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    *out = s_settings;
    xSemaphoreGive(s_mtx);
}

bool settings_set(const settings_t *in)
{
    if (!s_mtx) {
        s_settings = *in;
        return save_locked();
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_settings = *in;
    bool ok = save_locked();
    xSemaphoreGive(s_mtx);
    ESP_LOGI(TAG, "saved ssid='%s' refresh=%lu rotate=%u lang=%u accounts=%u ok=%d",
             s_settings.ssid, (unsigned long)s_settings.refresh_sec,
             s_settings.rotate_sec, s_settings.lang, s_settings.account_count, ok);
    return ok;
}
