#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>

#include "esp_log.h"
#include "esp_system.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_netif_sntp.h"
#include "nvs_flash.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "config.h"
#include "settings.h"
#include "display.h"
#include "led.h"
#include "usage.h"
#include "ui.h"
#include "face.h"
#include "touch.h"
#include "web.h"
#include "provision.h"
#include "temp.h"
#include "ota.h"

static const char *TAG = "main";

static esp_netif_t *s_sta_netif;
static esp_netif_t *s_ap_netif;

static inline uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

// ---------------------------------------------------------------------------
// LED helpers
// ---------------------------------------------------------------------------

static uint32_t s_led_last = 0xFFFFFFFF;

// Sends a colour only when it changed (avoids redundant RMT transfers).
static void led_output(uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t v = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    if (v == s_led_last) return;
    s_led_last = v;
    led_set(r, g, b);
}

// Breathing LED: brightness oscillates between ~18% and ~63%.
static void led_breath_color(uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t phase = now_ms() % 2400;
    uint32_t p = phase < 1200 ? phase : 2400 - phase;
    uint32_t scale = 18 + (p * 45) / 1200;
    led_output((uint8_t)(r * scale / 100), (uint8_t)(g * scale / 100), (uint8_t)(b * scale / 100));
}

// ---------------------------------------------------------------------------
// Button (BOOT / GPIO9, active low)
// ---------------------------------------------------------------------------

typedef enum { BTN_NONE = 0, BTN_SHORT, BTN_LONG } btn_event_t;

static bool s_btn_down;
static bool s_btn_long_fired;
static uint32_t s_btn_down_at;

static void button_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_BOOT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
}

static btn_event_t button_poll(void)
{
    uint32_t now = now_ms();
    bool down = gpio_get_level(PIN_BOOT) == 0;

    if (down && !s_btn_down) {
        s_btn_down = true;
        s_btn_long_fired = false;
        s_btn_down_at = now;
        return BTN_NONE;
    }
    if (down && s_btn_down && !s_btn_long_fired &&
        (uint32_t)(now - s_btn_down_at) >= 3000) {
        s_btn_long_fired = true;
        return BTN_LONG;
    }
    if (!down && s_btn_down) {
        s_btn_down = false;
        if (!s_btn_long_fired && (uint32_t)(now - s_btn_down_at) >= 60) {
            return BTN_SHORT;
        }
    }
    return BTN_NONE;
}

// ---------------------------------------------------------------------------
// WiFi
// ---------------------------------------------------------------------------

static volatile bool s_sta_disconnected;

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        ESP_LOGW(TAG, "STA disconnected");
        s_sta_disconnected = true;
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "got ip " IPSTR, IP2STR(&e->ip_info.ip));
        s_sta_disconnected = false;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        ESP_LOGI(TAG, "client joined provisioning AP");
    }
}

static void wifi_init(void)
{
    esp_netif_init();
    esp_event_loop_create_default();
    s_sta_netif = esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    // Allow modem sleep between beacons/fetches to cut idle current and heat;
    // MIN_MODEM still wakes promptly for HTTP requests.
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_MIN_MODEM));
}

static bool wifi_sta_has_ip(void)
{
    esp_netif_ip_info_t info;
    if (!s_sta_netif) return false;
    if (esp_netif_get_ip_info(s_sta_netif, &info) != ESP_OK) return false;
    return info.ip.addr != 0;
}

static bool wifi_get_ip_str(char *buf, size_t n)
{
    esp_netif_ip_info_t info;
    if (!s_sta_netif || esp_netif_get_ip_info(s_sta_netif, &info) != ESP_OK || info.ip.addr == 0) {
        buf[0] = '\0';
        return false;
    }
    snprintf(buf, n, IPSTR, IP2STR(&info.ip));
    return true;
}

static bool wifi_apply_sta_config(void)
{
    settings_t cfg;
    settings_get(&cfg);
    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    // wifi_sta_config_t fields hold fixed-length SSID (32) / PSK (64) without
    // requiring a NUL terminator; do not lose the last byte of max-length values.
    size_t slen = strnlen(cfg.ssid, sizeof(cfg.ssid));
    if (slen > sizeof(wc.sta.ssid)) slen = sizeof(wc.sta.ssid);
    memcpy(wc.sta.ssid, cfg.ssid, slen);
    size_t plen = strnlen(cfg.pass, sizeof(cfg.pass));
    if (plen > sizeof(wc.sta.password)) plen = sizeof(wc.sta.password);
    memcpy(wc.sta.password, cfg.pass, plen);
    wc.sta.threshold.authmode = WIFI_AUTH_OPEN;  // accept open/WPA/WPA2/WPA3
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = false;
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_config failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

// Blocking connect with LED feedback and timeout.
static bool wifi_sta_connect(uint32_t timeout_ms)
{
    settings_t cfg;
    settings_get(&cfg);
    if (!cfg.ssid[0]) return false;

    if (!wifi_apply_sta_config()) return false;
    s_sta_disconnected = false;
    esp_err_t cerr = esp_wifi_connect();
    if (cerr != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(cerr));
        s_sta_disconnected = true;
    }

    settings_t scfg;
    settings_get(&scfg);
    bool led_off = (scfg.led_mode == LED_MODE_OFF);

    uint32_t start = now_ms();
    uint32_t last_attempt = start;
    while ((uint32_t)(now_ms() - start) < timeout_ms) {
        if (wifi_sta_has_ip()) return true;
        // The first association can fail transiently (AP still booting, DHCP
        // hiccup); retry every 2 s while the STA is disconnected.
        uint32_t elapsed = (uint32_t)(now_ms() - start);
        if (s_sta_disconnected && elapsed + 3000 < timeout_ms &&
            (uint32_t)(now_ms() - last_attempt) >= 2000) {
            last_attempt = now_ms();
            s_sta_disconnected = false;
            esp_err_t rerr = esp_wifi_connect();
            if (rerr != ESP_OK) {
                ESP_LOGW(TAG, "retry connect failed: %s", esp_err_to_name(rerr));
                s_sta_disconnected = true;
            }
        }
        if (led_off) led_output(0, 0, 0);
        else led_breath_color(0, 30, 60);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    ESP_LOGW(TAG, "STA connect timeout");
    return false;
}

// ---------------------------------------------------------------------------
// Time sync
// ---------------------------------------------------------------------------

static void time_sync_start(void)
{
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(
        2, ESP_SNTP_SERVER_LIST("pool.ntp.org", "time.cloudflare.com"));
    esp_err_t err = esp_netif_sntp_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "sntp init failed: %s", esp_err_to_name(err));
    }
}

// ---------------------------------------------------------------------------
// Provisioning portal (SoftAP + captive DNS + config web UI)
// ---------------------------------------------------------------------------

static void portal_run(void)
{
    // Fixed prefix + random suffix, regenerated whenever the portal starts.
    // Keep the total <= 16 chars so it fits one 8px-font line on the 128px OLED.
    char ap_ssid[32];
    const unsigned rand_mask = (1u << (AP_SSID_RAND_HEX_DIGITS * 4)) - 1u;
    snprintf(ap_ssid, sizeof(ap_ssid), "%s%0*X", AP_SSID_PREFIX,
             AP_SSID_RAND_HEX_DIGITS, (unsigned)(esp_random() & rand_mask));

    ESP_LOGI(TAG, "entering provisioning portal, AP '%s'", ap_ssid);

    if (s_sta_netif) {
        esp_wifi_disconnect();
    }
    s_ap_netif = esp_netif_create_default_wifi_ap();

    wifi_config_t ap;
    memset(&ap, 0, sizeof(ap));
    strncpy((char *)ap.ap.ssid, ap_ssid, sizeof(ap.ap.ssid) - 1);
    ap.ap.ssid_len = strlen(ap_ssid);
    strncpy((char *)ap.ap.password, AP_PASS, sizeof(ap.ap.password) - 1);
    ap.ap.channel = 1;
    ap.ap.max_connection = 4;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;

    // APSTA keeps scanning available while the setup AP is up.
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    vTaskDelay(pdMS_TO_TICKS(100));

    web_set_net(true, false, "192.168.4.1");
    web_note_activity();
    web_dns_start();

    const uint32_t timeout_ms = 10 * 60 * 1000;  // restart after 10 idle minutes
    bool portal_drawn = false;
    uint32_t last_temp = now_ms();
    while (1) {
        if ((uint32_t)(now_ms() - last_temp) >= 5000) {
            last_temp = now_ms();
            temp_update();
        }
        // Idempotent power-on; draw the portal once the panel is actually on
        // (retries a failed wake sequence while in the portal loop).
        display_set_power(true);
        if (!portal_drawn && display_is_powered()) {
            ui_portal_screen(ap_ssid);
            portal_drawn = true;
        }
        settings_t pcfg;
        settings_get(&pcfg);
        if (pcfg.led_mode == LED_MODE_OFF) led_output(0, 0, 0);
        else led_breath_color(50, 0, 50);
        if ((uint32_t)(now_ms() - web_last_activity_ms()) > timeout_ms) {
            ESP_LOGI(TAG, "portal idle timeout, restarting");
            esp_restart();
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// ---------------------------------------------------------------------------
// Monitor loop
// ---------------------------------------------------------------------------

// How long auto rotation stays paused after a manual BOOT page switch.
#define AUTO_ROTATE_PAUSE_MS 30000
// Minimum history span (seconds) before a depletion prediction is shown.
#define TREND_MIN_SPAN_SEC 60

typedef enum { PAGE_SUMMARY = 0, PAGE_USAGE, PAGE_TREND } page_kind_t;
typedef enum { DISP_PAGE = 0, DISP_STANDBY, DISP_OFF } disp_mode_t;

// Main-task snapshot of history used by rendering. The fetch task owns the
// authoritative copies (s_data_hist) and they are synced via the data mutex.
static history_t s_ui_hist[MAX_ACCOUNTS];

static uint8_t total_pages(uint8_t count, uint8_t flags)
{
    if (count == 0) return 0;
    uint8_t per = (uint8_t)(1 + ((flags & DISP_FLAG_TREND) ? 1 : 0));
    uint8_t p = (uint8_t)(count * per);
    if (count >= 2 && (flags & DISP_FLAG_OVERVIEW)) p++;
    return p;
}

static void resolve_page(uint8_t p, uint8_t count, uint8_t flags, page_kind_t *kind, uint8_t *acc)
{
    if (count >= 2 && (flags & DISP_FLAG_OVERVIEW)) {
        if (p == 0) {
            *kind = PAGE_SUMMARY;
            *acc = 0;
            return;
        }
        p--;
    }
    uint8_t per = (uint8_t)(1 + ((flags & DISP_FLAG_TREND) ? 1 : 0));
    *acc = (uint8_t)(p / per);
    *kind = (per == 2 && (p % 2) == 1) ? PAGE_TREND : PAGE_USAGE;
}

// Mascot mood from the worst account state.
static uint8_t compute_face_mood(const settings_t *cfg, const account_result_t *results, bool net)
{
    if (!net) return FACE_SLEEPY;
    bool any_valid = false;
    bool any_err = false;
    int worst = 0;  // 0 ok, 1 warn, 2 bad
    for (uint8_t i = 0; i < cfg->account_count; i++) {
        const account_result_t *r = &results[i];
        if (r->err != USAGE_OK) {
            any_err = true;
            continue;
        }
        any_valid = true;
        if (cfg->accounts[i].type == ACC_TYPE_DEEPSEEK) {
            if (!r->ds_available) worst = 2;
            else if (r->ds_total <= 10.0 && worst < 1) worst = 1;
        } else {
            int p = r->rolling.percent;
            if (r->weekly.percent > p) p = r->weekly.percent;
            if (r->monthly.percent > p) p = r->monthly.percent;
            bool limited = r->rolling.limited || r->weekly.limited || r->monthly.limited;
            if (limited || p >= 90) worst = 2;
            else if (p >= 75 && worst < 1) worst = 1;
        }
    }
    if (cfg->account_count == 0) return FACE_IDLE;
    if (!any_valid) return any_err ? FACE_DIZZY : FACE_IDLE;
    if (worst >= 2) return FACE_STRESSED;
    if (worst == 1) return FACE_WORRIED;
    if (any_err) return FACE_WORRIED;
    return FACE_HAPPY;
}

static void hist_push(history_t *h, int32_t value, uint32_t ts)
{
    h->s[h->head].value = value;
    h->s[h->head].ts = ts;
    h->head = (uint8_t)((h->head + 1) % HIST_LEN);
    if (h->count < HIST_LEN) h->count++;
}

static void record_history(history_t *h, uint8_t type, const account_result_t *r)
{
    if (r->err != USAGE_OK) return;
    int32_t val;
    if (type == ACC_TYPE_DEEPSEEK) {
        val = (int32_t)(r->ds_total * 100.0 + (r->ds_total >= 0 ? 0.5 : -0.5));
        if (val < 0) val = 0;
    } else {
        int p = r->rolling.percent;
        if (r->weekly.percent > p) p = r->weekly.percent;
        if (r->monthly.percent > p) p = r->monthly.percent;
        val = (int32_t)p * 100;
    }
    time_t t = time(NULL);
    uint32_t ts = (t >= 1700000000) ? (uint32_t)t : 0;
    hist_push(h, val, ts);
}

// ---------------------------------------------------------------------------
// Background fetch task + shared result store
// ---------------------------------------------------------------------------
//
// Network I/O (HTTPS/TLS can block for up to 10 s) runs in its own FreeRTOS
// task so the main task keeps servicing buttons, OLED animation, page rotation
// and the LED. Results/history live behind s_data_lock; the main task only
// copies a snapshot when s_data_version changes.

static SemaphoreHandle_t s_data_lock;
static account_result_t s_data_results[MAX_ACCOUNTS];
static history_t s_data_hist[MAX_ACCOUNTS];
static uint32_t s_data_version;
static uint32_t s_data_generation;
static volatile bool s_fetch_active;
static volatile bool s_fetch_net_ok;
static volatile bool s_fetch_refresh_now;
static volatile bool s_fetch_busy;
static volatile bool s_fetch_pause_req;
static volatile bool s_fetch_paused;
static TaskHandle_t s_fetch_task;
static settings_t s_fetch_cfg;

static void fetch_wakeup(void)
{
    if (s_fetch_task) xTaskNotifyGive(s_fetch_task);
}

static void fetch_request_refresh(void)
{
    s_fetch_refresh_now = true;
    fetch_wakeup();
}

// Sleep until timeout or a wakeup from the main task (config / manual refresh).
// Short slices let the task re-check power/network state cheaply.
static void fetch_task_sleep(uint32_t ms)
{
    if (ms == 0) return;
    if (ms > 1000) ms = 1000;
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms));
}

static void shared_data_reset(bool err_net)
{
    xSemaphoreTake(s_data_lock, portMAX_DELAY);
    memset(s_data_results, 0, sizeof(s_data_results));
    memset(s_data_hist, 0, sizeof(s_data_hist));
    if (err_net) {
        for (int i = 0; i < MAX_ACCOUNTS; i++) s_data_results[i].err = USAGE_ERR_NET;
    }
    s_data_generation++;
    s_data_version++;
    web_reset_accounts();
    xSemaphoreGive(s_data_lock);
}

static void shared_data_net_lost(void)
{
    xSemaphoreTake(s_data_lock, portMAX_DELAY);
    for (int i = 0; i < MAX_ACCOUNTS; i++) s_data_results[i].err = USAGE_ERR_NET;
    s_data_generation++;  // discard any in-flight fetch result
    s_data_version++;
    xSemaphoreGive(s_data_lock);
}

// Copies the latest shared results/history into main-task-owned buffers when
// the version changed. Returns true if the caller should redraw immediately.
static bool shared_data_snapshot(account_result_t *out_results, history_t *out_hist,
                                 uint32_t *seen_version)
{
    bool changed = false;
    xSemaphoreTake(s_data_lock, portMAX_DELAY);
    if (*seen_version != s_data_version) {
        *seen_version = s_data_version;
        memcpy(out_results, s_data_results, sizeof(s_data_results));
        memcpy(out_hist, s_data_hist, sizeof(s_data_hist));
        changed = true;
    }
    xSemaphoreGive(s_data_lock);
    return changed;
}

static void fetch_task(void *arg)
{
    (void)arg;
    uint32_t next_cycle_ms = now_ms();
    bool was_active = false;

    while (1) {
        if (s_fetch_pause_req) {
            s_fetch_paused = true;
            while (s_fetch_pause_req) vTaskDelay(pdMS_TO_TICKS(20));
            s_fetch_paused = false;
            was_active = false;
            next_cycle_ms = now_ms();
            continue;
        }
        if (!s_fetch_active) {
            was_active = false;
            fetch_task_sleep(500);
            next_cycle_ms = now_ms();
            continue;
        }
        if (!was_active) {
            was_active = true;
            next_cycle_ms = now_ms();
        }
        if (!s_fetch_net_ok) {
            fetch_task_sleep(500);
            next_cycle_ms = now_ms();
            continue;
        }
        if (s_fetch_refresh_now) {
            s_fetch_refresh_now = false;
            next_cycle_ms = now_ms();
        }

        uint32_t now = now_ms();
        int32_t remain = (int32_t)(next_cycle_ms - now);
        if (remain > 0) {
            fetch_task_sleep((uint32_t)remain);
            continue;
        }

        settings_get(&s_fetch_cfg);
        uint8_t count = s_fetch_cfg.account_count;
        if (count == 0) {
            next_cycle_ms = now_ms() + 5000;
            continue;
        }

        uint32_t gen;
        xSemaphoreTake(s_data_lock, portMAX_DELAY);
        gen = s_data_generation;
        xSemaphoreGive(s_data_lock);

        bool cycle_error = false;
        bool restart = false;

        for (uint8_t i = 0; i < count; i++) {
            if (!s_fetch_active || !s_fetch_net_ok) {
                restart = true;
                break;
            }

            if (s_fetch_pause_req) {
                restart = true;
                break;
            }
            account_result_t work;
            bool stale = false;
            xSemaphoreTake(s_data_lock, portMAX_DELAY);
            if (s_data_generation != gen) {
                stale = true;
            } else {
                work = s_data_results[i];  // keep old valid fields on failure
            }
            xSemaphoreGive(s_data_lock);
            if (stale) {
                restart = true;
                break;
            }

            const account_t *acc = &s_fetch_cfg.accounts[i];
            s_fetch_busy = true;
            usage_err_t err;
            if (acc->type == ACC_TYPE_DEEPSEEK) {
                err = deepseek_fetch(acc->api_key, &work);
            } else {
                err = usage_fetch(acc->api_key, &work);
            }
            s_fetch_busy = false;

            bool wrote = false;
            xSemaphoreTake(s_data_lock, portMAX_DELAY);
            if (s_data_generation == gen && s_fetch_active && s_fetch_net_ok) {
                s_data_results[i] = work;
                if (err == USAGE_OK) {
                    record_history(&s_data_hist[i], acc->type, &work);
                }
                s_data_version++;
                web_update_account(i, &work);
                wrote = true;
            }
            xSemaphoreGive(s_data_lock);

            if (!wrote) {
                restart = true;
                break;
            }
            if (err != USAGE_OK) cycle_error = true;
            if (s_fetch_refresh_now) {
                restart = true;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(1));  // yield between accounts
        }

        if (restart) {
            next_cycle_ms = now_ms();
            continue;
        }
        next_cycle_ms = now_ms() + (cycle_error ? 15000 : (uint32_t)s_fetch_cfg.refresh_sec * 1000);
    }
}

static void led_for_accounts(const settings_t *cfg, const account_result_t *results, bool net)
{
    if (!net) {
        led_breath_color(60, 0, 0);  // red: network down
        return;
    }
    if (cfg->account_count == 0) {
        led_breath_color(60, 25, 0);  // amber: nothing configured
        return;
    }
    int worst = 0;  // 0 = ok, 1 = warn, 2 = bad
    for (uint8_t i = 0; i < cfg->account_count; i++) {
        const account_result_t *r = &results[i];
        if (r->err != USAGE_OK) {
            worst = 2;
            continue;
        }
        if (cfg->accounts[i].type == ACC_TYPE_DEEPSEEK) {
            if (!r->ds_available) worst = 2;
            else if (r->ds_total <= 10.0 && worst < 1) worst = 1;
        } else {
            int max_pct = r->rolling.percent;
            if (r->weekly.percent > max_pct) max_pct = r->weekly.percent;
            if (r->monthly.percent > max_pct) max_pct = r->monthly.percent;
            bool limited = r->rolling.limited || r->weekly.limited || r->monthly.limited;
            if (limited || max_pct >= 90) worst = 2;
            else if (max_pct >= 75 && worst < 1) worst = 1;
        }
    }
    if (worst >= 2) led_breath_color(60, 0, 0);        // red
    else if (worst == 1) led_breath_color(60, 25, 0);  // amber
    else led_breath_color(0, 45, 0);                   // green
}

// Applies the LED mode configured on the web page.
static void led_update(const settings_t *cfg, const account_result_t *results, bool net, bool fetching)
{
    uint32_t now = now_ms();
    switch (cfg->led_mode) {
    case LED_MODE_OFF:
        led_output(0, 0, 0);
        return;
    case LED_MODE_RED: {
        uint32_t bri = cfg->led_brightness;
        led_output((uint8_t)(255 * bri / 100), 0, 0);
        return;
    }
    case LED_MODE_GREEN: {
        uint32_t bri = cfg->led_brightness;
        led_output(0, (uint8_t)(255 * bri / 100), 0);
        return;
    }
    case LED_MODE_RAINBOW: {
        static const uint8_t pal[6][3] = {
            { 255, 0, 0 }, { 255, 90, 0 }, { 255, 220, 0 },
            { 0, 200, 0 }, { 0, 90, 255 }, { 170, 0, 255 },
        };
        uint32_t step = now / 260;
        const uint8_t *c = pal[step % 6];
        uint32_t bri = cfg->led_brightness;
        if (step & 1) bri = bri * 45 / 100;  // blink: alternating bright / dim
        led_output((uint8_t)(c[0] * bri / 100),
                   (uint8_t)(c[1] * bri / 100),
                   (uint8_t)(c[2] * bri / 100));
        return;
    }
    case LED_MODE_STATUS:
    default:
        if (fetching) {
            led_breath_color(20, 20, 60);  // blue-ish while fetching
            return;
        }
        led_for_accounts(cfg, results, net);
        return;
    }
}

// Picks the mood to display: if the wanted mood is disabled in face_mask, fall
// back to the closest enabled mood so the mascot always has something to show.
static uint8_t pick_face_mood(uint8_t wanted, uint8_t mask)
{
    if (wanted > FACE_RACING) wanted = FACE_HAPPY;
    if (mask & (1u << wanted)) return wanted;
    static const uint8_t fallback[7][6] = {
        { FACE_HAPPY, FACE_WORRIED, FACE_STRESSED, FACE_DIZZY, FACE_SLEEPY, FACE_RACING },     // from IDLE
        { FACE_IDLE, FACE_WORRIED, FACE_STRESSED, FACE_DIZZY, FACE_SLEEPY, FACE_RACING },      // from HAPPY
        { FACE_HAPPY, FACE_IDLE, FACE_STRESSED, FACE_DIZZY, FACE_SLEEPY, FACE_RACING },        // from WORRIED
        { FACE_WORRIED, FACE_HAPPY, FACE_IDLE, FACE_DIZZY, FACE_SLEEPY, FACE_RACING },         // from STRESSED
        { FACE_WORRIED, FACE_HAPPY, FACE_IDLE, FACE_STRESSED, FACE_SLEEPY, FACE_RACING },      // from DIZZY
        { FACE_IDLE, FACE_HAPPY, FACE_WORRIED, FACE_STRESSED, FACE_DIZZY, FACE_RACING },       // from SLEEPY
        { FACE_HAPPY, FACE_IDLE, FACE_WORRIED, FACE_STRESSED, FACE_DIZZY, FACE_SLEEPY },       // from RACING
    };
    for (int i = 0; i < 6; i++) {
        uint8_t m = fallback[wanted][i];
        if (mask & (1u << m)) return m;
    }
    return wanted;
}

// Returns the next enabled expression in a fixed show order (used for the
// standby expression rotation when several expressions are enabled).
static uint8_t next_enabled_mood(uint8_t current, uint8_t mask)
{
    static const uint8_t order[7] = {
        FACE_HAPPY, FACE_RACING, FACE_IDLE, FACE_WORRIED, FACE_STRESSED, FACE_DIZZY, FACE_SLEEPY,
    };
    int start = 0;
    for (int i = 0; i < 7; i++) {
        if (order[i] == current) {
            start = i;
            break;
        }
    }
    for (int step = 1; step <= 7; step++) {
        uint8_t m = order[(start + step) % 7];
        if (mask & (1u << m)) return m;
    }
    return current;
}

// One-line summary for the standby clock: the most critical account.
static void build_clock_summary(const settings_t *cfg, const account_result_t *results,
                                bool net, char *out, size_t n)
{
    if (!net) {
        snprintf(out, n, "NO WIFI");
        return;
    }
    if (cfg->account_count == 0) {
        snprintf(out, n, "NO ACCOUNT");
        return;
    }

    int best = -1;
    int best_score = -1;
    for (uint8_t i = 0; i < cfg->account_count; i++) {
        const account_result_t *r = &results[i];
        if (r->err != USAGE_OK) continue;
        int score;
        if (cfg->accounts[i].type == ACC_TYPE_DEEPSEEK) {
            score = !r->ds_available ? 1000 : (r->ds_total <= 10.0 ? 900 : 100);
        } else {
            int p = r->rolling.percent;
            if (r->weekly.percent > p) p = r->weekly.percent;
            if (r->monthly.percent > p) p = r->monthly.percent;
            bool maxed = p >= 100 || r->rolling.limited || r->weekly.limited || r->monthly.limited;
            score = maxed ? 1100 : p;
        }
        if (score > best_score) {
            best_score = score;
            best = i;
        }
    }
    if (best < 0) {
        snprintf(out, n, "NO DATA");
        return;
    }

    const account_result_t *r = &results[best];
    char val[16];
    if (cfg->accounts[best].type == ACC_TYPE_DEEPSEEK) {
        if (!r->ds_available) snprintf(val, sizeof(val), "N/A");
        else snprintf(val, sizeof(val), "%.2f", r->ds_total);
    } else {
        int p = r->rolling.percent;
        if (r->weekly.percent > p) p = r->weekly.percent;
        if (r->monthly.percent > p) p = r->monthly.percent;
        bool maxed = p >= 100 || r->rolling.limited || r->weekly.limited || r->monthly.limited;
        if (maxed) snprintf(val, sizeof(val), "MAX");
        else snprintf(val, sizeof(val), "%d%%", p);
    }
    int max_name = 15 - (int)strlen(val) - 1;
    if (max_name < 3) max_name = 3;
    char name[ACC_NAME_LEN + 1];
    snprintf(name, sizeof(name), "%s", cfg->accounts[best].name);
    if ((int)strlen(name) > max_name) name[max_name] = '\0';
    snprintf(out, n, "%.*s %.*s", max_name, name, 11, val);
}

static void render_page(uint8_t lang, const settings_t *cfg, const account_result_t *results,
                        uint8_t page, bool net, bool animate, uint8_t page_total)
{
    if (cfg->account_count == 0) {
        char ip[16];
        if (!wifi_get_ip_str(ip, sizeof(ip))) snprintf(ip, sizeof(ip), "no ip");
        ui_message_screen(lang, UI_MSG_NO_KEY, ip);
        return;
    }
    if (!net) {
        ui_message_screen(lang, UI_MSG_NO_NETWORK, cfg->ssid);
        return;
    }
    uint8_t flags = cfg->display_flags;
    uint8_t base_pages = total_pages(cfg->account_count, flags);
    if (base_pages == 0) return;
    if (page_total == 0) return;
    if (page >= base_pages || page >= page_total) page = 0;

    page_kind_t kind;
    uint8_t ai;
    resolve_page(page, cfg->account_count, flags, &kind, &ai);

    if (animate) display_alt_begin();
    if (kind == PAGE_SUMMARY) {
        ui_summary_screen(lang, cfg, results, page, page_total);
    } else {
        const account_t *acc = &cfg->accounts[ai];
        const account_result_t *r = &results[ai];
        if (kind == PAGE_USAGE) {
            if (r->err == USAGE_OK) {
                if (acc->type == ACC_TYPE_DEEPSEEK) {
                    ui_deepseek_screen(lang, acc->name, page, page_total, r, flags);
                } else {
                    ui_usage_screen(lang, acc->name, page, page_total, r, flags);
                }
            } else {
                ui_error_from_usage(lang, acc->name, page, page_total, r);
            }
        } else {
            ui_trend_screen(lang, acc->name, page, page_total, acc->type, r, &s_ui_hist[ai]);
        }
    }
    if (animate) display_alt_slide(6, 18);
}

static void monitor_loop(void)
{
    char ip[16] = "";
    bool net_now = wifi_sta_has_ip();
    if (net_now) {
        if (!wifi_get_ip_str(ip, sizeof(ip))) net_now = false;
    }
    web_set_net(false, net_now, ip);
    char web_ip[16];
    memcpy(web_ip, ip, sizeof(web_ip));
    bool web_net = net_now;
    time_sync_start();

    account_result_t results[MAX_ACCOUNTS];
    uint32_t seen_version = 0;
    shared_data_reset(true);
    shared_data_snapshot(results, s_ui_hist, &seen_version);

    if (!s_fetch_task) {
        if (xTaskCreate(fetch_task, "fetch", 12288, NULL, 1, &s_fetch_task) != pdPASS) {
            ESP_LOGE(TAG, "fetch task create failed");
        }
    }
    s_fetch_active = true;
    s_fetch_net_ok = wifi_sta_has_ip();
    fetch_request_refresh();

    settings_t cfg;
    settings_get(&cfg);
    display_set_contrast(cfg.screen_contrast);

    uint8_t page = 0;
    uint32_t start_ms = now_ms();
    uint32_t last_rotate = start_ms;
    uint32_t last_render = 0;
    uint32_t last_reconnect = start_ms;
    uint32_t reconnect_delay_ms = 5000;  // exponential backoff, capped at 60 s
    uint32_t last_led = 0;
    uint32_t last_input = start_ms;
    uint32_t last_net_report = start_ms;
    uint32_t last_touch_scan = start_ms;
    uint32_t last_temp_update = start_ms;
    bool ota_fetch_paused = false;
    ota_job_t ota_pending_job = OTA_JOB_NONE;
    bool ota_prev_available = false;
    uint32_t ota_notice_until = 0;
    bool first = true;
    bool net_state = true;
    bool animate_next = false;
    bool auto_paused = false;      // paused by a manual BOOT page switch
    uint8_t touch_pending = 0;     // newly-pressed touch events not yet handled
    uint32_t last_manual = 0;
    disp_mode_t disp = DISP_PAGE;
    uint8_t standby_item = 0;      // 0 = clock, 1 = mascot face
    uint8_t standby_face_mood = FACE_HAPPY;  // expression currently shown in standby
    uint32_t last_standby_rotate = 0;
    uint8_t applied_contrast = cfg.screen_contrast;
    uint8_t applied_flip = cfg.display_flip;
    settings_t prev;
    memset(&prev, 0, sizeof(prev));

    while (1) {
        uint32_t now = now_ms();
        // Settings only change from the LAN web save handler; avoid copying
        // the whole settings snapshot every loop tick.
        bool cfg_changed = web_consume_config_changed();
        if (first) cfg_changed = true;
        if (cfg_changed) settings_get(&cfg);
        uint8_t lang = cfg.lang;
        uint8_t count = cfg.account_count;
        bool pure_mode = (cfg.screen_mode == SCREEN_MODE_CLOCK ||
                          cfg.screen_mode == SCREEN_MODE_FACE);
        ota_info_t oinfo;
        ota_get_info(&oinfo);
        bool ota_available = oinfo.available && oinfo.version[0];
        if (ota_available != ota_prev_available) {
            ota_prev_available = ota_available;
            if (ota_available) {
                ota_notice_until = now + 4000;
                ESP_LOGI(TAG, "OTA notice: v%s released %d days ago", oinfo.version, oinfo.days);
            } else {
                ota_notice_until = 0;
            }
            last_render = 0;
        }
        if (ota_notice_until && (int32_t)(now - ota_notice_until) >= 0) {
            ota_notice_until = 0;
            last_render = 0;
        }
        uint8_t data_pages = total_pages(count, cfg.display_flags);
        uint8_t tp = (uint8_t)(data_pages + ((ota_available && !pure_mode) ? 1 : 0));
        // Sanity-check the rotation interval at point of use: a corrupted/zero
        // value must never make the rotation condition fire every loop tick.
        uint16_t rot_sec = (cfg.rotate_sec >= MIN_ROTATE_SEC && cfg.rotate_sec <= MAX_ROTATE_SEC)
                               ? cfg.rotate_sec : DEFAULT_ROTATE_SEC;
        uint32_t rot_ms = (uint32_t)rot_sec * 1000UL;
        // Keep the page index valid when display_flags shrinks the page count.
        if (tp > 0 && page >= tp) {
            page = (uint8_t)(page % tp);
            animate_next = false;
            last_render = 0;
        }

        // Pull fresh results/history produced by the background fetch task.
        if (shared_data_snapshot(results, s_ui_hist, &seen_version)) {
            last_render = 0;
        }

        if (cfg.screen_contrast != applied_contrast) {
            applied_contrast = cfg.screen_contrast;
            display_set_contrast(applied_contrast);
        }
        if (cfg.display_flip != applied_flip) {
            applied_flip = cfg.display_flip;
            display_set_flip(applied_flip != 0);
            last_render = 0;
        }

        // Settings changed from the LAN web page (or first iteration):
        // only reset the fetch state when accounts/refresh changed; LED,
        // screen or language tweaks are applied in place.
        if (cfg_changed) {
            bool reset_all = first;
            if (!first) {
                // OLED address / I2C pins are applied at display init, so a change
                // from the LAN web page requires a reboot.
                if (cfg.oled_addr != prev.oled_addr ||
                    cfg.oled_sda != prev.oled_sda ||
                    cfg.oled_scl != prev.oled_scl) {
                    ESP_LOGI(TAG, "OLED config changed (addr 0x%02X SDA=%d SCL=%d), restarting",
                             cfg.oled_addr, cfg.oled_sda, cfg.oled_scl);
                    esp_restart();
                }
                if (cfg.account_count != prev.account_count ||
                    cfg.refresh_sec != prev.refresh_sec ||
                    memcmp(cfg.accounts, prev.accounts, sizeof(cfg.accounts)) != 0) {
                    reset_all = true;
                }
                if (cfg.lang != prev.lang) last_render = 0;
                if (cfg.rotate_sec != prev.rotate_sec) {
                    last_rotate = now;
                    last_standby_rotate = now;
                }
                // Web activity counts as user interaction: wake the screen.
                last_input = now;
                if (disp != DISP_PAGE) {
                    last_rotate = now;
                    last_standby_rotate = now;
                    animate_next = false;
                }
                disp = DISP_PAGE;
            }
            if (first || cfg.screen_mode != prev.screen_mode) {
                last_rotate = now;
                last_standby_rotate = now;
                animate_next = false;
                if (cfg.screen_mode == SCREEN_MODE_FACE) {
                    bool have_data = false;
                    for (uint8_t i = 0; i < cfg.account_count && i < MAX_ACCOUNTS; i++) {
                        if (results[i].err == USAGE_OK) { have_data = true; break; }
                    }
                    uint8_t mood = have_data
                                       ? compute_face_mood(&cfg, results, net_state)
                                       : FACE_IDLE;
                    standby_face_mood = pick_face_mood(mood, cfg.face_mask);
                }
            } else if (cfg.screen_mode == SCREEN_MODE_FACE &&
                       cfg.face_mask != prev.face_mask) {
                // Mask edited while already showing pure face: drop a now
                // disabled expression immediately instead of waiting a rotation.
                standby_face_mood = pick_face_mood(standby_face_mood, cfg.face_mask);
            }
            ESP_LOGI(TAG, "config applied%s: accounts=%u refresh=%lu rotate=%u lang=%u led=%u mode=%u",
                     reset_all ? " (reset)" : "", count,
                     (unsigned long)cfg.refresh_sec, rot_sec, lang, cfg.led_mode, cfg.screen_mode);
            if (reset_all) {
                shared_data_reset(true);
                shared_data_snapshot(results, s_ui_hist, &seen_version);
                fetch_request_refresh();
                page = 0;
                last_rotate = now;
                last_standby_rotate = now;
                animate_next = false;
                auto_paused = false;
                reconnect_delay_ms = 5000;
                last_reconnect = now;
            }
            last_render = 0;
            prev = cfg;
            first = false;
        }

        if ((uint32_t)(now - last_temp_update) >= 5000) {
            last_temp_update = now;
            temp_update();
        }

        btn_event_t btn = button_poll();
        // Touch scanning at ~50 Hz (20 ms) is enough for debounce/response and
        // halves pad drive pulses, settling current and CPU wakeups.
        uint8_t touch_new = 0;
        if ((uint32_t)(now - last_touch_scan) >= 20) {
            last_touch_scan = now;
            touch_new = touch_scan();
        }
        // Handle one touch event set per tick; never merge a deferred event
        // with a fresh press (which could fake a simultaneous two-pad touch).
        uint8_t touch_event = touch_pending ? touch_pending : touch_new;
        touch_pending = touch_pending ? touch_new : 0;
        bool was_page = (disp == DISP_PAGE);

        if (btn != BTN_NONE || touch_event) last_input = now;

        if (btn == BTN_LONG) {
            ESP_LOGI(TAG, "long press: switching to provisioning portal");
            s_fetch_active = false;
            s_fetch_net_ok = false;
            fetch_wakeup();
            if (s_sta_netif) esp_wifi_disconnect();
            portal_run();
            return;
        }
        if (btn == BTN_SHORT) {
            if (!was_page) {
                // Waking from clock / screen off only: no page change. Any touch
                // in the same tick is also a wake-only event, so drop it here
                // instead of letting it fire as a page action on the next tick.
                last_render = 0;
                animate_next = false;
                touch_pending = 0;
            } else if (!pure_mode && tp > 1) {
                ESP_LOGI(TAG, "short press: next page, auto rotation paused");
                page = (uint8_t)((page + 1) % tp);
                last_rotate = now;
                auto_paused = true;
                last_manual = now;
                animate_next = true;
                last_render = 0;
                if (touch_event) touch_pending = touch_event;  // handle on next tick
            } else {
                ESP_LOGI(TAG, "short press: refresh now");
                fetch_request_refresh();
                if (touch_event) touch_pending = touch_event;
            }
        } else if (touch_event) {
            uint8_t touch_pressed = touch_event;
            if (!was_page) {
                // Waking from clock / screen off only: no page change.
                last_render = 0;
                animate_next = false;
            } else if (!pure_mode && tp > 1) {
                bool left = (touch_pressed & TOUCH_PAD_LEFT) != 0;
                bool right = (touch_pressed & TOUCH_PAD_RIGHT) != 0;
                if (left && right) {
                    ESP_LOGI(TAG, "both touch pads: refresh now");
                    fetch_request_refresh();
                } else {
                    if (left) page = (uint8_t)((page + tp - 1) % tp);
                    else page = (uint8_t)((page + 1) % tp);
                    ESP_LOGI(TAG, "touch %s: page %u/%u, auto rotation paused",
                             left ? "left" : "right", (unsigned)(page + 1), (unsigned)tp);
                    last_rotate = now;
                    auto_paused = true;
                    last_manual = now;
                    animate_next = true;
                    last_render = 0;
                }
            } else {
                ESP_LOGI(TAG, "touch pad: refresh now");
                fetch_request_refresh();
            }
        }

        bool net = wifi_sta_has_ip();
        // Keep /status in sync with the STA link state and DHCP IP.
        if (net != web_net || (uint32_t)(now - last_net_report) >= 1000) {
            last_net_report = now;
            char cur_ip[16] = "";
            if (net && !wifi_get_ip_str(cur_ip, sizeof(cur_ip))) net = false;
            if (net != web_net || strcmp(cur_ip, web_ip) != 0) {
                memcpy(web_ip, cur_ip, sizeof(web_ip));
                web_net = net;
                web_set_net(false, net, cur_ip);
            }
        }
        if (!net) {
            if ((uint32_t)(now - last_reconnect) >= reconnect_delay_ms) {
                last_reconnect = now;
                uint32_t next_delay = reconnect_delay_ms < 60000
                                          ? reconnect_delay_ms * 2 : 60000;
                if (next_delay > 60000) next_delay = 60000;
                ESP_LOGW(TAG, "no IP, reconnecting to '%s' (next retry in %lu ms)",
                         cfg.ssid, (unsigned long)next_delay);
                if (wifi_apply_sta_config()) {
                    esp_err_t cerr = esp_wifi_connect();
                    if (cerr != ESP_OK) {
                        ESP_LOGW(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(cerr));
                    }
                }
                reconnect_delay_ms = next_delay;
            }
            if (net_state) {
                net_state = false;
                s_fetch_net_ok = false;
                shared_data_net_lost();
                shared_data_snapshot(results, s_ui_hist, &seen_version);
                fetch_wakeup();
                last_render = 0;
            }
        } else {
            if (!net_state || !s_fetch_net_ok) {
                net_state = true;
                s_fetch_net_ok = true;
                reconnect_delay_ms = 5000;
                last_reconnect = now;
                fetch_request_refresh();
            }
        }

        // OTA check/install jobs run in a one-shot worker task; pause the
        // fetch task while it holds the HTTPS client to keep heap/stack headroom.
        if (!ota_fetch_paused) {
            if (ota_pending_job == OTA_JOB_NONE) {
                ota_job_t job = ota_next_job(net);
                if (job != OTA_JOB_NONE) {
                    ota_pending_job = job;
                    s_fetch_pause_req = true;
                    fetch_wakeup();
                }
            } else if (s_fetch_paused) {
                if (!net) {
                    // Network dropped while waiting for fetch to pause: cancel.
                    s_fetch_pause_req = false;
                    fetch_wakeup();
                    ota_pending_job = OTA_JOB_NONE;
                } else if (ota_start_job(ota_pending_job)) {
                    ota_fetch_paused = true;
                    ESP_LOGI(TAG, "OTA %s started (fetch paused)",
                             ota_pending_job == OTA_JOB_INSTALL ? "install" : "check");
                    ota_pending_job = OTA_JOB_NONE;
                } else {
                    s_fetch_pause_req = false;
                    fetch_wakeup();
                    ota_pending_job = OTA_JOB_NONE;
                }
            }
        } else if (!ota_is_running()) {
            ota_fetch_paused = false;
            s_fetch_pause_req = false;
            s_fetch_active = true;
            s_fetch_net_ok = net;
            fetch_request_refresh();
            ESP_LOGI(TAG, "OTA task finished, fetch resumed");
        }

        // Idle handling: standby (clock / mascot face / both rotating), then screen off.
        uint32_t idle = now - last_input;
        disp_mode_t want = DISP_PAGE;
        if (cfg.screen_timeout_sec > 0 && idle >= (uint32_t)cfg.screen_timeout_sec * 1000UL) {
            want = DISP_OFF;
        } else if (!pure_mode && cfg.clock_timeout_sec > 0 &&
                   idle >= (uint32_t)cfg.clock_timeout_sec * 1000UL) {
            want = DISP_STANDBY;
        }
        // Idempotent; also retries a failed panel power transition (throttled
        // inside display.c) while the desired state differs from s_panel_on.
        display_set_power(want != DISP_OFF);
        if (want != disp) {
            if (want == DISP_PAGE) {
                last_rotate = now;
                animate_next = false;
            } else if (want == DISP_STANDBY) {
                standby_item = (cfg.standby_mode == STANDBY_FACE) ? 1 : 0;
                standby_face_mood = pick_face_mood(compute_face_mood(&cfg, results, net), cfg.face_mask);
                last_standby_rotate = now;
                animate_next = false;
            }
            disp = want;
            last_render = 0;
        }

        // Standby / pure-face expression cycling: clock <-> mascot face in
        // STANDBY_BOTH, or expression rotation in STANDBY_FACE / pure face mode.
        bool pure_page = (disp == DISP_PAGE && pure_mode);
        bool pure_face = (pure_page && cfg.screen_mode == SCREEN_MODE_FACE);
        bool standby_face = (disp == DISP_STANDBY && cfg.standby_mode == STANDBY_FACE);
        bool standby_both = (disp == DISP_STANDBY && cfg.standby_mode == STANDBY_BOTH);
        if ((standby_face || standby_both || pure_face) &&
            (uint32_t)(now - last_standby_rotate) >= rot_ms) {
            last_standby_rotate = now;
            if (standby_face || pure_face) {
                uint8_t next = next_enabled_mood(standby_face_mood, cfg.face_mask);
                if (next != standby_face_mood) {
                    standby_face_mood = next;
                    animate_next = true;
                }
                last_render = 0;
            } else {
                if (standby_item == 1) {
                    standby_face_mood = next_enabled_mood(standby_face_mood, cfg.face_mask);
                }
                standby_item ^= 1;
                animate_next = true;
                last_render = 0;
            }
        }

        // Auto rotation resumes after a quiet period following a manual page switch.
        if (auto_paused && (pure_mode || tp <= 1 ||
                            (uint32_t)(now - last_manual) >= AUTO_ROTATE_PAUSE_MS)) {
            auto_paused = false;
            last_rotate = now;
            ESP_LOGI(TAG, "auto rotation resumed");
        }

        // Rotate OLED pages.
        if (!auto_paused && !pure_mode && disp == DISP_PAGE && tp > 1 &&
            (uint32_t)(now - last_rotate) >= rot_ms) {
            last_rotate = now;
            page = (uint8_t)((page + 1) % tp);
            animate_next = true;
            last_render = 0;
            ESP_LOGI(TAG, "auto rotate: page %u/%u (rotate=%u s)",
                     (unsigned)(page + 1), (unsigned)tp, (unsigned)rot_sec);
        }

        // Network fetching runs in fetch_task; this loop only renders the
        // latest snapshot, so HTTPS/TLS latency never blocks the OLED or keys.

        bool notice_active = (ota_available && ota_notice_until &&
                              (int32_t)(now - ota_notice_until) < 0);
        if (disp != DISP_OFF && notice_active) {
            if (last_render == 0 || (uint32_t)(now - last_render) >= 1000) {
                if (animate_next) display_alt_begin();
                ui_ota_screen(lang, oinfo.version, oinfo.days);
                if (animate_next) display_alt_slide(6, 18);
                animate_next = false;
                last_render = now_ms();
                if (last_render == 0) last_render = 1;
            }
        } else if (disp == DISP_STANDBY || pure_page) {
            bool show_face;
            if (pure_page) show_face = (cfg.screen_mode == SCREEN_MODE_FACE);
            else if (cfg.standby_mode == STANDBY_FACE) show_face = true;
            else if (cfg.standby_mode == STANDBY_CLOCK) show_face = false;
            else show_face = (standby_item == 1);

            uint32_t period = show_face ? 80 : 1000;
            if (last_render == 0 || (uint32_t)(now - last_render) >= period) {
                if (animate_next) display_alt_begin();
                if (show_face) {
                    face_render(now_ms(), standby_face_mood, (cfg.face_mask & FACE_MASK_RACING) != 0);
                } else {
                    char summary[32];
                    build_clock_summary(&cfg, results, net, summary, sizeof(summary));
                    ui_clock_screen(cfg.tz_offset, summary);
                }
                if (animate_next) display_alt_slide(6, 18);
                animate_next = false;
                last_render = now_ms();
                if (last_render == 0) last_render = 1;
            }
        } else if (disp == DISP_PAGE && !pure_mode) {
            if (last_render == 0 || (uint32_t)(now - last_render) >= 1000) {
                bool ota_page = (ota_available && page == data_pages);
                if (ota_page) {
                    if (animate_next) display_alt_begin();
                    ui_ota_screen(lang, oinfo.version, oinfo.days);
                    if (animate_next) display_alt_slide(6, 18);
                } else {
                    render_page(lang, &cfg, results, page, net, animate_next, tp);
                }
                animate_next = false;
                last_render = now_ms();
                if (last_render == 0) last_render = 1;
            }
        }

        if ((uint32_t)(now - last_led) >= 100) {
            last_led = now;
            led_update(&cfg, results, net, net && s_fetch_busy);
        }

        // Short tick keeps button/rotation timing and face animation smooth
        // without busy-waiting (fetch/TLS work runs in the background task).
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    led_init();
    button_init();
    touch_init();
    if (temp_init()) temp_update();

    settings_init();
    ota_init();

    s_data_lock = xSemaphoreCreateMutex();
    if (!s_data_lock) {
        ESP_LOGE(TAG, "failed to create data mutex");
        esp_restart();
    }

    // Import optional settings written by the web flasher (provision partition)
    // before initialising the display so a configured OLED address / pins apply.
    provision_import_and_clear();

    settings_t cfg;
    settings_get(&cfg);

    if (display_init(cfg.oled_addr, cfg.oled_sda, cfg.oled_scl) != ESP_OK) {
        ESP_LOGE(TAG, "OLED init failed (addr 0x%02X SDA=%d SCL=%d), continuing without display",
                 cfg.oled_addr, cfg.oled_sda, cfg.oled_scl);
    } else {
        display_set_flip(cfg.display_flip != 0);
        uint8_t detected = display_i2c_addr();
        if (detected != cfg.oled_addr) {
            ESP_LOGI(TAG, "OLED auto-detected at 0x%02X (configured 0x%02X), saving address",
                     detected, cfg.oled_addr);
            cfg.oled_addr = detected;
            if (!settings_set(&cfg)) {
                ESP_LOGW(TAG, "failed to save auto-detected OLED address");
            }
        }
    }

    wifi_init();
    web_start();
    web_set_net(false, false, "");
    ota_mark_valid();

    display_set_contrast(cfg.screen_contrast);

    if (cfg.ssid[0]) {
        ui_message_screen(cfg.lang, UI_MSG_CONNECTING, cfg.ssid);
        // brief pause so the splash is visible before the blocking connect
        vTaskDelay(pdMS_TO_TICKS(300));
        if (wifi_sta_connect(15000)) {
            ESP_LOGI(TAG, "connected to '%s'", cfg.ssid);
            // Show the IP for a moment so the web UI is easy to find.
            char ip[16];
            if (wifi_get_ip_str(ip, sizeof(ip))) {
                ui_message_screen(cfg.lang, UI_MSG_CONNECTED, ip);
                if (cfg.led_mode == LED_MODE_OFF) led_output(0, 0, 0);
                else led_breath_color(0, 45, 0);
                vTaskDelay(pdMS_TO_TICKS(2500));
            }
            monitor_loop();
        } else {
            ESP_LOGW(TAG, "could not join '%s', starting portal", cfg.ssid);
        }
    }

    portal_run();
}
