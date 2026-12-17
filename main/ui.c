#include "ui.h"
#include "config.h"
#include "display.h"
#include "fonts_data.h"
#include "settings.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *kTitleZh[] = {
    [UI_MSG_CONNECTING] = "连接网络中",
    [UI_MSG_CONNECTED] = "已连接",
    [UI_MSG_PORTAL] = "配置模式",
    [UI_MSG_NO_NETWORK] = "等待网络",
    [UI_MSG_BAD_KEY] = "密钥无效",
    [UI_MSG_NO_KEY] = "需要密钥",
    [UI_MSG_NO_SUB] = "需要订阅",
    [UI_MSG_RATE_LIMIT] = "请求过快",
    [UI_MSG_SERVER_ERR] = "服务错误",
    [UI_MSG_NET_ERR] = "网络错误",
    [UI_MSG_DATA_ERR] = "数据错误",
};

static const char *kTitleEn[] = {
    [UI_MSG_CONNECTING] = "CONNECT",
    [UI_MSG_CONNECTED] = "ONLINE",
    [UI_MSG_PORTAL] = "SETUP AP",
    [UI_MSG_NO_NETWORK] = "NO WIFI",
    [UI_MSG_BAD_KEY] = "BAD KEY",
    [UI_MSG_NO_KEY] = "NO KEY",
    [UI_MSG_NO_SUB] = "NO SUB",
    [UI_MSG_RATE_LIMIT] = "TOO FAST",
    [UI_MSG_SERVER_ERR] = "HTTP ERR",
    [UI_MSG_NET_ERR] = "NET FAIL",
    [UI_MSG_DATA_ERR] = "DATA ERR",
};

// Draws the 8px top strip: account title on the left, "2/4" page index on the right.
static void draw_page_header(const char *title, uint8_t index, uint8_t total)
{
    int reserved = 0;
    if (total > 1) {
        char idx[8];
        snprintf(idx, sizeof(idx), "%u/%u", (unsigned)(index + 1), (unsigned)total);
        display_text_ascii_right(OLED_WIDTH - 1, 0, idx, 1);
        reserved = display_ascii_width(idx, 1) + 5;
    }

    char buf[ACC_NAME_LEN + 1];
    snprintf(buf, sizeof(buf), "%s", title && title[0] ? title : "");
    for (char *p = buf; *p; p++) {
        if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 'a' + 'A');
    }
    int len = (int)strlen(buf);
    int avail = OLED_WIDTH - reserved;
    while (len > 0 && display_ascii_width(buf, 1) > avail) {
        buf[--len] = '\0';
    }
    if (len > 0) display_text_ascii(0, 0, buf, 1);
}

static void draw_title(uint8_t lang, const char *zh, const char *en, int y, const char *sub)
{
    if (lang == LANG_ZH) {
        display_text_cjk_centered(y, zh);
    } else {
        // English titles use the 12px font, vertically centred in the 16px slot
        display_text_ascii_12_centered(y + 2, en);
    }
    if (sub && sub[0]) {
        display_text_ascii_centered(48, sub, 1);
    }
}

void ui_message_screen(uint8_t lang, ui_msg_t msg, const char *sub)
{
    display_clear();
    display_text_ascii_centered(4, "OPENCODE GO", 1);
    draw_title(lang, kTitleZh[msg], kTitleEn[msg], 22, sub);
    display_flush();
}

void ui_portal_screen(void)
{
    display_clear();
    display_text_ascii_centered(2, "OPENCODE GO", 1);
    settings_t cfg;
    settings_get(&cfg);
    if (cfg.lang == LANG_ZH) {
        display_text_cjk_centered(15, "配置模式");
    } else {
        display_text_ascii_12_centered(18, "SETUP AP");
    }
    display_text_ascii_centered(36, AP_SSID, 1);
    char pw[24];
    snprintf(pw, sizeof(pw), "PW %s", AP_PASS);
    display_text_ascii_centered(45, pw, 1);
    display_text_ascii_centered(54, "192.168.4.1", 1);
    display_flush();
}

static void format_duration(time_t resets_at, char *out, size_t n)
{
    time_t now = time(NULL);
    if (resets_at == 0 || now < 1700000000) {
        snprintf(out, n, "--");
        return;
    }
    long d = (long)(resets_at - now);
    if (d < 0) d = 0;
    if (d >= 86400) {
        snprintf(out, n, "%ldd%ldh", d / 86400, (d % 86400) / 3600);
    } else if (d >= 3600) {
        snprintf(out, n, "%ldh%ldm", d / 3600, (d % 3600) / 60);
    } else {
        snprintf(out, n, "%ldm%lds", d / 60, d % 60);
    }
}

static void format_countdown(const usage_meter_t *m, char *out, size_t n)
{
    if (m->limited) {
        snprintf(out, n, "MAX");
        return;
    }
    format_duration(m->resets_at, out, n);
}

static int draw_row_label(uint8_t lang, int row, int y)
{
    static const char *kZh[] = { "5时", "本周", "本月" };
    static const char *kEn[] = { "5H", "WEEK", "MONTH" };
    if (lang == LANG_ZH) {
        if (row == 0) {
            int w = display_text_ascii_12(0, y + 4, "5");
            display_text_cjk(w + 1, y, "时");
            return w + 1 + FONT_CJK_SIZE;
        }
        return display_text_cjk(0, y, kZh[row]);
    }
    display_text_ascii(0, y + 4, kEn[row], 1);
    return display_ascii_width(kEn[row], 1);
}

static void draw_meter_row(uint8_t lang, int row, int y, const usage_meter_t *m)
{
    int label_end = draw_row_label(lang, row, y);

    char pct[8];
    snprintf(pct, sizeof(pct), "%d%%", m->percent);
    // Percent stays at 12px, bottom aligned with the 16px row label.
    int pct_x = display_text_ascii_12_right(OLED_WIDTH - 1, y + 4, pct);

    char cd[16];
    format_countdown(m, cd, sizeof(cd));
    int cd_w = display_ascii_width(cd, 1);
    int cd_x = pct_x - 4 - cd_w;
    if (cd_x >= label_end + 1) {
        display_text_ascii(cd_x, y + 7, cd, 1);
    }

    // Meter bar: 3px tall (1px outline + 1px inner fill).
    display_rect(0, y + 16, OLED_WIDTH, 3, true);
    int inner_w = OLED_WIDTH - 2;
    int filled = (m->percent * inner_w + 50) / 100;
    if (filled > inner_w) filled = inner_w;
    if (filled > 0) {
        display_fill_rect(1, y + 17, filled, 1, true);
    }
}

// Rows occupy 19px each with the 8px header strip on top: 7 + 3 * 19 = 64.
#define ROW0_Y 7
#define ROW1_Y 26
#define ROW2_Y 45

static bool meter_maxed(const usage_meter_t *m)
{
    return m->limited || m->percent >= 100;
}

// When any quota window is exhausted the 5h/weekly meters are pointless:
// show the "limit reached" screen with the time until quota is usable again.
// Returns true when the limit screen was drawn.
static bool draw_limit_screen(uint8_t lang, const account_result_t *u)
{
    bool maxed = meter_maxed(&u->rolling) || meter_maxed(&u->weekly) ||
                 meter_maxed(&u->monthly);
    if (!maxed) return false;

    // Quota is usable again once every exhausted window has reset -> latest reset.
    time_t reset_at = 0;
    if (meter_maxed(&u->rolling) && u->rolling.resets_at > reset_at)
        reset_at = u->rolling.resets_at;
    if (meter_maxed(&u->weekly) && u->weekly.resets_at > reset_at)
        reset_at = u->weekly.resets_at;
    if (meter_maxed(&u->monthly) && u->monthly.resets_at > reset_at)
        reset_at = u->monthly.resets_at;

    // Ink bounds: header occupies rows 0..6, CJK glyph ink stays in box rows
    // 1..14, 16px digits ink 14 rows. Keep >=2px blank rows between elements.
    if (lang == LANG_ZH) {
        display_text_cjk_centered(10, "已限流");  // ink 11..24
    } else {
        display_text_ascii_12_centered(13, "LIMITED");  // ink 13..23
    }

    char cd[16];
    format_duration(reset_at, cd, sizeof(cd));
    display_text_ascii_centered(27, cd, 2);  // ink 27..40

    if (lang == LANG_ZH) {
        display_text_cjk_centered(45, "后重置");  // ink 46..59
    } else {
        display_text_ascii_centered(50, "TO RESET", 1);  // ink 50..56
    }
    return true;
}

void ui_usage_screen(uint8_t lang, const char *title, uint8_t index, uint8_t total,
                     const account_result_t *u)
{
    display_clear();
    draw_page_header(title, index, total);
    if (!draw_limit_screen(lang, u)) {
        draw_meter_row(lang, 0, ROW0_Y, &u->rolling);
        draw_meter_row(lang, 1, ROW1_Y, &u->weekly);
        draw_meter_row(lang, 2, ROW2_Y, &u->monthly);
    }
    display_flush();
}

static void draw_ds_row(uint8_t lang, int y, const char *zh, const char *en, double value)
{
    if (lang == LANG_ZH) {
        display_text_cjk(2, y, zh);
    } else {
        display_text_ascii(2, y + 4, en, 1);
    }
    char buf[24];
    snprintf(buf, sizeof(buf), "%.2f", value);
    display_text_ascii_12_right(OLED_WIDTH - 1, y + 4, buf);
}

void ui_deepseek_screen(uint8_t lang, const char *title, uint8_t index, uint8_t total,
                        const account_result_t *u)
{
    display_clear();
    draw_page_header(title, index, total);

    if (!u->ds_available) {
        display_text_ascii_centered(14, "UNAVAILABLE", 1);
    } else {
        char amt[24];
        snprintf(amt, sizeof(amt), "%.2f", u->ds_total);
        const char *cur = u->ds_currency[0] ? u->ds_currency : "CNY";
        int gap = 5;
        int cur_w = display_ascii_width(cur, 1);
        int scale = 2;
        int amt_w = display_ascii_width(amt, scale);
        if (amt_w + gap + cur_w > OLED_WIDTH - 2) {
            scale = 1;
            amt_w = display_ascii_width(amt, scale);
        }
        int total_w = amt_w + gap + cur_w;
        int x0 = (OLED_WIDTH - total_w) / 2;
        if (x0 < 0) x0 = 0;
        display_text_ascii(x0, 10, amt, scale);
        display_text_ascii(x0 + amt_w + gap, 14, cur, 1);
    }

    draw_ds_row(lang, 31, "赠金", "GRANT", u->ds_granted);
    draw_ds_row(lang, 47, "充值", "TOPUP", u->ds_topped);
    display_flush();
}

void ui_error_from_usage(uint8_t lang, const char *title, uint8_t index, uint8_t total,
                         const account_result_t *u)
{
    char sub[24] = "";
    ui_msg_t msg;
    switch (u->err) {
    case USAGE_ERR_401:
        msg = UI_MSG_BAD_KEY;
        snprintf(sub, sizeof(sub), "HTTP 401");
        break;
    case USAGE_ERR_403:
        msg = UI_MSG_NO_SUB;
        snprintf(sub, sizeof(sub), "HTTP 403");
        break;
    case USAGE_ERR_429:
        msg = UI_MSG_RATE_LIMIT;
        snprintf(sub, sizeof(sub), "HTTP 429");
        break;
    case USAGE_ERR_HTTP:
        msg = UI_MSG_SERVER_ERR;
        snprintf(sub, sizeof(sub), "HTTP %d", u->http_status);
        break;
    case USAGE_ERR_PARSE:
        msg = UI_MSG_DATA_ERR;
        snprintf(sub, sizeof(sub), "bad response");
        break;
    case USAGE_ERR_NET:
    default:
        msg = UI_MSG_NET_ERR;
        snprintf(sub, sizeof(sub), "retrying");
        break;
    }

    display_clear();
    draw_page_header(title, index, total);
    draw_title(lang, kTitleZh[msg], kTitleEn[msg], 22, sub);
    display_flush();
}
