#pragma once

// Hardware pins (ESP32-C3 Zero, same wiring as the Arduino robot-eyes board)
#define PIN_I2C_SDA 4
#define PIN_I2C_SCL 5
#define PIN_NEOPIXEL 10
#define PIN_BOOT 9
// PCB2 exposed-copper touch pads: TP1 -> GPIO0, TP2 -> GPIO1
#define PIN_TOUCH_LEFT 0
#define PIN_TOUCH_RIGHT 1

// SSD1306 OLED defaults (configurable via settings / flash-time provisioning)
#define OLED_I2C_ADDR 0x3C
#define OLED_WIDTH 128
#define OLED_HEIGHT 64

// SoftAP used for provisioning: fixed prefix + 3 random hex suffix (e.g. OpenCode-Mon-3F9)
// Prefix (13) + suffix (3) = 16 chars max so it fits the 128px OLED line (8px per char).
#define AP_SSID_PREFIX "OpenCode-Mon-"
#define AP_SSID_RAND_HEX_DIGITS 3
#define AP_PASS "12345678"

// OpenCode Go subscription usage endpoint
#define USAGE_URL "https://opencode.ai/inference/go/v1/usage"
// DeepSeek official API balance endpoint
#define DEEPSEEK_BALANCE_URL "https://api.deepseek.com/user/balance"

// Defaults
#define DEFAULT_REFRESH_SEC 60
#define MIN_REFRESH_SEC 15
#define MAX_REFRESH_SEC 3600
#define DEFAULT_ROTATE_SEC 10
#define MIN_ROTATE_SEC 5
#define MAX_ROTATE_SEC 120
#define WEB_PORT 80

// OTA firmware updates (stable release channel only)
#define OTA_MANIFEST_URL "https://c3.xwrt.dev/firmware/manifest.json"
#define OTA_FIRMWARE_BASE_URL "https://c3.xwrt.dev/firmware/"
#define OTA_CHECK_INTERVAL_SEC 86400

// Application info
#define APP_NAME "OpenCode Monitor"
#ifndef APP_VERSION
#define APP_VERSION "1.6.0"
#endif
