#include "web.h"
#include "config.h"
#include "settings.h"
#include "temp.h"
#include "ota.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>
#include <time.h>

#include "esp_http_server.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "lwip/sockets.h"
#include "cJSON.h"

static const char *TAG = "web";

extern const char index_zh_html_start[] asm("_binary_index_zh_html_start");
extern const char index_en_html_start[] asm("_binary_index_en_html_start");
extern const char portal_zh_html_start[] asm("_binary_portal_zh_html_start");
extern const char portal_en_html_start[] asm("_binary_portal_en_html_start");

static httpd_handle_t s_server;
static SemaphoreHandle_t s_lock;
static esp_timer_handle_t s_restart_timer;
static portMUX_TYPE s_cfg_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_config_changed;

static struct {
    bool portal_active;
    bool sta_connected;
    char ip[16];
} s_state;

static account_result_t s_results[MAX_ACCOUNTS];
static bool s_result_valid[MAX_ACCOUNTS];
static volatile uint32_t s_last_activity_ms;

void web_note_activity(void)
{
    s_last_activity_ms = (uint32_t)(esp_timer_get_time() / 1000);
}

uint32_t web_last_activity_ms(void)
{
    return s_last_activity_ms;
}

// ---------------------------------------------------------------------------
// DNS captive portal
// ---------------------------------------------------------------------------

static volatile bool s_dns_running;
static int s_dns_sock = -1;
static TaskHandle_t s_dns_task;

static void dns_server_task(void *arg)
{
    uint8_t rx[512];
    uint8_t tx[512];

    while (s_dns_running) {
        struct sockaddr_in from;
        socklen_t fromlen = sizeof(from);
        ssize_t len = recvfrom(s_dns_sock, rx, sizeof(rx), 0, (struct sockaddr *)&from, &fromlen);
        if (len < 12) {
            if (!s_dns_running) break;
            continue;
        }
        // Walk the question name
        int pos = 12;
        while (pos < len && rx[pos] != 0) {
            if ((rx[pos] & 0xC0) == 0xC0) { pos += 2; break; }
            pos += 1 + rx[pos];
        }
        if (pos < len && rx[pos] == 0) pos++;
        if (pos + 4 > len) continue;
        uint16_t qtype = (rx[pos] << 8) | rx[pos + 1];
        int q_end = pos + 4;

        // Reply: copy header + question, rebuild counts and flags explicitly
        memcpy(tx, rx, q_end);
        tx[2] = 0x84 | (rx[2] & 0x01);  // QR=1, AA=1 (opcode 0), RD copied
        tx[3] = 0x00;                   // RA=0, RCODE=0
        tx[4] = 0x00;
        tx[5] = 0x01;                   // QDCOUNT = 1
        tx[6] = 0x00;
        tx[7] = 0x00;                   // ANCOUNT = 0 (filled below)
        tx[8] = 0x00;
        tx[9] = 0x00;                   // NSCOUNT = 0
        tx[10] = 0x00;
        tx[11] = 0x00;                  // ARCOUNT = 0 (strip EDNS/OPT)
        int out = q_end;
        uint16_t ancount = 0;

        if (qtype == 1 /* A */ || qtype == 255 /* ANY */) {
            // Answer: name pointer to offset 12, type A, class IN, TTL 60, IPv4
            uint8_t ans[] = {
                0xC0, 0x0C,
                0x00, 0x01,
                0x00, 0x01,
                0x00, 0x00, 0x00, 0x3C,
                0x00, 0x04,
                0, 0, 0, 0,
            };
            if (out + (int)sizeof(ans) <= (int)sizeof(tx)) {
                memcpy(tx + out, ans, sizeof(ans));
                esp_netif_ip_info_t ipinfo;
                esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
                if (ap && esp_netif_get_ip_info(ap, &ipinfo) == ESP_OK) {
                    tx[out + 12] = esp_ip4_addr1(&ipinfo.ip);
                    tx[out + 13] = esp_ip4_addr2(&ipinfo.ip);
                    tx[out + 14] = esp_ip4_addr3(&ipinfo.ip);
                    tx[out + 15] = esp_ip4_addr4(&ipinfo.ip);
                }
                out += sizeof(ans);
                ancount = 1;
            }
        }
        tx[6] = (ancount >> 8) & 0xFF;
        tx[7] = ancount & 0xFF;

        sendto(s_dns_sock, tx, out, 0, (struct sockaddr *)&from, fromlen);
    }
    s_dns_task = NULL;
    vTaskDelete(NULL);
}

void web_dns_start(void)
{
    if (s_dns_running) return;
    s_dns_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_dns_sock < 0) {
        ESP_LOGE(TAG, "dns socket failed");
        return;
    }
    int reuse = 1;
    setsockopt(s_dns_sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port = htons(53),
    };
    if (bind(s_dns_sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "dns bind failed");
        close(s_dns_sock);
        s_dns_sock = -1;
        return;
    }
    s_dns_running = true;
    xTaskCreate(dns_server_task, "dns", 3072, NULL, 4, NULL);
    ESP_LOGI(TAG, "captive DNS started");
}

void web_dns_stop(void)
{
    if (!s_dns_running) return;
    s_dns_running = false;
    if (s_dns_sock >= 0) {
        shutdown(s_dns_sock, SHUT_RDWR);
        close(s_dns_sock);
        s_dns_sock = -1;
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    ESP_LOGI(TAG, "captive DNS stopped");
}

// ---------------------------------------------------------------------------
// State access
// ---------------------------------------------------------------------------

void web_set_net(bool portal_active, bool sta_connected, const char *ip)
{
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        s_state.portal_active = portal_active;
        s_state.sta_connected = sta_connected;
        if (ip) {
            strncpy(s_state.ip, ip, sizeof(s_state.ip) - 1);
            s_state.ip[sizeof(s_state.ip) - 1] = '\0';
        }
        xSemaphoreGive(s_lock);
    }
}

void web_update_account(uint8_t index, const account_result_t *r)
{
    if (index >= MAX_ACCOUNTS) return;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        s_results[index] = *r;
        s_result_valid[index] = true;
        xSemaphoreGive(s_lock);
    }
}

void web_reset_accounts(void)
{
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        memset(s_results, 0, sizeof(s_results));
        memset(s_result_valid, 0, sizeof(s_result_valid));
        xSemaphoreGive(s_lock);
    }
}

bool web_consume_config_changed(void)
{
    bool changed;
    taskENTER_CRITICAL(&s_cfg_mux);
    changed = s_config_changed;
    s_config_changed = false;
    taskEXIT_CRITICAL(&s_cfg_mux);
    return changed;
}

// ---------------------------------------------------------------------------
// /status
// ---------------------------------------------------------------------------

static void add_key_hint(cJSON *root, const char *key)
{
    if (!key || !key[0]) {
        cJSON_AddStringToObject(root, "key_hint", "");
        return;
    }
    size_t len = strlen(key);
    if (len <= 10) {
        cJSON_AddStringToObject(root, "key_hint", "****");
        return;
    }
    char hint[48];
    snprintf(hint, sizeof(hint), "%.5s...%.4s", key, key + len - 4);
    cJSON_AddStringToObject(root, "key_hint", hint);
}

static void add_meter_json(cJSON *parent, const char *name, const usage_meter_t *m)
{
    cJSON *o = cJSON_AddObjectToObject(parent, name);
    cJSON_AddNumberToObject(o, "percent", m->percent);
    cJSON_AddBoolToObject(o, "limited", m->limited);
    time_t now = time(NULL);
    long reset_in = -1;
    if (m->resets_at > 0 && now >= 1700000000) {
        reset_in = (long)(m->resets_at - now);
        if (reset_in < 0) reset_in = 0;
    }
    cJSON_AddNumberToObject(o, "reset_in", reset_in);
}

static esp_err_t status_handler(httpd_req_t *req)
{
    web_note_activity();
    // Snapshot the shared state so the JSON is internally consistent.
    bool portal_active, sta_connected;
    char ip[16];
    settings_t cfg;
    account_result_t results[MAX_ACCOUNTS];
    bool valid[MAX_ACCOUNTS];

    settings_get(&cfg);
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        portal_active = s_state.portal_active;
        sta_connected = s_state.sta_connected;
        strncpy(ip, s_state.ip, sizeof(ip) - 1);
        ip[sizeof(ip) - 1] = '\0';
        memcpy(results, s_results, sizeof(results));
        memcpy(valid, s_result_valid, sizeof(valid));
        xSemaphoreGive(s_lock);
    } else {
        portal_active = s_state.portal_active;
        sta_connected = s_state.sta_connected;
        snprintf(ip, sizeof(ip), "%s", s_state.ip);
        memcpy(results, s_results, sizeof(results));
        memcpy(valid, s_result_valid, sizeof(valid));
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "mode", portal_active ? "ap" : "sta");
    cJSON_AddStringToObject(root, "ip", ip);
    cJSON_AddBoolToObject(root, "connected", sta_connected);
    cJSON_AddStringToObject(root, "lang", cfg.lang == LANG_EN ? "en" : "zh");
    cJSON_AddNumberToObject(root, "refresh", cfg.refresh_sec);
    cJSON_AddNumberToObject(root, "rotate", cfg.rotate_sec);
    cJSON_AddStringToObject(root, "ssid", cfg.ssid);
    cJSON_AddBoolToObject(root, "has_pass", cfg.pass[0] != 0);
    cJSON_AddStringToObject(root, "fw", APP_VERSION);
    float temp_c;
    if (temp_get_celsius(&temp_c)) {
        cJSON_AddNumberToObject(root, "temp_c", (double)temp_c);
    } else {
        cJSON_AddNullToObject(root, "temp_c");
    }
    cJSON *th = cJSON_AddArrayToObject(root, "temp_history");
    if (th) {
        float hist[TEMP_HISTORY_LEN];
        int hn = temp_history_snapshot(hist, TEMP_HISTORY_LEN);
        for (int i = 0; i < hn; i++) {
            cJSON_AddItemToArray(th, cJSON_CreateNumber((double)hist[i]));
        }
    }
    ota_info_t oi;
    ota_get_info(&oi);
    cJSON *otaj = cJSON_AddObjectToObject(root, "ota");
    cJSON_AddBoolToObject(otaj, "available", oi.available);
    cJSON_AddStringToObject(otaj, "version", oi.version);
    cJSON_AddNumberToObject(otaj, "days", oi.days);
    cJSON_AddNumberToObject(otaj, "size", oi.size);
    cJSON_AddNumberToObject(otaj, "progress", oi.progress);
    cJSON_AddNumberToObject(otaj, "last_check", oi.last_check);
    const char *ost = "idle";
    switch (oi.status) {
    case OTA_STATUS_CHECKING: ost = "checking"; break;
    case OTA_STATUS_DOWNLOADING: ost = "downloading"; break;
    case OTA_STATUS_VERIFYING: ost = "verifying"; break;
    case OTA_STATUS_ERROR: ost = "error"; break;
    case OTA_STATUS_REBOOTING: ost = "rebooting"; break;
    default: ost = "idle"; break;
    }
    cJSON_AddStringToObject(otaj, "status", ost);
    cJSON_AddStringToObject(otaj, "error", oi.error);

    cJSON *led = cJSON_AddObjectToObject(root, "led");
    const char *led_mode = "status";
    switch (cfg.led_mode) {
    case LED_MODE_OFF: led_mode = "off"; break;
    case LED_MODE_RED: led_mode = "red"; break;
    case LED_MODE_GREEN: led_mode = "green"; break;
    case LED_MODE_RAINBOW: led_mode = "rainbow"; break;
    default: led_mode = "status"; break;
    }
    cJSON_AddStringToObject(led, "mode", led_mode);
    cJSON_AddNumberToObject(led, "brightness", cfg.led_brightness);

    cJSON *oled = cJSON_AddObjectToObject(root, "oled");
    cJSON_AddNumberToObject(oled, "addr", cfg.oled_addr);
    cJSON_AddNumberToObject(oled, "sda", cfg.oled_sda);
    cJSON_AddNumberToObject(oled, "scl", cfg.oled_scl);

    cJSON *scr = cJSON_AddObjectToObject(root, "screen");
    cJSON_AddNumberToObject(scr, "contrast", cfg.screen_contrast);
    cJSON_AddBoolToObject(scr, "flip", cfg.display_flip != 0);
    cJSON_AddNumberToObject(scr, "clock", cfg.clock_timeout_sec);
    const char *stby = "clock";
    if (cfg.standby_mode == STANDBY_FACE) stby = "face";
    else if (cfg.standby_mode == STANDBY_BOTH) stby = "both";
    cJSON_AddStringToObject(scr, "standby", stby);
    const char *smode = "usage";
    if (cfg.screen_mode == SCREEN_MODE_CLOCK) smode = "clock";
    else if (cfg.screen_mode == SCREEN_MODE_FACE) smode = "face";
    cJSON_AddStringToObject(scr, "mode", smode);
    cJSON_AddNumberToObject(scr, "off", cfg.screen_timeout_sec);
    cJSON_AddNumberToObject(scr, "tz", cfg.tz_offset);

    cJSON *face = cJSON_AddObjectToObject(root, "face");
    cJSON_AddBoolToObject(face, "idle", (cfg.face_mask & FACE_MASK_IDLE) != 0);
    cJSON_AddBoolToObject(face, "happy", (cfg.face_mask & FACE_MASK_HAPPY) != 0);
    cJSON_AddBoolToObject(face, "worried", (cfg.face_mask & FACE_MASK_WORRIED) != 0);
    cJSON_AddBoolToObject(face, "stressed", (cfg.face_mask & FACE_MASK_STRESSED) != 0);
    cJSON_AddBoolToObject(face, "dizzy", (cfg.face_mask & FACE_MASK_DIZZY) != 0);
    cJSON_AddBoolToObject(face, "sleepy", (cfg.face_mask & FACE_MASK_SLEEPY) != 0);
    cJSON_AddBoolToObject(face, "racing", (cfg.face_mask & FACE_MASK_RACING) != 0);

    cJSON *disp = cJSON_AddObjectToObject(root, "display");
    cJSON_AddBoolToObject(disp, "overview", (cfg.display_flags & DISP_FLAG_OVERVIEW) != 0);
    cJSON_AddBoolToObject(disp, "trend", (cfg.display_flags & DISP_FLAG_TREND) != 0);
    cJSON_AddBoolToObject(disp, "rolling", (cfg.display_flags & DISP_FLAG_ROLLING) != 0);
    cJSON_AddBoolToObject(disp, "weekly", (cfg.display_flags & DISP_FLAG_WEEKLY) != 0);
    cJSON_AddBoolToObject(disp, "monthly", (cfg.display_flags & DISP_FLAG_MONTHLY) != 0);
    cJSON_AddBoolToObject(disp, "ds_breakdown", (cfg.display_flags & DISP_FLAG_DS_BREAK) != 0);

    // The setup portal only needs WiFi/network fields; do not expose account
    // names, key hints or usage data on the SoftAP page.
    if (!portal_active) {
        cJSON *arr = cJSON_AddArrayToObject(root, "accounts");
        for (uint8_t i = 0; i < cfg.account_count && i < MAX_ACCOUNTS; i++) {
            cJSON *o = cJSON_CreateObject();
            const account_t *acc = &cfg.accounts[i];
            const char *type = (acc->type == ACC_TYPE_DEEPSEEK) ? "deepseek" : "opencode";
            cJSON_AddStringToObject(o, "type", type);
            cJSON_AddStringToObject(o, "name", acc->name);
            add_key_hint(o, acc->api_key);

            cJSON *st = cJSON_AddObjectToObject(o, "state");
            if (!valid[i]) {
                cJSON_AddNumberToObject(st, "err", -1);
            } else {
                const account_result_t *r = &results[i];
                cJSON_AddNumberToObject(st, "err", r->err);
                cJSON_AddNumberToObject(st, "http", r->http_status);
                time_t now = time(NULL);
                long age = (now >= 1700000000 && r->fetched_at > 0) ? (long)(now - r->fetched_at) : -1;
                cJSON_AddNumberToObject(st, "age", age);
                if (acc->type == ACC_TYPE_DEEPSEEK) {
                    cJSON_AddBoolToObject(st, "available", r->ds_available);
                    cJSON_AddStringToObject(st, "currency", r->ds_currency);
                    cJSON_AddNumberToObject(st, "total", r->ds_total);
                    cJSON_AddNumberToObject(st, "granted", r->ds_granted);
                    cJSON_AddNumberToObject(st, "topped_up", r->ds_topped);
                } else {
                    add_meter_json(st, "rolling", &r->rolling);
                    add_meter_json(st, "weekly", &r->weekly);
                    add_meter_json(st, "monthly", &r->monthly);
                }
            }
            cJSON_AddItemToArray(arr, o);
        }
    }

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json) return httpd_resp_send_500(req);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, json);
    free(json);
    return err;
}

// ---------------------------------------------------------------------------
// /scan
// ---------------------------------------------------------------------------

static esp_err_t scan_handler(httpd_req_t *req)
{
    web_note_activity();
    wifi_scan_config_t scan_cfg = {
        .show_hidden = false,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time = { .active = { .min = 100, .max = 300 } },
    };

    cJSON *root = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(root, "networks");

    esp_err_t err = esp_wifi_scan_start(&scan_cfg, true);
    if (err == ESP_OK) {
        uint16_t count = 20;
        wifi_ap_record_t *recs = calloc(20, sizeof(wifi_ap_record_t));
        if (recs) {
            if (esp_wifi_scan_get_ap_records(&count, recs) == ESP_OK) {
                for (int i = 0; i < count && i < 20; i++) {
                    const char *ssid = (const char *)recs[i].ssid;
                    if (!ssid[0]) continue;
                    bool dup = false;
                    cJSON *existing;
                    cJSON_ArrayForEach(existing, arr) {
                        cJSON *n = cJSON_GetObjectItem(existing, "ssid");
                        if (cJSON_IsString(n) && strcmp(n->valuestring, ssid) == 0) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup) continue;
                    cJSON *o = cJSON_CreateObject();
                    cJSON_AddStringToObject(o, "ssid", ssid);
                    cJSON_AddNumberToObject(o, "rssi", recs[i].rssi);
                    cJSON_AddBoolToObject(o, "secure", recs[i].authmode != WIFI_AUTH_OPEN);
                    cJSON_AddItemToArray(arr, o);
                }
            }
            free(recs);
        }
        esp_wifi_clear_ap_list();
    } else {
        ESP_LOGW(TAG, "scan failed: %s", esp_err_to_name(err));
        cJSON_AddStringToObject(root, "error", esp_err_to_name(err));
    }

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t r = httpd_resp_sendstr(req, json);
    free(json);
    return r;
}

// ---------------------------------------------------------------------------
// POST /save
// ---------------------------------------------------------------------------

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode(const char *src, size_t src_len, char *dst, size_t dst_size)
{
    size_t o = 0;
    for (size_t i = 0; i < src_len && o + 1 < dst_size; i++) {
        char c = src[i];
        if (c == '+') {
            dst[o++] = ' ';
        } else if (c == '%' && i + 2 < src_len) {
            int hi = hex_val(src[i + 1]);
            int lo = hex_val(src[i + 2]);
            if (hi >= 0 && lo >= 0) {
                dst[o++] = (char)((hi << 4) | lo);
                i += 2;
            } else {
                dst[o++] = c;
            }
        } else {
            dst[o++] = c;
        }
    }
    dst[o] = '\0';
}

static bool form_get(const char *body, const char *key, char *out, size_t out_size)
{
    size_t klen = strlen(key);
    const char *p = body;
    while (p && *p) {
        const char *amp = strchr(p, '&');
        size_t seg_len = amp ? (size_t)(amp - p) : strlen(p);
        const char *eq = memchr(p, '=', seg_len);
        if (eq) {
            size_t name_len = (size_t)(eq - p);
            if (name_len == klen && strncmp(p, key, klen) == 0) {
                url_decode(eq + 1, seg_len - name_len - 1, out, out_size);
                return true;
            }
        }
        p = amp ? amp + 1 : NULL;
    }
    out[0] = '\0';
    return false;
}

static void restart_timer_cb(void *arg)
{
    esp_restart();
}

static bool s_state_portal(void)
{
    return s_state.portal_active;
}

// Validates that j is a finite integer number within [lo, hi] before casting.
static bool json_int_in_range(const cJSON *j, int lo, int hi, int *out)
{
    if (!cJSON_IsNumber(j)) return false;
    double d = j->valuedouble;
    if (!isfinite(d) || d < (double)lo || d > (double)hi) return false;
    int v = (int)d;
    if ((double)v != d) return false;
    *out = v;
    return true;
}

static void sanitize_name(const char *in, char *out, size_t out_size, const char *fallback)
{
    size_t o = 0;
    if (in) {
        for (const unsigned char *p = (const unsigned char *)in; *p && o + 1 < out_size; p++) {
            unsigned char c = *p;
            if (c >= 0x20 && c <= 0x7E) out[o++] = (char)c;
            else if (c >= 0x80) out[o++] = '?';
        }
        while (o > 0 && out[o - 1] == ' ') o--;
    }
    out[o] = '\0';
    if (o == 0) snprintf(out, out_size, "%s", fallback);
}

static bool read_request_body(httpd_req_t *req, char *body, size_t body_size, const char *what)
{
    if (req->content_len == 0 || req->content_len >= body_size) {
        ESP_LOGW(TAG, "%s body too large: %u bytes", what, (unsigned)req->content_len);
        httpd_resp_set_status(req, "413 Payload Too Large");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false}");
        return false;
    }
    size_t total = 0;
    int remaining = (int)req->content_len;
    int timeouts = 0;
    while (remaining > 0) {
        int r = httpd_req_recv(req, body + total, (size_t)remaining);
        if (r == HTTPD_SOCK_ERR_TIMEOUT && timeouts++ < 2) continue;
        if (r <= 0) break;
        total += (size_t)r;
        remaining -= r;
    }
    if (remaining != 0) {
        ESP_LOGW(TAG, "%s body incomplete: %u/%u bytes", what, (unsigned)total,
                 (unsigned)req->content_len);
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false}");
        return false;
    }
    body[total] = '\0';
    return true;
}

static void apply_settings_json(const cJSON *root, settings_t *cfg, bool preserve_index_keys)
{
            const cJSON *j;
            if ((j = cJSON_GetObjectItemCaseSensitive(root, "refresh")) && cJSON_IsNumber(j)) {
                long v = (long)j->valuedouble;
                if (v < MIN_REFRESH_SEC) v = MIN_REFRESH_SEC;
                if (v > MAX_REFRESH_SEC) v = MAX_REFRESH_SEC;
                cfg->refresh_sec = (uint32_t)v;
            }
            if ((j = cJSON_GetObjectItemCaseSensitive(root, "rotate")) && cJSON_IsNumber(j)) {
                long v = (long)j->valuedouble;
                if (v < MIN_ROTATE_SEC) v = MIN_ROTATE_SEC;
                if (v > MAX_ROTATE_SEC) v = MAX_ROTATE_SEC;
                cfg->rotate_sec = (uint16_t)v;
            }
            if ((j = cJSON_GetObjectItemCaseSensitive(root, "lang")) && cJSON_IsString(j)) {
                cfg->lang = (strcmp(j->valuestring, "en") == 0) ? LANG_EN : LANG_ZH;
            }

            const cJSON *jled = cJSON_GetObjectItemCaseSensitive(root, "led");
            if (cJSON_IsObject(jled)) {
                const cJSON *jm = cJSON_GetObjectItemCaseSensitive(jled, "mode");
                if (cJSON_IsString(jm)) {
                    if (strcmp(jm->valuestring, "off") == 0) cfg->led_mode = LED_MODE_OFF;
                    else if (strcmp(jm->valuestring, "red") == 0) cfg->led_mode = LED_MODE_RED;
                    else if (strcmp(jm->valuestring, "green") == 0) cfg->led_mode = LED_MODE_GREEN;
                    else if (strcmp(jm->valuestring, "rainbow") == 0) cfg->led_mode = LED_MODE_RAINBOW;
                    else cfg->led_mode = LED_MODE_STATUS;
                }
                const cJSON *jc;
                if ((jc = cJSON_GetObjectItemCaseSensitive(jled, "brightness")) && cJSON_IsNumber(jc)) {
                    int br = jc->valueint;
                    if (br < 5) br = 5;
                    if (br > 100) br = 100;
                    cfg->led_brightness = (uint8_t)br;
                }
            }

            const cJSON *jface = cJSON_GetObjectItemCaseSensitive(root, "face");
            if (cJSON_IsObject(jface)) {
                static const struct { const char *key; uint8_t bit; } kFaceMap[] = {
                    { "idle", FACE_MASK_IDLE }, { "happy", FACE_MASK_HAPPY },
                    { "worried", FACE_MASK_WORRIED }, { "stressed", FACE_MASK_STRESSED },
                    { "dizzy", FACE_MASK_DIZZY }, { "sleepy", FACE_MASK_SLEEPY },
                    { "racing", FACE_MASK_RACING },
                };
                // Only fields present in the request override the current mask.
                uint8_t mask = cfg->face_mask;
                for (size_t k = 0; k < sizeof(kFaceMap) / sizeof(kFaceMap[0]); k++) {
                    const cJSON *jb = cJSON_GetObjectItemCaseSensitive(jface, kFaceMap[k].key);
                    if (!cJSON_IsBool(jb)) continue;
                    if (cJSON_IsTrue(jb)) mask |= kFaceMap[k].bit;
                    else mask &= (uint8_t)~kFaceMap[k].bit;
                }
                if (mask & FACE_MASK_MOODS) {
                    cfg->face_mask = mask;
                } else {
                    ESP_LOGW(TAG, "ignoring face config without any enabled mood");
                }
            }

            const cJSON *joled = cJSON_GetObjectItemCaseSensitive(root, "oled");
            if (cJSON_IsObject(joled)) {
                const cJSON *ja = cJSON_GetObjectItemCaseSensitive(joled, "addr");
                const cJSON *jsda = cJSON_GetObjectItemCaseSensitive(joled, "sda");
                const cJSON *jscl = cJSON_GetObjectItemCaseSensitive(joled, "scl");
                int addr = cfg->oled_addr;
                int sda = cfg->oled_sda;
                int scl = cfg->oled_scl;
                bool bad = false;
                if (ja && !json_int_in_range(ja, OLED_ADDR_MIN, OLED_ADDR_MAX, &addr)) bad = true;
                if (jsda && !json_int_in_range(jsda, -128, 127, &sda)) bad = true;
                if (jscl && !json_int_in_range(jscl, -128, 127, &scl)) bad = true;
                if (!bad && settings_valid_oled((uint8_t)addr, sda, scl)) {
                    cfg->oled_addr = (uint8_t)addr;
                    cfg->oled_sda = (int8_t)sda;
                    cfg->oled_scl = (int8_t)scl;
                } else {
                    ESP_LOGW(TAG, "ignoring invalid OLED config addr=%d sda=%d scl=%d", addr, sda, scl);
                }
            }

            const cJSON *jdisp = cJSON_GetObjectItemCaseSensitive(root, "display");
            if (cJSON_IsObject(jdisp)) {
                // Only fields present in the request override the current flags.
                uint8_t flags = cfg->display_flags;
                static const struct { const char *key; uint8_t bit; } kDispMap[] = {
                    { "overview", DISP_FLAG_OVERVIEW },
                    { "trend", DISP_FLAG_TREND },
                    { "rolling", DISP_FLAG_ROLLING },
                    { "weekly", DISP_FLAG_WEEKLY },
                    { "monthly", DISP_FLAG_MONTHLY },
                    { "ds_breakdown", DISP_FLAG_DS_BREAK },
                };
                for (size_t k = 0; k < sizeof(kDispMap) / sizeof(kDispMap[0]); k++) {
                    const cJSON *jb = cJSON_GetObjectItemCaseSensitive(jdisp, kDispMap[k].key);
                    if (!cJSON_IsBool(jb)) continue;
                    if (cJSON_IsTrue(jb)) flags |= kDispMap[k].bit;
                    else flags &= (uint8_t)~kDispMap[k].bit;
                }
                // At least one OpenCode meter row must stay enabled.
                if (!(flags & (DISP_FLAG_ROLLING | DISP_FLAG_WEEKLY | DISP_FLAG_MONTHLY))) {
                    flags |= DISP_FLAG_ROLLING;
                }
                cfg->display_flags = flags;
            }

            const cJSON *jscr = cJSON_GetObjectItemCaseSensitive(root, "screen");
            if (cJSON_IsObject(jscr)) {
                const cJSON *js;
                if ((js = cJSON_GetObjectItemCaseSensitive(jscr, "contrast")) && cJSON_IsNumber(js)) {
                    int v = js->valueint;
                    if (v < 20) v = 20;
                    if (v > 255) v = 255;
                    cfg->screen_contrast = (uint8_t)v;
                }
                if ((js = cJSON_GetObjectItemCaseSensitive(jscr, "flip")) && cJSON_IsBool(js)) {
                    cfg->display_flip = cJSON_IsTrue(js) ? 1 : 0;
                }
                if ((js = cJSON_GetObjectItemCaseSensitive(jscr, "clock")) && cJSON_IsNumber(js)) {
                    int v = js->valueint;
                    if (v < 0) v = 0;
                    if (v > 3600) v = 3600;
                    cfg->clock_timeout_sec = (uint16_t)v;
                }
                if ((js = cJSON_GetObjectItemCaseSensitive(jscr, "standby")) && cJSON_IsString(js)) {
                    if (strcmp(js->valuestring, "face") == 0) cfg->standby_mode = STANDBY_FACE;
                    else if (strcmp(js->valuestring, "both") == 0) cfg->standby_mode = STANDBY_BOTH;
                    else cfg->standby_mode = STANDBY_CLOCK;
                }
                if ((js = cJSON_GetObjectItemCaseSensitive(jscr, "mode")) && cJSON_IsString(js)) {
                    if (strcmp(js->valuestring, "clock") == 0) cfg->screen_mode = SCREEN_MODE_CLOCK;
                    else if (strcmp(js->valuestring, "face") == 0) cfg->screen_mode = SCREEN_MODE_FACE;
                    else cfg->screen_mode = SCREEN_MODE_USAGE;
                }
                if ((js = cJSON_GetObjectItemCaseSensitive(jscr, "off")) && cJSON_IsNumber(js)) {
                    int v = js->valueint;
                    if (v < 0) v = 0;
                    if (v > 3600) v = 3600;
                    cfg->screen_timeout_sec = (uint16_t)v;
                }
                if ((js = cJSON_GetObjectItemCaseSensitive(jscr, "tz")) && cJSON_IsNumber(js)) {
                    int v = js->valueint;
                    if (v < -12) v = -12;
                    if (v > 14) v = 14;
                    cfg->tz_offset = (int8_t)v;
                }
            }

            const cJSON *accs = cJSON_GetObjectItemCaseSensitive(root, "accounts");
            if (cJSON_IsArray(accs)) {
                account_t old[MAX_ACCOUNTS];
                bool old_used[MAX_ACCOUNTS] = { false };
                uint8_t old_count = cfg->account_count;
                memcpy(old, cfg->accounts, sizeof(old));
                memset(cfg->accounts, 0, sizeof(cfg->accounts));
                cfg->account_count = 0;

                const cJSON *item;
                int item_idx = 0;
                cJSON_ArrayForEach(item, accs) {
                    int cur_idx = item_idx++;
                    if (cfg->account_count >= MAX_ACCOUNTS) break;
                    if (!cJSON_IsObject(item)) continue;

                    account_t *dst = &cfg->accounts[cfg->account_count];
                    const cJSON *jt = cJSON_GetObjectItemCaseSensitive(item, "type");
                    const cJSON *jn = cJSON_GetObjectItemCaseSensitive(item, "name");
                    const cJSON *jk = cJSON_GetObjectItemCaseSensitive(item, "key");
                    const cJSON *jo = cJSON_GetObjectItemCaseSensitive(item, "old");

                    dst->type = (cJSON_IsString(jt) && strcmp(jt->valuestring, "deepseek") == 0)
                                    ? ACC_TYPE_DEEPSEEK
                                    : ACC_TYPE_OPENCODE;
                    sanitize_name(cJSON_IsString(jn) ? jn->valuestring : NULL, dst->name,
                                  sizeof(dst->name),
                                  dst->type == ACC_TYPE_DEEPSEEK ? "DeepSeek" : "OpenCode Go");
                    if (cJSON_IsString(jk) && jk->valuestring[0]) {
                        strncpy(dst->api_key, jk->valuestring, sizeof(dst->api_key) - 1);
                    } else if (preserve_index_keys) {
                        // Backup restore: reuse an existing key with the same
                        // type/name, falling back to the same index when types
                        // match; otherwise keep an empty placeholder so the
                        // user can enter a key afterwards.
                        int match = -1;
                        for (int k = 0; k < old_count; k++) {
                            if (!old_used[k] && old[k].type == dst->type &&
                                strcmp(old[k].name, dst->name) == 0) {
                                match = k;
                                break;
                            }
                        }
                        if (match < 0 && cur_idx < old_count && !old_used[cur_idx] &&
                            old[cur_idx].type == dst->type) {
                            match = cur_idx;
                        }
                        if (match >= 0) {
                            old_used[match] = true;
                            strncpy(dst->api_key, old[match].api_key, sizeof(dst->api_key) - 1);
                        }
                    } else if (cJSON_IsNumber(jo)) {
                        int idx = jo->valueint;
                        if (idx >= 0 && idx < old_count) {
                            strncpy(dst->api_key, old[idx].api_key, sizeof(dst->api_key) - 1);
                        }
                    }
                    if (!dst->api_key[0] && !preserve_index_keys) continue;  // skip entries without a key
                    cfg->account_count++;
                }
            }
}

static esp_err_t save_handler(httpd_req_t *req)
{
    web_note_activity();
    char body[2048];
    if (!read_request_body(req, body, sizeof(body), "save")) return ESP_OK;
    settings_t cfg;
    settings_get(&cfg);
    bool portal = s_state_portal();
    bool ok = false;

    if (portal) {
        // Provisioning portal: WiFi credentials only, then restart.
        char ssid[33] = "", pass[65] = "";
        form_get(body, "ssid", ssid, sizeof(ssid));
        bool has_pass = form_get(body, "pass", pass, sizeof(pass));

        if (ssid[0]) {
            bool same_ssid = strcmp(ssid, cfg.ssid) == 0;
            strncpy(cfg.ssid, ssid, sizeof(cfg.ssid) - 1);
            cfg.ssid[sizeof(cfg.ssid) - 1] = '\0';
            if (has_pass) {
                // An explicitly submitted empty password means an open network,
                // even when re-saving the same SSID.
                strncpy(cfg.pass, pass, sizeof(cfg.pass) - 1);
                cfg.pass[sizeof(cfg.pass) - 1] = '\0';
            } else if (!same_ssid) {
                cfg.pass[0] = '\0';  // new open network
            }
            ok = settings_set(&cfg);
        }
    } else {
        // Device settings page (LAN): JSON with refresh/rotate/lang/accounts.
        cJSON *root = cJSON_Parse(body);
        if (root && !cJSON_IsObject(root)) {
            cJSON_Delete(root);
            root = NULL;
            ESP_LOGW(TAG, "save JSON root is not an object");
        }
        if (root) {
            apply_settings_json(root, &cfg, false);
            cJSON_Delete(root);
            ok = settings_set(&cfg);
            if (ok) {
                taskENTER_CRITICAL(&s_cfg_mux);
                s_config_changed = true;
                taskEXIT_CRITICAL(&s_cfg_mux);
            }
        }
    }

    if (ok && portal) {
        if (!s_restart_timer) {
            const esp_timer_create_args_t targs = {
                .callback = restart_timer_cb,
                .name = "restart",
            };
            if (esp_timer_create(&targs, &s_restart_timer) != ESP_OK) {
                ESP_LOGE(TAG, "failed to create restart timer");
                s_restart_timer = NULL;
                ok = false;
            }
        }
        if (ok) {
            esp_err_t terr = esp_timer_start_once(s_restart_timer, 1200000);  // 1.2 s
            if (terr != ESP_OK && terr != ESP_ERR_INVALID_STATE) {
                // INVALID_STATE means a restart is already scheduled (duplicate save).
                ESP_LOGE(TAG, "failed to start restart timer: %s (config saved)",
                         esp_err_to_name(terr));
                ok = false;
            }
        }
    }

    ESP_LOGI(TAG, "%s save: ok=%d accounts=%u", portal ? "portal" : "settings", ok,
             cfg.account_count);

    const char *resp = ok ? "{\"ok\":true}" : "{\"ok\":false}";
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr(req, resp);
    return ESP_OK;
}

// ---------------------------------------------------------------------------
// GET /backup — safe settings export (no WiFi password / API keys)
// POST /restore — import a backup file produced by /backup
// ---------------------------------------------------------------------------

static const char *led_mode_name(uint8_t mode)
{
    switch (mode) {
    case LED_MODE_OFF: return "off";
    case LED_MODE_RED: return "red";
    case LED_MODE_GREEN: return "green";
    case LED_MODE_RAINBOW: return "rainbow";
    default: return "status";
    }
}

static const char *standby_mode_name(uint8_t mode)
{
    if (mode == STANDBY_FACE) return "face";
    if (mode == STANDBY_BOTH) return "both";
    return "clock";
}

static const char *screen_mode_name(uint8_t mode)
{
    if (mode == SCREEN_MODE_CLOCK) return "clock";
    if (mode == SCREEN_MODE_FACE) return "face";
    return "usage";
}

static esp_err_t backup_handler(httpd_req_t *req)
{
    web_note_activity();
    if (s_state_portal()) {
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false}");
        return ESP_OK;
    }
    settings_t cfg;
    settings_get(&cfg);

    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);
    cJSON_AddStringToObject(root, "format", "ocmon-backup");
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON_AddStringToObject(root, "fw", APP_VERSION);

    cJSON *st = cJSON_AddObjectToObject(root, "settings");
    cJSON_AddNumberToObject(st, "refresh", cfg.refresh_sec);
    cJSON_AddNumberToObject(st, "rotate", cfg.rotate_sec);
    cJSON_AddStringToObject(st, "lang", cfg.lang == LANG_EN ? "en" : "zh");

    cJSON *led = cJSON_AddObjectToObject(st, "led");
    cJSON_AddStringToObject(led, "mode", led_mode_name(cfg.led_mode));
    cJSON_AddNumberToObject(led, "brightness", cfg.led_brightness);

    cJSON *oled = cJSON_AddObjectToObject(st, "oled");
    cJSON_AddNumberToObject(oled, "addr", cfg.oled_addr);
    cJSON_AddNumberToObject(oled, "sda", cfg.oled_sda);
    cJSON_AddNumberToObject(oled, "scl", cfg.oled_scl);

    cJSON *scr = cJSON_AddObjectToObject(st, "screen");
    cJSON_AddNumberToObject(scr, "contrast", cfg.screen_contrast);
    cJSON_AddBoolToObject(scr, "flip", cfg.display_flip != 0);
    cJSON_AddStringToObject(scr, "mode", screen_mode_name(cfg.screen_mode));
    cJSON_AddNumberToObject(scr, "clock", cfg.clock_timeout_sec);
    cJSON_AddStringToObject(scr, "standby", standby_mode_name(cfg.standby_mode));
    cJSON_AddNumberToObject(scr, "off", cfg.screen_timeout_sec);
    cJSON_AddNumberToObject(scr, "tz", cfg.tz_offset);

    cJSON *face = cJSON_AddObjectToObject(st, "face");
    cJSON_AddBoolToObject(face, "idle", (cfg.face_mask & FACE_MASK_IDLE) != 0);
    cJSON_AddBoolToObject(face, "happy", (cfg.face_mask & FACE_MASK_HAPPY) != 0);
    cJSON_AddBoolToObject(face, "worried", (cfg.face_mask & FACE_MASK_WORRIED) != 0);
    cJSON_AddBoolToObject(face, "stressed", (cfg.face_mask & FACE_MASK_STRESSED) != 0);
    cJSON_AddBoolToObject(face, "dizzy", (cfg.face_mask & FACE_MASK_DIZZY) != 0);
    cJSON_AddBoolToObject(face, "sleepy", (cfg.face_mask & FACE_MASK_SLEEPY) != 0);
    cJSON_AddBoolToObject(face, "racing", (cfg.face_mask & FACE_MASK_RACING) != 0);

    cJSON *disp = cJSON_AddObjectToObject(st, "display");
    cJSON_AddBoolToObject(disp, "overview", (cfg.display_flags & DISP_FLAG_OVERVIEW) != 0);
    cJSON_AddBoolToObject(disp, "trend", (cfg.display_flags & DISP_FLAG_TREND) != 0);
    cJSON_AddBoolToObject(disp, "rolling", (cfg.display_flags & DISP_FLAG_ROLLING) != 0);
    cJSON_AddBoolToObject(disp, "weekly", (cfg.display_flags & DISP_FLAG_WEEKLY) != 0);
    cJSON_AddBoolToObject(disp, "monthly", (cfg.display_flags & DISP_FLAG_MONTHLY) != 0);
    cJSON_AddBoolToObject(disp, "ds_breakdown", (cfg.display_flags & DISP_FLAG_DS_BREAK) != 0);

    cJSON *arr = cJSON_AddArrayToObject(st, "accounts");
    for (uint8_t i = 0; i < cfg.account_count && i < MAX_ACCOUNTS; i++) {
        const account_t *acc = &cfg.accounts[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "type", acc->type == ACC_TYPE_DEEPSEEK ? "deepseek" : "opencode");
        cJSON_AddStringToObject(o, "name", acc->name);
        cJSON_AddBoolToObject(o, "has_key", acc->api_key[0] != 0);
        // API keys are deliberately never exported over HTTP.
        cJSON_AddItemToArray(arr, o);
    }

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"ocmon-backup.json\"");
    esp_err_t err = httpd_resp_sendstr(req, json);
    free(json);
    return err;
}

static esp_err_t restore_handler(httpd_req_t *req)
{
    web_note_activity();
    if (s_state_portal()) {
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false}");
        return ESP_OK;
    }
    char body[2048];
    if (!read_request_body(req, body, sizeof(body), "restore")) return ESP_OK;

    cJSON *root = cJSON_Parse(body);
    bool valid = false;
    bool ok = false;
    settings_t cfg;
    if (root && cJSON_IsObject(root)) {
        const cJSON *jfmt = cJSON_GetObjectItemCaseSensitive(root, "format");
        const cJSON *jver = cJSON_GetObjectItemCaseSensitive(root, "version");
        const cJSON *jset = cJSON_GetObjectItemCaseSensitive(root, "settings");
        if (cJSON_IsString(jfmt) && strcmp(jfmt->valuestring, "ocmon-backup") == 0 &&
            cJSON_IsNumber(jver) && jver->valuedouble == 1.0 && cJSON_IsObject(jset)) {
            valid = true;
            settings_get(&cfg);
            apply_settings_json(jset, &cfg, true);
            ok = settings_set(&cfg);
            if (ok) {
                taskENTER_CRITICAL(&s_cfg_mux);
                s_config_changed = true;
                taskEXIT_CRITICAL(&s_cfg_mux);
            }
        }
    }
    if (root) cJSON_Delete(root);

    ESP_LOGI(TAG, "restore: valid=%d ok=%d accounts=%u", valid, ok,
             valid ? (unsigned)cfg.account_count : 0u);
    if (!valid) {
        ESP_LOGW(TAG, "invalid backup file");
        httpd_resp_set_status(req, "400 Bad Request");
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
    return ESP_OK;
}

static esp_err_t ota_check_handler(httpd_req_t *req)
{
    web_note_activity();
    if (s_state_portal()) {
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false}");
        return ESP_OK;
    }
    ota_request_check();
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr(req, "{\"ok\":true}");
    return ESP_OK;
}

static esp_err_t ota_install_handler(httpd_req_t *req)
{
    web_note_activity();
    if (s_state_portal()) {
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false}");
        return ESP_OK;
    }
    bool ok = ota_request_install();
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
    return ESP_OK;
}

// ---------------------------------------------------------------------------
// Pages
// ---------------------------------------------------------------------------

static bool query_wants_en(const char *query)
{
    if (query) {
        if (strstr(query, "lang=en")) return true;
        if (strstr(query, "lang=zh")) return false;
    }
    settings_t cfg;
    settings_get(&cfg);
    return cfg.lang == LANG_EN;
}

static esp_err_t index_handler(httpd_req_t *req)
{
    web_note_activity();
    size_t qlen = httpd_req_get_url_query_len(req) + 1;
    char query[64] = "";
    if (qlen > 1 && qlen <= sizeof(query)) {
        httpd_req_get_url_query_str(req, query, qlen);
    }
    bool want_en = query_wants_en(query[0] ? query : NULL);
    bool portal = s_state_portal();
    const char *page;
    if (portal) {
        page = want_en ? portal_en_html_start : portal_zh_html_start;
    } else {
        page = want_en ? index_en_html_start : index_zh_html_start;
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t not_found_handler(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    web_note_activity();
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", s_state_portal() ? "http://192.168.4.1/" : "/");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_send(req, "redirect", HTTPD_RESP_USE_STRLEN);
}

static esp_err_t favicon_handler(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, "", 0);
}

void web_start(void)
{
    if (s_server) return;
    if (!s_lock) s_lock = xSemaphoreCreateMutex();

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = WEB_PORT;
    config.max_uri_handlers = 10;
    config.stack_size = 10240;
    config.lru_purge_enable = true;

    if (httpd_start(&s_server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "httpd start failed");
        return;
    }

    const httpd_uri_t uri_index = { .uri = "/", .method = HTTP_GET, .handler = index_handler };
    const httpd_uri_t uri_status = { .uri = "/status", .method = HTTP_GET, .handler = status_handler };
    const httpd_uri_t uri_scan = { .uri = "/scan", .method = HTTP_GET, .handler = scan_handler };
    const httpd_uri_t uri_save = { .uri = "/save", .method = HTTP_POST, .handler = save_handler };
    const httpd_uri_t uri_backup = { .uri = "/backup", .method = HTTP_GET, .handler = backup_handler };
    const httpd_uri_t uri_restore = { .uri = "/restore", .method = HTTP_POST,
                                      .handler = restore_handler };
    const httpd_uri_t uri_ota_check = { .uri = "/ota/check", .method = HTTP_POST,
                                        .handler = ota_check_handler };
    const httpd_uri_t uri_ota_install = { .uri = "/ota/install", .method = HTTP_POST,
                                          .handler = ota_install_handler };
    const httpd_uri_t uri_favicon = { .uri = "/favicon.ico", .method = HTTP_GET,
                                      .handler = favicon_handler };

    httpd_register_uri_handler(s_server, &uri_index);
    httpd_register_uri_handler(s_server, &uri_status);
    httpd_register_uri_handler(s_server, &uri_scan);
    httpd_register_uri_handler(s_server, &uri_save);
    httpd_register_uri_handler(s_server, &uri_backup);
    httpd_register_uri_handler(s_server, &uri_restore);
    httpd_register_uri_handler(s_server, &uri_ota_check);
    httpd_register_uri_handler(s_server, &uri_ota_install);
    httpd_register_uri_handler(s_server, &uri_favicon);
    httpd_register_err_handler(s_server, HTTPD_404_NOT_FOUND, not_found_handler);
    web_note_activity();
    ESP_LOGI(TAG, "http server started on port %d", WEB_PORT);
}
