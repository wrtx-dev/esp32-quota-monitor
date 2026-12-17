#pragma once

#include <stdint.h>
#include "usage.h"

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

// Full screen splash with a 16px status title and an 8px subtitle.
void ui_message_screen(uint8_t lang, ui_msg_t msg, const char *sub);

// Provisioning (SoftAP) screen: SSID, password and portal IP.
void ui_portal_screen(void);

// OpenCode Go page: account title strip + three meters (5h, weekly, monthly).
void ui_usage_screen(uint8_t lang, const char *title, uint8_t index, uint8_t total,
                     const account_result_t *u);

// DeepSeek page: account title strip + total balance and granted/topped-up split.
void ui_deepseek_screen(uint8_t lang, const char *title, uint8_t index, uint8_t total,
                        const account_result_t *u);

// Error page for one account (keeps the account title strip).
void ui_error_from_usage(uint8_t lang, const char *title, uint8_t index, uint8_t total,
                         const account_result_t *u);
