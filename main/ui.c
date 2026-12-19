#include "ui.h"
#include "config.h"
#include "display.h"
#include "fonts_data.h"
#include "settings.h"

#include <stdio.h>
#include <stdlib.h>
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

// ---------------------------------------------------------------------------
// Shared drawing helpers
// ---------------------------------------------------------------------------

static int utf8_char_len(unsigned char c)
{
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

// Returns the UTF-8 sequence length only when all continuation bytes are
// present and valid; malformed or truncated sequences are treated as 1 byte.
static int utf8_seq_len(const unsigned char *p)
{
    int l = utf8_char_len(*p);
    for (int i = 1; i < l; i++) {
        if (p[i] == '\0' || (p[i] & 0xC0) != 0x80) return 1;
    }
    return l;
}

// Draws a mixed line: ASCII bytes use the 12px font (baseline aligned), CJK
// code points use 16x16 glyphs. Centred horizontally, box top at y (16px tall).
// Falls back to the 8px ASCII font when the line would not fit in 128px.
static void draw_mixed_centered(int y, const char *s)
{
    if (!s) return;
    int w12 = 0, w8 = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        if (*p < 0x80) { w12 += 12; w8 += 8; p++; }
        else { int l = utf8_seq_len(p); w12 += 16; w8 += 16; p += l; }
    }
    bool small = (w12 > OLED_WIDTH - 2);
    int w = small ? w8 : w12;
    int x = (OLED_WIDTH - w) / 2;
    if (x < 0) x = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        if (*p < 0x80) {
            char t[2] = { (char)*p, 0 };
            if (small) {
                display_text_ascii(x, y + 8, t, 1);
                x += 8;
            } else {
                display_text_ascii_12(x, y + 4, t);
                x += 12;
            }
            p++;
        } else {
            int l = utf8_seq_len(p);
            char t[5] = { 0 };
            for (int i = 0; i < l; i++) t[i] = (char)p[i];
            display_text_cjk(x, y, t);
            x += 16;
            p += l;
        }
    }
}

static void draw_line(int x0, int y0, int x1, int y1)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (1) {
        display_pixel(x0, y0, true);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static int max_percent(const account_result_t *r)
{
    int p = r->rolling.percent;
    if (r->weekly.percent > p) p = r->weekly.percent;
    if (r->monthly.percent > p) p = r->monthly.percent;
    return p;
}

static bool any_maxed(const account_result_t *r)
{
    return r->rolling.limited || r->rolling.percent >= 100 ||
           r->weekly.limited || r->weekly.percent >= 100 ||
           r->monthly.limited || r->monthly.percent >= 100;
}

// Latest reset time among exhausted windows.
static time_t maxed_reset_at(const account_result_t *r)
{
    time_t t = 0;
    if ((r->rolling.limited || r->rolling.percent >= 100) && r->rolling.resets_at > t)
        t = r->rolling.resets_at;
    if ((r->weekly.limited || r->weekly.percent >= 100) && r->weekly.resets_at > t)
        t = r->weekly.resets_at;
    if ((r->monthly.limited || r->monthly.percent >= 100) && r->monthly.resets_at > t)
        t = r->monthly.resets_at;
    return t;
}

static void short_err(const account_result_t *r, char *out, size_t n)
{
    switch (r->err) {
    case USAGE_ERR_401: snprintf(out, n, "401"); break;
    case USAGE_ERR_403: snprintf(out, n, "403"); break;
    case USAGE_ERR_429: snprintf(out, n, "429"); break;
    case USAGE_ERR_HTTP: snprintf(out, n, "HTTP %d", r->http_status); break;
    case USAGE_ERR_NET: snprintf(out, n, "NET"); break;
    case USAGE_ERR_PARSE: snprintf(out, n, "PARSE"); break;
    default: snprintf(out, n, "--"); break;
    }
}

static void format_duration_secs(int64_t d, char *out, size_t n)
{
    if (d < 0) d = 0;
    if (d >= 1000LL * 86400) {
        snprintf(out, n, ">999d");
        return;
    }
    if (d >= 86400) {
        snprintf(out, n, "%lldd%lldh", (long long)(d / 86400), (long long)((d % 86400) / 3600));
    } else if (d >= 3600) {
        snprintf(out, n, "%lldh%lldm", (long long)(d / 3600), (long long)((d % 3600) / 60));
    } else {
        snprintf(out, n, "%lldm%llds", (long long)(d / 60), (long long)(d % 60));
    }
}

static void format_duration(time_t resets_at, char *out, size_t n)
{
    time_t now = time(NULL);
    if (resets_at == 0 || now < 1700000000) {
        snprintf(out, n, "--");
        return;
    }
    int64_t d = (int64_t)(resets_at - now);
    format_duration_secs(d, out, n);
}

static void format_countdown(const usage_meter_t *m, char *out, size_t n)
{
    if (m->limited) {
        snprintf(out, n, "MAX");
        return;
    }
    format_duration(m->resets_at, out, n);
}

// Draws the 8px top strip: account title on the left, "2/4" page index on the right.
static void draw_page_header(const char *title, uint8_t page_no, uint8_t page_total)
{
    int reserved = 0;
    if (page_total > 1) {
        char idx[8];
        snprintf(idx, sizeof(idx), "%u/%u", (unsigned)(page_no + 1), (unsigned)page_total);
        display_text_ascii_right(OLED_WIDTH - 1, 0, idx, 1);
        reserved = display_ascii_width(idx, 1) + 5;
    }

    char buf[ACC_NAME_LEN + 1];
    snprintf(buf, sizeof(buf), "%s", title && title[0] ? title : "");
    for (char *p = buf; *p; p++) {
        if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 'a' + 'A');
        // Header ink must stay in rows 0..6; remap glyphs with row-7 ink.
        else if (*p == '_') *p = '-';
        else if (*p == ',') *p = '.';
        else if (*p == ';') *p = ':';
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
        // Keep the subtitle (e.g. SSID, max 32 bytes) within the 128px width.
        char subbuf[16];
        snprintf(subbuf, sizeof(subbuf), "%.15s", sub);
        display_text_ascii_centered(48, subbuf, 1);
    }
}

// ---------------------------------------------------------------------------
// Message / provisioning / clock screens
// ---------------------------------------------------------------------------

void ui_message_screen(uint8_t lang, ui_msg_t msg, const char *sub)
{
    display_clear();
    display_text_ascii_centered(4, "OPENCODE GO", 1);
    draw_title(lang, kTitleZh[msg], kTitleEn[msg], 22, sub);
    display_flush();
}

void ui_portal_screen(const char *ap_ssid)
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
    display_text_ascii_centered(36, ap_ssid, 1);
    char pw[24];
    snprintf(pw, sizeof(pw), "PW %s", AP_PASS);
    display_text_ascii_centered(45, pw, 1);
    display_text_ascii_centered(54, "192.168.4.1", 1);
    display_flush();
}

void ui_clock_screen(int tz_offset, const char *summary)
{
    display_clear();
    time_t now = time(NULL);
    char date[32];
    char clk[8];
    static const char *wd[] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };

    if (now < 1700000000) {
        snprintf(clk, sizeof(clk), "--:--");
        snprintf(date, sizeof(date), "---- -- --");
    } else {
        time_t local = now + (time_t)tz_offset * 3600;
        struct tm tm;
        gmtime_r(&local, &tm);
        snprintf(clk, sizeof(clk), "%02d:%02d", tm.tm_hour, tm.tm_min);
        snprintf(date, sizeof(date), "%04d-%02d-%02d %s",
                 tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, wd[tm.tm_wday % 7]);
    }

    display_text_ascii_centered(4, date, 1);          // ink 4..10
    display_text_ascii_centered(16, clk, 3);          // 24px cells, ink 16..36
    for (int x = 8; x < OLED_WIDTH - 8; x++) {
        display_pixel(x, 39, true);
    }
    if (summary && summary[0]) {
        char line[16];
        snprintf(line, sizeof(line), "%.15s", summary);
        display_text_ascii_centered(46, line, 1);  // ink 46..52
    }
    display_flush();
}

void ui_ota_screen(uint8_t lang, const char *new_version, int days)
{
    display_clear();
    display_text_ascii_12_centered(3, "OTA UPDATE");

    char ver[32];
    if (new_version && new_version[0]) {
        if (new_version[0] == 'v' || new_version[0] == 'V')
            snprintf(ver, sizeof(ver), "%s", new_version);
        else
            snprintf(ver, sizeof(ver), "v%s", new_version);
    } else {
        snprintf(ver, sizeof(ver), "v?");
    }
    if (display_ascii_width(ver, 2) <= OLED_WIDTH - 2) {
        display_text_ascii_centered(16, ver, 2);
    } else {
        display_text_ascii_centered(20, ver, 1);
    }

    char line[40];
    if (lang == LANG_ZH) {
        snprintf(line, sizeof(line), "已发布 %d 天", days < 0 ? 0 : days);
        draw_mixed_centered(30, line);
        display_text_cjk_centered(46, "网页升级");
    } else {
        snprintf(line, sizeof(line), "%d DAYS AGO", days < 0 ? 0 : days);
        draw_mixed_centered(30, line);
        display_text_ascii_centered(52, "WEB UI TO UPDATE", 1);
    }
    display_flush();
}

// ---------------------------------------------------------------------------
// Overview page
// ---------------------------------------------------------------------------

void ui_summary_screen(uint8_t lang, const settings_t *cfg, const account_result_t *results,
                       uint8_t page_no, uint8_t page_total)
{
    (void)lang;
    display_clear();
    draw_page_header("OVERVIEW", page_no, page_total);

    uint8_t n = cfg->account_count;
    if (n > MAX_ACCOUNTS) n = MAX_ACCOUNTS;
    for (uint8_t i = 0; i < n; i++) {
        int y = 8 + i * 9;
        const account_t *acc = &cfg->accounts[i];
        const account_result_t *r = &results[i];

        char val[16];
        if (r->err != USAGE_OK) {
            short_err(r, val, sizeof(val));
        } else if (acc->type == ACC_TYPE_DEEPSEEK) {
            if (!r->ds_available) snprintf(val, sizeof(val), "N/A");
            else snprintf(val, sizeof(val), "%.2f", r->ds_total);
        } else {
            if (any_maxed(r)) snprintf(val, sizeof(val), "MAX");
            else snprintf(val, sizeof(val), "%d%%", max_percent(r));
        }

        char name[ACC_NAME_LEN + 1];
        snprintf(name, sizeof(name), "%s", acc->name);
        for (char *p = name; *p; p++) {
            if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 'a' + 'A');
        }
        int val_w = display_ascii_width(val, 1);
        int avail = OLED_WIDTH - val_w - 4;
        int len = (int)strlen(name);
        while (len > 0 && len * 8 > avail) name[--len] = '\0';

        display_text_ascii(0, y, name, 1);
        display_text_ascii_right(OLED_WIDTH - 1, y, val, 1);
    }
    display_flush();
}

// ---------------------------------------------------------------------------
// OpenCode Go page
// ---------------------------------------------------------------------------

// meter_id: 0 = 5-hour window, 1 = weekly, 2 = monthly
static int draw_row_label(uint8_t lang, int meter_id, int y)
{
    static const char *kZh[] = { "5时", "本周", "本月" };
    static const char *kEn[] = { "5H", "WEEK", "MONTH" };
    if (lang == LANG_ZH) {
        if (meter_id == 0) {
            int w = display_text_ascii_12(0, y + 4, "5");
            display_text_cjk(w + 1, y, "时");
            return w + 1 + FONT_CJK_SIZE;
        }
        return display_text_cjk(0, y, kZh[meter_id]);
    }
    display_text_ascii(0, y + 4, kEn[meter_id], 1);
    return display_ascii_width(kEn[meter_id], 1);
}

static void draw_meter_row(uint8_t lang, int meter_id, int y, const usage_meter_t *m)
{
    int label_end = draw_row_label(lang, meter_id, y);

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

static bool draw_limit_screen(uint8_t lang, const account_result_t *u)
{
    if (!any_maxed(u)) return false;

    time_t reset_at = maxed_reset_at(u);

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

// Rows occupy 19px each inside the 57px area below the 8px header strip.
void ui_usage_screen(uint8_t lang, const char *title, uint8_t page_no, uint8_t page_total,
                     const account_result_t *u, uint8_t display_flags)
{
    display_clear();
    draw_page_header(title, page_no, page_total);
    if (draw_limit_screen(lang, u)) {
        display_flush();
        return;
    }

    int ids[3];
    int n = 0;
    if (display_flags & DISP_FLAG_ROLLING) ids[n++] = 0;
    if (display_flags & DISP_FLAG_WEEKLY) ids[n++] = 1;
    if (display_flags & DISP_FLAG_MONTHLY) ids[n++] = 2;
    if (n == 0) {
        ids[0] = 0; ids[1] = 1; ids[2] = 2; n = 3;
    }
    const usage_meter_t *ms[3] = { &u->rolling, &u->weekly, &u->monthly };
    int y0 = 7 + (57 - n * 19) / 2;  // 57px available below the header strip
    for (int i = 0; i < n; i++) {
        draw_meter_row(lang, ids[i], y0 + i * 19, ms[ids[i]]);
    }
    display_flush();
}

// ---------------------------------------------------------------------------
// DeepSeek page
// ---------------------------------------------------------------------------

static void draw_ds_row(uint8_t lang, int y, const char *zh, const char *en, double value)
{
    int label_end;
    if (lang == LANG_ZH) {
        display_text_cjk(2, y, zh);
        label_end = 2 + display_text_cjk_width(zh);
    } else {
        display_text_ascii(2, y + 4, en, 1);
        label_end = 2 + display_ascii_width(en, 1);
    }
    char buf[32];
    snprintf(buf, sizeof(buf), "%.2f", value);
    int x_right = OLED_WIDTH - 1;
    int avail = x_right - label_end;  // px usable between label and right edge
    if (avail < 1) avail = 1;
    if (display_text_ascii_12_width(buf) <= avail) {
        display_text_ascii_12_right(x_right, y + 4, buf);
    } else {
        // Fall back to the 8px font; truncate leading digits if still too wide.
        int max_chars = avail / 8;
        if (max_chars < 1) max_chars = 1;
        if ((int)strlen(buf) > max_chars) {
            buf[max_chars] = '\0';
            if (max_chars > 1) buf[max_chars - 1] = '~';
        }
        display_text_ascii_right(x_right, y + 4, buf, 1);
    }
}

void ui_deepseek_screen(uint8_t lang, const char *title, uint8_t page_no, uint8_t page_total,
                        const account_result_t *u, uint8_t display_flags)
{
    display_clear();
    draw_page_header(title, page_no, page_total);

    bool show_break = (display_flags & DISP_FLAG_DS_BREAK) != 0;
    int y_amt = show_break ? 10 : 24;

    if (!u->ds_available) {
        display_text_ascii_centered(show_break ? 20 : 28, "UNAVAILABLE", 1);
    } else {
        char amt[24];
        snprintf(amt, sizeof(amt), "%.2f", u->ds_total);
        char curbuf[sizeof(u->ds_currency)];
        snprintf(curbuf, sizeof(curbuf), "%s", u->ds_currency[0] ? u->ds_currency : "CNY");
        const char *cur = curbuf;
        int gap = 5;
        int cur_w = display_ascii_width(cur, 1);
        int scale = 2;
        int amt_w = display_ascii_width(amt, scale);
        if (amt_w + gap + cur_w > OLED_WIDTH - 2) {
            scale = 1;
            amt_w = display_ascii_width(amt, scale);
            // Still too wide at 8px: truncate amount and/or currency to fit 126px.
            int max_amt_w = OLED_WIDTH - 2 - gap - 8;
            if (amt_w > max_amt_w) {
                int maxc = max_amt_w / 8;
                if (maxc < 1) maxc = 1;
                if ((int)strlen(amt) > maxc) {
                    amt[maxc] = '\0';
                    if (maxc > 1) amt[maxc - 1] = '~';
                }
                amt_w = display_ascii_width(amt, scale);
            }
            int maxc = (OLED_WIDTH - 2 - amt_w - gap) / 8;
            if (maxc < 1) maxc = 1;
            if ((int)strlen(curbuf) > maxc) {
                curbuf[maxc] = '\0';
                if (maxc > 1) curbuf[maxc - 1] = '~';
            }
            cur_w = display_ascii_width(curbuf, 1);
        }
        int total_w = amt_w + gap + cur_w;
        int x0 = (OLED_WIDTH - total_w) / 2;
        if (x0 < 0) x0 = 0;
        display_text_ascii(x0, y_amt, amt, scale);
        display_text_ascii(x0 + amt_w + gap, y_amt + 4, cur, 1);
    }

    if (show_break) {
        draw_ds_row(lang, 31, "赠金", "GRANT", u->ds_granted);
        draw_ds_row(lang, 47, "充值", "TOPUP", u->ds_topped);
    }
    display_flush();
}

// ---------------------------------------------------------------------------
// Trend page (sparkline + depletion prediction)
// ---------------------------------------------------------------------------

static hist_sample_t hist_at(const history_t *h, int i)
{
    int start = (h->head + HIST_LEN - h->count) % HIST_LEN;
    return h->s[(start + i) % HIST_LEN];
}

#define TREND_MIN_SPAN_SEC 60

void ui_trend_screen(uint8_t lang, const char *title, uint8_t page_no, uint8_t page_total,
                     uint8_t type, const account_result_t *u, const history_t *hist)
{
    display_clear();
    draw_page_header(title, page_no, page_total);

    // Chart frame: x 1..126, y 9..34; plot area x 4..123, y 11..32.
    display_rect(1, 9, 126, 26, true);
    const int x0 = 4, x1 = 123, y0 = 11, y1 = 32;

    int n = hist ? (int)hist->count : 0;
    if (n > HIST_LEN) n = HIST_LEN;

    char val[24] = "--";
    char pred_zh[40] = "";
    char pred_en[40] = "";
    bool pred_mixed = false;  // true: pred_zh drawn with mixed 12/16px font

    if (u->err != USAGE_OK) {
        short_err(u, val, sizeof(val));
        if (u->err == USAGE_ERR_NET) {
            // keep "--" prediction
        }
    } else if (type == ACC_TYPE_DEEPSEEK) {
        if (!u->ds_available) {
            snprintf(val, sizeof(val), "UNAVAILABLE");
            snprintf(pred_zh, sizeof(pred_zh), "不可用");
            snprintf(pred_en, sizeof(pred_en), "UNAVAILABLE");
            pred_mixed = true;
        } else {
            snprintf(val, sizeof(val), "%.2f %s", u->ds_total,
                     u->ds_currency[0] ? u->ds_currency : "CNY");
            if (n >= 2) {
                hist_sample_t a = hist_at(hist, 0);
                hist_sample_t b = hist_at(hist, n - 1);
                int64_t span = (int64_t)b.ts - (int64_t)a.ts;
                if (a.ts >= 1700000000 && span >= TREND_MIN_SPAN_SEC) {
                    int64_t drop = (int64_t)a.value - (int64_t)b.value;
                    if (drop > 0 && b.value >= 0) {
                        int64_t secs = (int64_t)b.value * span / drop;
                        if (secs < 0) secs = 0;
                        char dur[24];
                        format_duration_secs(secs, dur, sizeof(dur));
                        snprintf(pred_zh, sizeof(pred_zh), "%s后耗尽", dur);
                        snprintf(pred_en, sizeof(pred_en), "EMPTY IN %s", dur);
                        pred_mixed = true;
                    } else {
                        snprintf(pred_zh, sizeof(pred_zh), "不会耗尽");
                        snprintf(pred_en, sizeof(pred_en), "STABLE");
                        pred_mixed = true;
                    }
                }
            }
        }
    } else {
        // OpenCode Go
        if (any_maxed(u)) {
            char dur[16];
            format_duration(maxed_reset_at(u), dur, sizeof(dur));
            snprintf(val, sizeof(val), "MAX");
            snprintf(pred_zh, sizeof(pred_zh), "%s后重置", dur);
            snprintf(pred_en, sizeof(pred_en), "RESETS IN %s", dur);
            pred_mixed = true;
        } else {
            snprintf(val, sizeof(val), "%d%%", max_percent(u));
            if (n >= 2) {
                hist_sample_t a = hist_at(hist, 0);
                hist_sample_t b = hist_at(hist, n - 1);
                int64_t span = (int64_t)b.ts - (int64_t)a.ts;
                int64_t delta = (int64_t)b.value - (int64_t)a.value;
                if (a.ts >= 1700000000 && span >= TREND_MIN_SPAN_SEC && b.value >= 0) {
                    if (delta > 0) {
                        int64_t remaining = (int64_t)10000 - b.value;
                        if (remaining < 0) remaining = 0;
                        int64_t secs = remaining * span / delta;
                        // Reset time of the window that currently has the highest usage.
                        time_t reset_at = u->rolling.resets_at;
                        int best = u->rolling.percent;
                        if (u->weekly.percent >= best) { best = u->weekly.percent; reset_at = u->weekly.resets_at; }
                        if (u->monthly.percent >= best) { reset_at = u->monthly.resets_at; }
                        time_t now = time(NULL);
                        if (reset_at > now) {
                            int64_t until_reset = (int64_t)(reset_at - now);
                            if (secs < until_reset) {
                                char dur[24];
                                format_duration_secs(secs, dur, sizeof(dur));
                                snprintf(pred_zh, sizeof(pred_zh), "%s后耗尽", dur);
                                snprintf(pred_en, sizeof(pred_en), "FULL IN %s", dur);
                            } else {
                                snprintf(pred_zh, sizeof(pred_zh), "不会耗尽");
                                snprintf(pred_en, sizeof(pred_en), "OK BEFORE RESET");
                            }
                            pred_mixed = true;
                        }
                    } else {
                        snprintf(pred_zh, sizeof(pred_zh), "不会耗尽");
                        snprintf(pred_en, sizeof(pred_en), "OK BEFORE RESET");
                        pred_mixed = true;
                    }
                }
            }
        }
    }

    // Draw sparkline when we have data and the fetch is healthy.
    if (u->err == USAGE_OK && n > 0) {
        int64_t lo = 0, hi = 10000;
        if (type == ACC_TYPE_DEEPSEEK) {
            int32_t vmin = hist_at(hist, 0).value;
            int32_t vmax = vmin;
            for (int i = 1; i < n; i++) {
                int32_t v = hist_at(hist, i).value;
                if (v < vmin) vmin = v;
                if (v > vmax) vmax = v;
            }
            int64_t span = (int64_t)vmax - (int64_t)vmin;
            int64_t pad = span > 0 ? span / 10
                                   : ((int64_t)vmax / 20 > 0 ? (int64_t)vmax / 20 : 100);
            lo = (int64_t)vmin - pad;
            if (lo < 0) lo = 0;
            hi = (int64_t)vmax + pad;
            if (hi <= lo) hi = lo + 1;
        }

        int px = 0, py = 0;
        for (int i = 0; i < n; i++) {
            int64_t v = hist_at(hist, i).value;
            if (v < lo) v = lo;
            if (v > hi) v = hi;
            int x = x0 + i * (x1 - x0) / (HIST_LEN - 1);
            int y = y1 - (int)(((v - lo) * (y1 - y0)) / (hi - lo));
            if (y < y0) y = y0;
            if (y > y1) y = y1;
            if (i > 0) draw_line(px, py, x, y);
            px = x;
            py = y;
        }
        // Highlight the latest sample.
        display_fill_rect(px - 1, py - 1, 2, 2, true);
    }

    // Current value line (12px, falls back to 8px when too wide).
    int val_w = display_ascii_width(val, 2);
    if (val_w <= OLED_WIDTH - 4) {
        display_text_ascii_12_centered(36, val);
    } else {
        display_text_ascii_centered(38, val, 1);
    }

    // Prediction line (box y=48, ink 49..62).
    if (lang == LANG_ZH) {
        if (pred_mixed && pred_zh[0]) draw_mixed_centered(48, pred_zh);
        else display_text_ascii_centered(52, "--", 1);
    } else {
        if (pred_en[0]) {
            char line[17];
            snprintf(line, sizeof(line), "%.16s", pred_en);
            display_text_ascii_centered(52, line, 1);
        } else {
            display_text_ascii_centered(52, "--", 1);
        }
    }
    display_flush();
}

// ---------------------------------------------------------------------------
// Account error page
// ---------------------------------------------------------------------------

void ui_error_from_usage(uint8_t lang, const char *title, uint8_t page_no, uint8_t page_total,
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
    draw_page_header(title, page_no, page_total);
    draw_title(lang, kTitleZh[msg], kTitleEn[msg], 22, sub);
    display_flush();
}
