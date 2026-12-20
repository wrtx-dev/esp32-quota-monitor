#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

// Initialises the SSD1306 on the given I2C address and GPIO pins
// (VCC/GND are wired to 3V3/GND and are not configurable).
esp_err_t display_init(uint8_t addr, int sda_pin, int scl_pin);
// I2C address actually in use after a successful display_init() (may differ
// from the configured address when auto-detection found the panel elsewhere).
uint8_t display_i2c_addr(void);

void display_clear(void);
void display_flush(void);

// Panel control: display off/on including charge pump (off: 0xAE + 0x8D 0x10,
// on: 0x8D 0x14 + 0xAF; GDDRAM/contrast retained) and contrast (0x81).
void display_set_power(bool on);
bool display_is_powered(void);
void display_set_contrast(uint8_t contrast);
// Rotate the whole panel 180 degrees using SSD1306 segment/COM remap commands.
void display_set_flip(bool flip);

// Page transition animation: draw the next screen into the off-screen buffer
// with display_alt_begin(), then call display_alt_slide() to slide it in
// from the right over the currently visible frame.
void display_alt_begin(void);
void display_alt_slide(int steps, int step_delay_ms);

void display_pixel(int x, int y, bool on);
void display_fill_rect(int x, int y, int w, int h, bool on);
void display_rect(int x, int y, int w, int h, bool on);

// Monospaced ASCII text (8x8 cells, fixed 8*scale advance). Returns the drawn width in pixels.
int display_ascii_width(const char *s, int scale);
int display_text_ascii(int x, int y, const char *s, int scale);
int display_text_ascii_centered(int y, const char *s, int scale);
// Right-aligns text so that it ends at x_right (inclusive). Returns start x.
int display_text_ascii_right(int x_right, int y, const char *s, int scale);

// Monospaced 12px ASCII text (8x8 cell upscaled 1.5x, fixed 12px advance).
int display_text_ascii_12_width(const char *s);
int display_text_ascii_12(int x, int y, const char *s);
int display_text_ascii_12_centered(int y, const char *s);
int display_text_ascii_12_right(int x_right, int y, const char *s);

// 16x16 CJK text (subset of glyphs, see tools/gen_fonts.py).
int display_text_cjk_width(const char *utf8);
int display_text_cjk(int x, int y, const char *utf8);
int display_text_cjk_centered(int y, const char *utf8);
