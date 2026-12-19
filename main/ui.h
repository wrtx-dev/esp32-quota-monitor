#pragma once

#include <stdint.h>
#include "usage.h"
#include "settings.h"

typedef enum {
    UI_MSG_CONNECTING = 0,
    UI_MSG_CONNECTED,
    UI_MSG_PORTAL,
    UI_MSG_NO_NETWORK,
    UI_MSG_BAD_KEY,
    UI_MSG_NO_KEY,
    UI_MSG_NO_SUB,
    UI_MSG_RATE_LIMIT,
    UI_MSG_SERVER_ERR,
    UI_MSG_NET_ERR,
    UI_MSG_DATA_ERR,
} ui_msg_t;

// Rolling history used for the trend sparkline / depletion prediction.
typedef struct {
    int32_t value;   // OpenCode: highest percent * 100 (0..10000); DeepSeek: balance in cents
    uint32_t ts;     // unix seconds, 0 when time was not synced
} hist_sample_t;

#define HIST_LEN 36
typedef struct {
    hist_sample_t s[HIST_LEN];
    uint8_t head;   // next write index
    uint8_t count;
} history_t;

// Full screen splash with a 16px status title and an 8px subtitle.
void ui_message_screen(uint8_t lang, ui_msg_t msg, const char *sub);

// Provisioning (SoftAP) screen: SSID, password and portal IP.
void ui_portal_screen(const char *ap_ssid);

// OTA update notice screen showing the new version and release age in days.
void ui_ota_screen(uint8_t lang, const char *new_version, int days);

// Standby clock: date, big 24px time and a one-line summary.
void ui_clock_screen(int tz_offset, const char *summary);

// Overview page listing every account (title strip uses page_no + 1 / page_total).
void ui_summary_screen(uint8_t lang, const settings_t *cfg, const account_result_t *results,
                       uint8_t page_no, uint8_t page_total);

// OpenCode Go page: account title strip + selected meter rows (DISP_FLAG_ROLLING/
// WEEKLY/MONTHLY; rows are vertically centred when fewer than three are enabled).
void ui_usage_screen(uint8_t lang, const char *title, uint8_t page_no, uint8_t page_total,
                     const account_result_t *u, uint8_t display_flags);

// DeepSeek page: account title strip + total balance and optional granted/topped-up split.
void ui_deepseek_screen(uint8_t lang, const char *title, uint8_t page_no, uint8_t page_total,
                        const account_result_t *u, uint8_t display_flags);

// Trend page: sparkline, current value and depletion prediction.
void ui_trend_screen(uint8_t lang, const char *title, uint8_t page_no, uint8_t page_total,
                     uint8_t type, const account_result_t *u, const history_t *hist);

// Error page for one account (keeps the account title strip).
void ui_error_from_usage(uint8_t lang, const char *title, uint8_t page_no, uint8_t page_total,
                         const account_result_t *u);
