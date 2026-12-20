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

// OLED content selection, configurable from the web page.
#define DISP_FLAG_OVERVIEW  (1u << 0)  // summary page (only with >= 2 accounts)
#define DISP_FLAG_TREND     (1u << 1)  // sparkline + prediction page per account
#define DISP_FLAG_ROLLING   (1u << 2)  // OpenCode 5-hour meter row
#define DISP_FLAG_WEEKLY    (1u << 3)  // OpenCode weekly meter row
#define DISP_FLAG_MONTHLY   (1u << 4)  // OpenCode monthly meter row
#define DISP_FLAG_DS_BREAK  (1u << 5)  // DeepSeek granted/topped-up rows
#define DISP_FLAG_ALL       (DISP_FLAG_OVERVIEW | DISP_FLAG_TREND | DISP_FLAG_ROLLING | \
                             DISP_FLAG_WEEKLY | DISP_FLAG_MONTHLY | DISP_FLAG_DS_BREAK)
#define DISP_FLAG_DEFAULT   DISP_FLAG_ALL

// What the OLED shows while idle (standby): clock only, mascot face only,
// or rotating between the two every rotate_sec.
#define STANDBY_CLOCK 0
#define STANDBY_FACE 1
#define STANDBY_BOTH 2

// Main (awake) OLED content mode. Pure clock/face modes keep showing that
// content instead of usage pages, while screen-off timeout and portal still work.
#define SCREEN_MODE_USAGE 0  // usage/summary/trend pages with auto rotation (default)
#define SCREEN_MODE_CLOCK 1  // always show the clock
#define SCREEN_MODE_FACE 2   // always show the mascot face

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
    uint8_t display_flip;         // 1 = rotate OLED 180 degrees
    uint16_t clock_timeout_sec;   // idle seconds before standby starts, 0 = off
    uint8_t standby_mode;         // STANDBY_CLOCK / FACE / BOTH
    uint8_t screen_mode;          // SCREEN_MODE_USAGE / CLOCK / FACE
    uint16_t screen_timeout_sec;  // idle seconds before screen off, 0 = never
    int8_t tz_offset;             // local time UTC offset in hours, -12..14
    uint8_t oled_addr;            // OLED SSD1306 7-bit I2C address (default 0x3C)
    int8_t oled_sda;              // OLED I2C SDA GPIO (default 4)
    int8_t oled_scl;              // OLED I2C SCL GPIO (default 5)
    uint8_t display_flags;        // DISP_FLAG_* bitmask (what the OLED shows)
    uint8_t face_mask;            // FACE_MASK_* bitmask (which standby expressions are shown)
    uint8_t account_count;
    account_t accounts[MAX_ACCOUNTS];
} settings_t;

// Standby mascot face expression picker (multi-select bitmask).
// Bits 0..6 map to face_mood_t (IDLE/HAPPY/WORRIED/STRESSED/DIZZY/SLEEPY/RACING).
// RACING is a standalone rotating expression and also the occasional easter-egg
// pose inside the happy mood.
#define FACE_MASK_IDLE     (1u << 0)
#define FACE_MASK_HAPPY    (1u << 1)
#define FACE_MASK_WORRIED  (1u << 2)
#define FACE_MASK_STRESSED (1u << 3)
#define FACE_MASK_DIZZY    (1u << 4)
#define FACE_MASK_SLEEPY   (1u << 5)
#define FACE_MASK_RACING   (1u << 6)
#define FACE_MASK_MOODS    (FACE_MASK_IDLE | FACE_MASK_HAPPY | FACE_MASK_WORRIED | \
                            FACE_MASK_STRESSED | FACE_MASK_DIZZY | FACE_MASK_SLEEPY | \
                            FACE_MASK_RACING)
#define FACE_MASK_DEFAULT  FACE_MASK_MOODS

// OLED wiring validation helpers (VCC/GND are fixed to 3V3/GND).
#define OLED_ADDR_MIN 0x08
#define OLED_ADDR_MAX 0x77
bool settings_valid_pin(int pin);
bool settings_valid_oled(uint8_t addr, int sda, int scl);

void settings_init(void);
// Thread-safe snapshot copy.
void settings_get(settings_t *out);
// Replace settings, persist to NVS. Returns true on success.
bool settings_set(const settings_t *in);
