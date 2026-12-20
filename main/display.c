#include "display.h"
#include "config.h"
#include "fonts_data.h"
#include "settings.h"

#include <string.h>
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "display";

// Short timeout for scanning non-existent addresses; NACK returns immediately.
#define OLED_SCAN_PROBE_TIMEOUT_MS 10

static i2c_master_bus_handle_t s_bus;
i2c_master_dev_handle_t s_dev;
static uint8_t s_addr;
static bool s_ready;
static uint8_t s_fb[OLED_HEIGHT / 8][OLED_WIDTH];   // visible frame / draw target
static uint8_t s_alt[OLED_HEIGHT / 8][OLED_WIDTH];  // off-screen frame for transitions
static uint8_t s_old[OLED_HEIGHT / 8][OLED_WIDTH];  // snapshot of the previous frame
static bool s_use_alt;                              // drawing into s_alt (off-screen)
static bool s_panel_on = true;                       // false while display is powered down
static bool s_flip_applied;                          // current 180-degree flip state
static int64_t s_power_retry_at_us;                  // retry throttle after I2C failure
static bool s_power_unsynced;                       // last power write failed

static const uint8_t s_init_cmds[] = {
    0xAE,             // display off
    0xD5, 0x80,       // clock div
    0xA8, 0x3F,       // multiplex 1/64
    0xD3, 0x00,       // display offset
    0x40,             // start line 0
    0x8D, 0x14,       // charge pump on
    0x20, 0x02,       // memory mode page addressing (matches 0xB0/0x00/0x10 below)
    0xA1,             // segment remap
    0xC8,             // COM scan direction
    0xDA, 0x12,       // COM pins
    0x81, 0xCF,       // contrast
    0xD9, 0xF1,       // pre-charge
    0xDB, 0x40,       // VCOMH
    0xA4,             // resume from RAM
    0xA6,             // normal display (not inverted)
    0x2E,             // deactivate scroll
    0xAF,             // display on
};

static esp_err_t write_cmds(const uint8_t *cmds, size_t len)
{
    uint8_t buf[32];
    if (len + 1 > sizeof(buf)) return ESP_ERR_INVALID_SIZE;
    buf[0] = 0x00;  // Co = 0, D/C# = 0 (command)
    memcpy(&buf[1], cmds, len);
    return i2c_master_transmit(s_dev, buf, len + 1, 100);
}

static esp_err_t display_bus_cleanup(void)
{
    if (s_dev) {
        esp_err_t err = i2c_master_bus_rm_device(s_dev);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "remove i2c device failed: %s", esp_err_to_name(err));
            return err;
        }
        s_dev = NULL;
    }
    if (s_bus) {
        esp_err_t err = i2c_del_master_bus(s_bus);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "delete i2c bus failed: %s", esp_err_to_name(err));
            return err;
        }
        s_bus = NULL;
    }
    return ESP_OK;
}

esp_err_t display_init(uint8_t addr, int sda_pin, int scl_pin)
{
    s_ready = false;
    if (s_dev || s_bus) {
        esp_err_t cerr = display_bus_cleanup();
        if (cerr != ESP_OK) {
            ESP_LOGE(TAG, "previous i2c cleanup failed: %s", esp_err_to_name(cerr));
            return cerr;
        }
    }
    s_use_alt = false;
    s_panel_on = true;
    s_flip_applied = false;
    s_power_unsynced = false;
    s_power_retry_at_us = 0;
    s_addr = 0;

    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = sda_pin,
        .scl_io_num = scl_pin,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c bus init failed: %s", esp_err_to_name(err));
        s_bus = NULL;
        return err;
    }

    // Probe the configured address first. If nothing responds, scan all valid
    // 7-bit I2C addresses (preferring the common SSD1306 addresses 0x3C/0x3D)
    // so modules at an unknown address still work.
    uint8_t found = addr;
    bool probed = i2c_master_probe(s_bus, addr, 100) == ESP_OK;
    if (!probed) {
        ESP_LOGW(TAG, "no I2C response at configured OLED address 0x%02X, scanning bus",
                 addr);
        static const uint8_t preferred[] = { OLED_I2C_ADDR, 0x3D };
        for (size_t i = 0; i < sizeof(preferred) / sizeof(preferred[0]) && !probed; i++) {
            uint8_t a = preferred[i];
            if (a == addr) continue;
            probed = i2c_master_probe(s_bus, a, OLED_SCAN_PROBE_TIMEOUT_MS) == ESP_OK;
            if (probed) found = a;
        }
        for (int a = OLED_ADDR_MIN; a <= OLED_ADDR_MAX && !probed; a++) {
            if (a == addr || a == OLED_I2C_ADDR || a == 0x3D) continue;
            probed = i2c_master_probe(s_bus, (uint8_t)a, OLED_SCAN_PROBE_TIMEOUT_MS) == ESP_OK;
            if (probed) found = (uint8_t)a;
        }
        if (!probed) {
            ESP_LOGE(TAG, "SSD1306 not found at 0x%02X or any I2C address (SDA=%d SCL=%d)",
                     addr, sda_pin, scl_pin);
            display_bus_cleanup();
            return ESP_ERR_NOT_FOUND;
        }
        ESP_LOGI(TAG, "OLED address auto-detected: 0x%02X (configured 0x%02X)",
                 found, addr);
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = found,
        .scl_speed_hz = 400000,
    };
    err = i2c_master_bus_add_device(s_bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c add device failed: %s", esp_err_to_name(err));
        s_dev = NULL;
        display_bus_cleanup();
        return err;
    }

    vTaskDelay(pdMS_TO_TICKS(20));
    err = write_cmds(s_init_cmds, sizeof(s_init_cmds));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SSD1306 init failed: %s", esp_err_to_name(err));
        display_bus_cleanup();
        return err;
    }

    s_addr = found;
    s_ready = true;
    display_clear();
    display_flush();
    return ESP_OK;
}

uint8_t display_i2c_addr(void)
{
    return s_addr;
}

void display_clear(void)
{
    if (s_use_alt) memset(s_alt, 0, sizeof(s_alt));
    else memset(s_fb, 0, sizeof(s_fb));
}

void display_set_power(bool on)
{
    if (!s_ready) return;
    if (s_panel_on == on && !s_power_unsynced) return;
    if (esp_timer_get_time() < s_power_retry_at_us) return;
    esp_err_t err;
    if (on) {
        // Charge pump on, then display on.
        uint8_t cmds[] = { 0x8D, 0x14, 0xAF };
        err = write_cmds(cmds, sizeof(cmds));
    } else {
        // Display off, then charge pump off so the panel draws minimum current.
        uint8_t cmds[] = { 0xAE, 0x8D, 0x10 };
        err = write_cmds(cmds, sizeof(cmds));
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "OLED power-%s failed: %s", on ? "on" : "off", esp_err_to_name(err));
        s_power_unsynced = true;
        s_power_retry_at_us = esp_timer_get_time() + 1000000;
        return;
    }
    s_power_retry_at_us = 0;
    s_power_unsynced = false;
    s_panel_on = on;
}

bool display_is_powered(void)
{
    return s_ready && s_panel_on;
}

void display_set_contrast(uint8_t contrast)
{
    if (!s_ready) return;
    if (contrast < 20) contrast = 20;
    uint8_t cmds[2] = { 0x81, contrast };
    write_cmds(cmds, sizeof(cmds));
}

void display_set_flip(bool flip)
{
    if (!s_ready) return;
    if (s_flip_applied == flip) return;
    // Normal: segment remap (0xA1) + COM scan reverse (0xC8).
    // 180-degree: normal segment mapping (0xA0) + normal COM scan (0xC0).
    uint8_t cmds[2];
    if (flip) {
        cmds[0] = 0xA0;
        cmds[1] = 0xC0;
    } else {
        cmds[0] = 0xA1;
        cmds[1] = 0xC8;
    }
    if (write_cmds(cmds, sizeof(cmds)) == ESP_OK) {
        s_flip_applied = flip;
    } else {
        ESP_LOGW(TAG, "OLED flip command failed");
    }
}

static void flush_main(void)
{
    if (!s_ready || !s_panel_on) return;
    static bool s_i2c_warned;
    for (int page = 0; page < OLED_HEIGHT / 8; page++) {
        uint8_t cmd[4] = { 0x00, (uint8_t)(0xB0 | page), 0x00, 0x10 };
        esp_err_t err = i2c_master_transmit(s_dev, cmd, sizeof(cmd), 100);
        if (err != ESP_OK) {
            if (!s_i2c_warned) {
                s_i2c_warned = true;
                ESP_LOGW(TAG, "OLED command write failed: %s", esp_err_to_name(err));
            }
            return;
        }

        uint8_t buf[OLED_WIDTH + 1];
        buf[0] = 0x40;  // data
        memcpy(&buf[1], s_fb[page], OLED_WIDTH);
        err = i2c_master_transmit(s_dev, buf, sizeof(buf), 100);
        if (err != ESP_OK) {
            if (!s_i2c_warned) {
                s_i2c_warned = true;
                ESP_LOGW(TAG, "OLED data write failed: %s", esp_err_to_name(err));
            }
            return;
        }
    }
    s_i2c_warned = false;
}

void display_flush(void)
{
    if (s_use_alt) return;  // off-screen frame is shown by display_alt_slide()
    flush_main();
}

void display_alt_begin(void)
{
    s_use_alt = true;
    memset(s_alt, 0, sizeof(s_alt));
}

// Slides s_alt in from the right, pushing the current frame out to the left.
// Each step composes and flushes one animation frame.
void display_alt_slide(int steps, int step_delay_ms)
{
    if (steps < 1) steps = 1;
    memcpy(s_old, s_fb, sizeof(s_old));

    for (int step = 1; step <= steps; step++) {
        int dx = (OLED_WIDTH * step) / steps;
        // Old frame scrolls out to the left; new frame enters from the right
        // starting with its own left edge.
        for (int page = 0; page < OLED_HEIGHT / 8; page++) {
            int new_x0 = OLED_WIDTH - dx;
            for (int x = 0; x < OLED_WIDTH; x++) {
                s_fb[page][x] = (x < new_x0) ? s_old[page][x + dx] : s_alt[page][x - new_x0];
            }
        }
        flush_main();
        if (step_delay_ms > 0 && step < steps) vTaskDelay(pdMS_TO_TICKS(step_delay_ms));
    }

    // Final frame already equals s_alt (dx == OLED_WIDTH).
    memcpy(s_fb, s_alt, sizeof(s_fb));
    s_use_alt = false;
}

void display_pixel(int x, int y, bool on)
{
    if (x < 0 || x >= OLED_WIDTH || y < 0 || y >= OLED_HEIGHT) return;
    uint8_t mask = 1 << (y & 7);
    uint8_t (*buf)[OLED_WIDTH] = s_use_alt ? s_alt : s_fb;
    if (on) buf[y >> 3][x] |= mask;
    else buf[y >> 3][x] &= ~mask;
}

void display_fill_rect(int x, int y, int w, int h, bool on)
{
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            display_pixel(x + i, y + j, on);
        }
    }
}

void display_rect(int x, int y, int w, int h, bool on)
{
    for (int i = 0; i < w; i++) {
        display_pixel(x + i, y, on);
        display_pixel(x + i, y + h - 1, on);
    }
    for (int j = 0; j < h; j++) {
        display_pixel(x, y + j, on);
        display_pixel(x + w - 1, y + j, on);
    }
}

// Monospaced 8px ASCII cell (every glyph occupies the full 8x8 cell).
#define ASCII_CELL 8
// 12px ASCII font: the 8x8 cell upscaled 1.5x, fixed 12px advance.
#define ASCII12_CELL 12

static inline char ascii_sanitize(char c)
{
    if (c < FONT_ASCII_FIRST || c > FONT_ASCII_LAST) return '?';
    return c;
}

int display_ascii_width(const char *s, int scale)
{
    if (!s || !*s) return 0;
    return (int)strlen(s) * ASCII_CELL * scale;
}

int display_text_ascii(int x, int y, const char *s, int scale)
{
    if (!s) return 0;
    int start = x;
    for (const char *p = s; *p; p++) {
        char c = ascii_sanitize(*p);
        const uint8_t *glyph = font_ascii[c - FONT_ASCII_FIRST];
        for (int row = 0; row < 8; row++) {
            uint8_t bits = glyph[row];
            if (!bits) continue;
            for (int col = 0; col < ASCII_CELL; col++) {
                if ((bits >> col) & 1) {
                    display_fill_rect(x + col * scale, y + row * scale, scale, scale, true);
                }
            }
        }
        x += ASCII_CELL * scale;
    }
    return x - start;
}

int display_text_ascii_centered(int y, const char *s, int scale)
{
    int w = display_ascii_width(s, scale);
    int x = (OLED_WIDTH - w) / 2;
    return display_text_ascii(x, y, s, scale);
}

int display_text_ascii_right(int x_right, int y, const char *s, int scale)
{
    int w = display_ascii_width(s, scale);
    int x = x_right - w + 1;
    display_text_ascii(x, y, s, scale);
    return x;
}

int display_text_ascii_12_width(const char *s)
{
    if (!s || !*s) return 0;
    return (int)strlen(s) * ASCII12_CELL;
}

int display_text_ascii_12(int x, int y, const char *s)
{
    if (!s) return 0;
    int start = x;
    for (const char *p = s; *p; p++) {
        char c = ascii_sanitize(*p);
        const uint8_t *glyph = font_ascii[c - FONT_ASCII_FIRST];
        for (int dy = 0; dy < ASCII12_CELL; dy++) {
            uint8_t bits = glyph[dy * 2 / 3];
            if (!bits) continue;
            for (int dx = 0; dx < ASCII12_CELL; dx++) {
                if ((bits >> (dx * 2 / 3)) & 1) {
                    display_pixel(x + dx, y + dy, true);
                }
            }
        }
        x += ASCII12_CELL;
    }
    return x - start;
}

int display_text_ascii_12_centered(int y, const char *s)
{
    int w = display_text_ascii_12_width(s);
    int x = (OLED_WIDTH - w) / 2;
    return display_text_ascii_12(x, y, s);
}

int display_text_ascii_12_right(int x_right, int y, const char *s)
{
    int w = display_text_ascii_12_width(s);
    int x = x_right - w + 1;
    display_text_ascii_12(x, y, s);
    return x;
}

// Decode one UTF-8 code point, advancing *p.
static uint32_t utf8_next(const char **p)
{
    const uint8_t *s = (const uint8_t *)*p;
    uint32_t cp = s[0];
    int len = 1;
    if ((s[0] & 0xE0) == 0xC0) { cp = s[0] & 0x1F; len = 2; }
    else if ((s[0] & 0xF0) == 0xE0) { cp = s[0] & 0x0F; len = 3; }
    else if ((s[0] & 0xF8) == 0xF0) { cp = s[0] & 0x07; len = 4; }
    for (int i = 1; i < len; i++) {
        if (!s[i]) { len = i; break; }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    *p += len;
    return cp;
}

int display_text_cjk_width(const char *utf8)
{
    int w = 0;
    const char *p = utf8;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        w += FONT_CJK_SIZE;
        (void)cp;
    }
    return w;
}

int display_text_cjk(int x, int y, const char *utf8)
{
    int start = x;
    const char *p = utf8;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        const font_cjk_glyph_t *g = font_cjk_find((uint16_t)cp);
        if (!g) {
            display_rect(x + 2, y + 2, FONT_CJK_SIZE - 4, FONT_CJK_SIZE - 4, true);
        } else {
            for (int row = 0; row < FONT_CJK_SIZE; row++) {
                uint16_t bits = g->rows[row];
                if (!bits) continue;
                for (int col = 0; col < FONT_CJK_SIZE; col++) {
                    if ((bits >> (FONT_CJK_SIZE - 1 - col)) & 1) {
                        display_pixel(x + col, y + row, true);
                    }
                }
            }
        }
        x += FONT_CJK_SIZE;
    }
    return x - start;
}

int display_text_cjk_centered(int y, const char *utf8)
{
    int w = display_text_cjk_width(utf8);
    int x = (OLED_WIDTH - w) / 2;
    display_text_cjk(x, y, utf8);
    return w;
}
