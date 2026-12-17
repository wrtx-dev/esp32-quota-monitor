#pragma once

#include <stdint.h>
#include <stdbool.h>

#define LANG_ZH 0
#define LANG_EN 1

#define MAX_ACCOUNTS 6
#define ACC_NAME_LEN 24

typedef enum {
    ACC_TYPE_OPENCODE = 0,  // OpenCode Go subscription usage
    ACC_TYPE_DEEPSEEK = 1,  // DeepSeek API balance
} account_type_t;

typedef struct {
    uint8_t type;
    char name[ACC_NAME_LEN];
    char api_key[160];
} account_t;

// Onboard WS2812 LED behaviour, configurable from the web page.
#define LED_MODE_STATUS 0   // follow device/usage state (default)
#define LED_MODE_OFF 1      // always off
#define LED_MODE_RED 2      // steady red
#define LED_MODE_GREEN 3    // steady green
#define LED_MODE_RAINBOW 4  // multi-colour blinking

typedef struct {
    char ssid[33];
    char pass[65];
    uint32_t refresh_sec;   // data refresh interval
    uint16_t rotate_sec;    // OLED page rotation interval
    uint8_t lang;           // LANG_ZH / LANG_EN
    uint8_t led_mode;       // LED_MODE_*
    uint8_t led_brightness; // 5..100 (%)
    uint8_t screen_contrast;      // 20..255 (SSD1306 contrast)
    uint16_t clock_timeout_sec;   // idle seconds before standby clock, 0 = off
    uint16_t screen_timeout_sec;  // idle seconds before screen off, 0 = never
    int8_t tz_offset;             // local time UTC offset in hours, -12..14
    uint8_t account_count;
    account_t accounts[MAX_ACCOUNTS];
} settings_t;

void settings_init(void);
// Thread-safe snapshot copy.
void settings_get(settings_t *out);
// Replace settings, persist to NVS. Returns true on success.
bool settings_set(const settings_t *in);
