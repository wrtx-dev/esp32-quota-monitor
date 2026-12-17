#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_netif_sntp.h"
#include "nvs_flash.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "config.h"
#include "settings.h"
#include "display.h"
#include "led.h"
#include "usage.h"
#include "ui.h"
#include "web.h"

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

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        ESP_LOGW(TAG, "STA disconnected");
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "got ip " IPSTR, IP2STR(&e->ip_info.ip));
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
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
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

static void wifi_apply_sta_config(void)
{
    settings_t cfg;
    settings_get(&cfg);
    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    strncpy((char *)wc.sta.ssid, cfg.ssid, sizeof(wc.sta.ssid) - 1);
    strncpy((char *)wc.sta.password, cfg.pass, sizeof(wc.sta.password) - 1);
    wc.sta.threshold.authmode = WIFI_AUTH_OPEN;  // accept open/WPA/WPA2/WPA3
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = false;
    esp_wifi_set_config(WIFI_IF_STA, &wc);
}

// Blocking connect with LED feedback and timeout.
static bool wifi_sta_connect(uint32_t timeout_ms)
{
    settings_t cfg;
    settings_get(&cfg);
    if (!cfg.ssid[0]) return false;

    wifi_apply_sta_config();
    esp_wifi_connect();

    settings_t scfg;
    settings_get(&scfg);
    bool led_off = (scfg.led_mode == LED_MODE_OFF);

    uint32_t start = now_ms();
    while ((uint32_t)(now_ms() - start) < timeout_ms) {
        if (wifi_sta_has_ip()) return true;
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
    ESP_LOGI(TAG, "entering provisioning portal, AP '%s'", AP_SSID);

    if (s_sta_netif) {
        esp_wifi_disconnect();
    }
    s_ap_netif = esp_netif_create_default_wifi_ap();

    wifi_config_t ap;
    memset(&ap, 0, sizeof(ap));
    strncpy((char *)ap.ap.ssid, AP_SSID, sizeof(ap.ap.ssid) - 1);
    ap.ap.ssid_len = strlen(AP_SSID);
    strncpy((char *)ap.ap.password, AP_PASS, sizeof(ap.ap.password) - 1);
    ap.ap.channel = 1;
    ap.ap.max_connection = 4;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;

    // APSTA keeps scanning available while the setup AP is up.
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    vTaskDelay(pdMS_TO_TICKS(100));

    web_set_net(true, false, "192.168.4.1");
    web_dns_start();
    ui_portal_screen();

    uint32_t start = now_ms();
    const uint32_t timeout_ms = 10 * 60 * 1000;  // 10 minutes
    while (1) {
        settings_t pcfg;
        settings_get(&pcfg);
        if (pcfg.led_mode == LED_MODE_OFF) led_output(0, 0, 0);
        else led_breath_color(50, 0, 50);
        if ((uint32_t)(now_ms() - start) > timeout_ms) {
            ESP_LOGI(TAG, "portal timeout, restarting");
            esp_restart();
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// ---------------------------------------------------------------------------
// Monitor loop
// ---------------------------------------------------------------------------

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

// How long auto rotation stays paused after a manual BOOT page switch.
#define AUTO_ROTATE_PAUSE_MS 30000

static void render_page(uint8_t lang, const settings_t *cfg, const account_result_t *results,
                        uint8_t page, bool net, bool animate)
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
    if (page >= cfg->account_count) page = 0;
    const account_t *acc = &cfg->accounts[page];
    const account_result_t *r = &results[page];

    if (animate) display_alt_begin();
    if (r->err == USAGE_OK) {
        if (acc->type == ACC_TYPE_DEEPSEEK) {
            ui_deepseek_screen(lang, acc->name, page, cfg->account_count, r);
        } else {
            ui_usage_screen(lang, acc->name, page, cfg->account_count, r);
        }
    } else {
        ui_error_from_usage(lang, acc->name, page, cfg->account_count, r);
    }
    if (animate) display_alt_slide(6, 18);
}

static void monitor_loop(void)
{
    char ip[16];
    wifi_get_ip_str(ip, sizeof(ip));
    web_set_net(false, true, ip);
    time_sync_start();
    web_reset_accounts();

    account_result_t results[MAX_ACCOUNTS];
    memset(results, 0, sizeof(results));
    for (int i = 0; i < MAX_ACCOUNTS; i++) results[i].err = USAGE_ERR_NET;

    settings_t cfg;
    settings_get(&cfg);

    uint8_t page = 0;
    uint32_t last_rotate = now_ms();
    uint32_t next_cycle = last_rotate;
    bool cycle_active = false;
    bool cycle_had_error = false;
    uint8_t fetch_i = 0;
    uint32_t last_render = 0;
    uint32_t last_reconnect = 0;
    uint32_t last_led = 0;
    bool first = true;
    bool led_fetching = false;
    bool net_state = true;
    bool animate_next = false;
    bool auto_paused = false;      // paused by a manual BOOT page switch
    uint32_t last_manual = 0;
    settings_t prev;
    memset(&prev, 0, sizeof(prev));

    while (1) {
        uint32_t now = now_ms();
        settings_get(&cfg);
        uint8_t lang = cfg.lang;
        uint8_t count = cfg.account_count;

        // Settings changed from the LAN web page (or first iteration):
        // only reset the fetch state when accounts/refresh changed; LED or
        // language tweaks are applied in place.
        if (first || web_consume_config_changed()) {
            bool reset_all = first;
            if (!first) {
                if (cfg.account_count != prev.account_count ||
                    cfg.refresh_sec != prev.refresh_sec ||
                    memcmp(cfg.accounts, prev.accounts, sizeof(cfg.accounts)) != 0) {
                    reset_all = true;
                }
                if (cfg.lang != prev.lang) last_render = 0;
            }
            ESP_LOGI(TAG, "config applied%s: accounts=%u refresh=%lu rotate=%u lang=%u led=%u",
                     reset_all ? " (reset)" : "", count,
                     (unsigned long)cfg.refresh_sec, cfg.rotate_sec, lang, cfg.led_mode);
            if (reset_all) {
                memset(results, 0, sizeof(results));
                for (int i = 0; i < MAX_ACCOUNTS; i++) results[i].err = USAGE_ERR_NET;
                web_reset_accounts();
                page = 0;
                last_rotate = now;
                next_cycle = now;
                cycle_active = false;
                fetch_i = 0;
                animate_next = false;
                auto_paused = false;
            }
            last_render = 0;
            prev = cfg;
            first = false;
        }

        btn_event_t btn = button_poll();

        if (btn == BTN_LONG) {
            ESP_LOGI(TAG, "long press: switching to provisioning portal");
            if (s_sta_netif) esp_wifi_disconnect();
            portal_run();
            return;
        }
        if (btn == BTN_SHORT) {
            if (count > 1) {
                ESP_LOGI(TAG, "short press: next page, auto rotation paused");
                page = (page + 1) % count;
                last_rotate = now;
                auto_paused = true;
                last_manual = now;
                animate_next = true;
                last_render = 0;
            } else {
                ESP_LOGI(TAG, "short press: refresh now");
                next_cycle = now;
                cycle_active = false;
            }
        }

        bool net = wifi_sta_has_ip();
        if (!net) {
            if ((uint32_t)(now - last_reconnect) >= 5000) {
                last_reconnect = now;
                ESP_LOGW(TAG, "no IP, reconnecting to '%s'", cfg.ssid);
                wifi_apply_sta_config();
                esp_wifi_connect();
            }
            if (net_state) {
                net_state = false;
                for (int i = 0; i < MAX_ACCOUNTS; i++) results[i].err = USAGE_ERR_NET;
                last_render = 0;
            }
        } else {
            net_state = true;
        }

        // Auto rotation resumes after a quiet period following a manual page switch.
        if (auto_paused && (count <= 1 ||
                            (uint32_t)(now - last_manual) >= AUTO_ROTATE_PAUSE_MS)) {
            auto_paused = false;
            last_rotate = now;
            ESP_LOGI(TAG, "auto rotation resumed");
        }

        // Rotate OLED pages.
        if (!auto_paused && count > 1 &&
            (uint32_t)(now - last_rotate) >= (uint32_t)cfg.rotate_sec * 1000) {
            last_rotate = now;
            page = (page + 1) % count;
            animate_next = true;
            last_render = 0;
        }

        // Fetch cycle: one account per loop iteration so the UI stays responsive.
        if (!cycle_active && count > 0 && net && (int32_t)(now - next_cycle) >= 0) {
            cycle_active = true;
            cycle_had_error = false;
            fetch_i = 0;
        }
        if (!cycle_active && count == 0 && (int32_t)(now - next_cycle) >= 0) {
            next_cycle = now + 5000;
            last_render = 0;
        }
        if (!cycle_active && !net && (int32_t)(now - next_cycle) >= 0) {
            next_cycle = now + 5000;
            last_render = 0;
        }

        if (cycle_active) {
            if (!net) {
                cycle_active = false;
                next_cycle = now + 5000;
            } else if (fetch_i >= count) {
                cycle_active = false;
                uint32_t wait_ms = cycle_had_error ? 15000 : (uint32_t)cfg.refresh_sec * 1000;
                next_cycle = now_ms() + wait_ms;
            } else {
                const account_t *acc = &cfg.accounts[fetch_i];
                account_result_t *r = &results[fetch_i];

                led_fetching = true;
                led_update(&cfg, results, net, true);

                usage_err_t err;
                if (acc->type == ACC_TYPE_DEEPSEEK) {
                    err = deepseek_fetch(acc->api_key, r);
                } else {
                    err = usage_fetch(acc->api_key, r);
                }
                if (err != USAGE_OK) cycle_had_error = true;
                web_update_account(fetch_i, r);

                led_fetching = false;
                fetch_i++;
                last_render = 0;  // redraw current page with fresh data
            }
        }

        if (last_render == 0 || (uint32_t)(now - last_render) >= 1000) {
            render_page(lang, &cfg, results, page, net, animate_next);
            animate_next = false;
            last_render = now_ms();
            if (last_render == 0) last_render = 1;
        }

        if ((uint32_t)(now - last_led) >= 40) {
            last_led = now;
            led_update(&cfg, results, net, led_fetching);
        }

        vTaskDelay(pdMS_TO_TICKS(50));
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

    if (display_init() != ESP_OK) {
        ESP_LOGE(TAG, "OLED init failed, continuing without display");
    }

    settings_init();
    wifi_init();
    web_start();
    web_set_net(false, false, "");

    settings_t cfg;
    settings_get(&cfg);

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
