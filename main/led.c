#include "led.h"
#include "config.h"

#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"
#include "esp_log.h"

#include <string.h>

// WS2812 timing at 10 MHz resolution (1 tick = 0.1 us)
#define WS_T0H 3
#define WS_T0L 9
#define WS_T1H 9
#define WS_T1L 3
#define WS_RESET_TICKS 2000  // 200 us low

static const char *TAG = "led";
static rmt_channel_handle_t s_chan;
static rmt_encoder_handle_t s_copy_encoder;
static bool s_ready;

void led_init(void)
{
    if (s_ready) return;
    rmt_tx_channel_config_t chan_cfg = {
        .gpio_num = PIN_NEOPIXEL,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .mem_block_symbols = 64,
        .trans_queue_depth = 2,
    };
    if (rmt_new_tx_channel(&chan_cfg, &s_chan) != ESP_OK) {
        ESP_LOGW(TAG, "rmt tx channel failed, LED disabled");
        s_chan = NULL;
        return;
    }
    rmt_copy_encoder_config_t copy_cfg;
    memset(&copy_cfg, 0, sizeof(copy_cfg));
    if (rmt_new_copy_encoder(&copy_cfg, &s_copy_encoder) != ESP_OK) {
        ESP_LOGW(TAG, "rmt copy encoder failed");
        s_copy_encoder = NULL;
        if (rmt_del_channel(s_chan) != ESP_OK) ESP_LOGW(TAG, "rmt del channel failed");
        s_chan = NULL;
        return;
    }
    if (rmt_enable(s_chan) != ESP_OK) {
        ESP_LOGW(TAG, "rmt enable failed");
        if (rmt_del_encoder(s_copy_encoder) != ESP_OK) ESP_LOGW(TAG, "rmt del encoder failed");
        s_copy_encoder = NULL;
        if (rmt_del_channel(s_chan) != ESP_OK) ESP_LOGW(TAG, "rmt del channel failed");
        s_chan = NULL;
        return;
    }
    s_ready = true;
    led_set(0, 0, 0);
}

static inline rmt_symbol_word_t bit_symbol(bool one)
{
    rmt_symbol_word_t sym;
    sym.level0 = 1;
    sym.duration0 = one ? WS_T1H : WS_T0H;
    sym.level1 = 0;
    sym.duration1 = one ? WS_T1L : WS_T0L;
    return sym;
}

void led_set(uint8_t r, uint8_t g, uint8_t b)
{
    if (!s_ready) return;

    // GRB order for WS2812
    uint8_t data[3] = { g, r, b };
    rmt_symbol_word_t symbols[25];
    int idx = 0;
    for (int i = 0; i < 3; i++) {
        for (int bit = 7; bit >= 0; bit--) {
            symbols[idx++] = bit_symbol((data[i] >> bit) & 1);
        }
    }
    symbols[idx].level0 = 0;
    symbols[idx].duration0 = WS_RESET_TICKS;
    symbols[idx].level1 = 0;
    symbols[idx].duration1 = 0;
    idx++;

    rmt_transmit_config_t tx_cfg = {
        .loop_count = 0,
    };
    if (rmt_transmit(s_chan, s_copy_encoder, symbols, idx * sizeof(rmt_symbol_word_t), &tx_cfg) == ESP_OK) {
        rmt_tx_wait_all_done(s_chan, 50);
    }
}
