#include "provision.h"
#include "config.h"
#include "settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "esp_log.h"
#include "esp_partition.h"
#include "cJSON.h"

static const char *TAG = "provision";

// Binary layout of the provision partition (little endian):
//   0..3   magic  "OCPV"
//   4      version (1)
//   5..7   reserved (0)
//   8..11  payload length (u32)
//   12..15 CRC-32 (zlib/ISO-HDLC) of the payload bytes
//   16..   UTF-8 JSON payload (same schema as the LAN web UI POST /save)
#define PROV_MAGIC "OCPV"
#define PROV_VERSION 1
#define PROV_HEADER_SIZE 16
#define PROV_SUBTYPE 0x40
// Provision partition is 8 KB in partitions.csv; the payload plus the 16-byte
// header must fit, so accept the full 8176-byte payload the web flasher allows.
#define PROV_MAX_PAYLOAD (0x2000 - PROV_HEADER_SIZE)

static uint32_t crc32_calc(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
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

static bool get_number(const cJSON *obj, const char *key, double *out)
{
    const cJSON *j = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(j)) return false;
    *out = j->valuedouble;
    return true;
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

// Applies the JSON payload onto cfg. Returns false when the payload is not a
// valid JSON object (already-parsed root).
static bool apply_json(const cJSON *root, settings_t *cfg)
{
    if (!cJSON_IsObject(root)) return false;
    const cJSON *j;

    if ((j = cJSON_GetObjectItemCaseSensitive(root, "wifi")) && cJSON_IsObject(j)) {
        const cJSON *ssid = cJSON_GetObjectItemCaseSensitive(j, "ssid");
        if (cJSON_IsString(ssid) && ssid->valuestring[0]) {
            strncpy(cfg->ssid, ssid->valuestring, sizeof(cfg->ssid) - 1);
            cfg->ssid[sizeof(cfg->ssid) - 1] = '\0';
            const cJSON *pass = cJSON_GetObjectItemCaseSensitive(j, "pass");
            if (cJSON_IsString(pass)) {
                strncpy(cfg->pass, pass->valuestring, sizeof(cfg->pass) - 1);
                cfg->pass[sizeof(cfg->pass) - 1] = '\0';
            } else {
                cfg->pass[0] = '\0';
            }
        }
    }

    if ((j = cJSON_GetObjectItemCaseSensitive(root, "lang")) && cJSON_IsString(j)) {
        cfg->lang = (strcmp(j->valuestring, "en") == 0) ? LANG_EN : LANG_ZH;
    }

    double v;
    if (get_number(root, "refresh", &v)) {
        if (v < MIN_REFRESH_SEC) v = MIN_REFRESH_SEC;
        if (v > MAX_REFRESH_SEC) v = MAX_REFRESH_SEC;
        cfg->refresh_sec = (uint32_t)v;
    }
    if (get_number(root, "rotate", &v)) {
        if (v < MIN_ROTATE_SEC) v = MIN_ROTATE_SEC;
        if (v > MAX_ROTATE_SEC) v = MAX_ROTATE_SEC;
        cfg->rotate_sec = (uint16_t)v;
    }

    if ((j = cJSON_GetObjectItemCaseSensitive(root, "led")) && cJSON_IsObject(j)) {
        const cJSON *jm = cJSON_GetObjectItemCaseSensitive(j, "mode");
        if (cJSON_IsString(jm)) {
            if (strcmp(jm->valuestring, "off") == 0) cfg->led_mode = LED_MODE_OFF;
            else if (strcmp(jm->valuestring, "red") == 0) cfg->led_mode = LED_MODE_RED;
            else if (strcmp(jm->valuestring, "green") == 0) cfg->led_mode = LED_MODE_GREEN;
            else if (strcmp(jm->valuestring, "rainbow") == 0) cfg->led_mode = LED_MODE_RAINBOW;
            else cfg->led_mode = LED_MODE_STATUS;
        }
        if (get_number(j, "brightness", &v)) {
            if (v < 5) v = 5;
            if (v > 100) v = 100;
            cfg->led_brightness = (uint8_t)v;
        }
    }

    if ((j = cJSON_GetObjectItemCaseSensitive(root, "screen")) && cJSON_IsObject(j)) {
        if (get_number(j, "contrast", &v)) {
            if (v < 20) v = 20;
            if (v > 255) v = 255;
            cfg->screen_contrast = (uint8_t)v;
        }
        const cJSON *jflip = cJSON_GetObjectItemCaseSensitive(j, "flip");
        if (cJSON_IsBool(jflip)) {
            cfg->display_flip = cJSON_IsTrue(jflip) ? 1 : 0;
        }
        if (get_number(j, "clock", &v)) {
            if (v < 0) v = 0;
            if (v > 3600) v = 3600;
            cfg->clock_timeout_sec = (uint16_t)v;
        }
        if (get_number(j, "off", &v)) {
            if (v < 0) v = 0;
            if (v > 3600) v = 3600;
            cfg->screen_timeout_sec = (uint16_t)v;
        }
        if (get_number(j, "tz", &v)) {
            if (v < -12) v = -12;
            if (v > 14) v = 14;
            cfg->tz_offset = (int8_t)v;
        }
        const cJSON *js = cJSON_GetObjectItemCaseSensitive(j, "standby");
        if (cJSON_IsString(js)) {
            if (strcmp(js->valuestring, "face") == 0) cfg->standby_mode = STANDBY_FACE;
            else if (strcmp(js->valuestring, "both") == 0) cfg->standby_mode = STANDBY_BOTH;
            else cfg->standby_mode = STANDBY_CLOCK;
        }
        const cJSON *jm = cJSON_GetObjectItemCaseSensitive(j, "mode");
        if (cJSON_IsString(jm)) {
            if (strcmp(jm->valuestring, "clock") == 0) cfg->screen_mode = SCREEN_MODE_CLOCK;
            else if (strcmp(jm->valuestring, "face") == 0) cfg->screen_mode = SCREEN_MODE_FACE;
            else cfg->screen_mode = SCREEN_MODE_USAGE;
        }
    }

    if ((j = cJSON_GetObjectItemCaseSensitive(root, "face")) && cJSON_IsObject(j)) {
        static const struct { const char *key; uint8_t bit; } kFaceMap[] = {
            { "idle", FACE_MASK_IDLE }, { "happy", FACE_MASK_HAPPY },
            { "worried", FACE_MASK_WORRIED }, { "stressed", FACE_MASK_STRESSED },
            { "dizzy", FACE_MASK_DIZZY }, { "sleepy", FACE_MASK_SLEEPY },
            { "racing", FACE_MASK_RACING },
        };
        // Partial face objects only override the keys that are present.
        uint8_t mask = cfg->face_mask;
        for (size_t k = 0; k < sizeof(kFaceMap) / sizeof(kFaceMap[0]); k++) {
            const cJSON *jb = cJSON_GetObjectItemCaseSensitive(j, kFaceMap[k].key);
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

    if ((j = cJSON_GetObjectItemCaseSensitive(root, "oled")) && cJSON_IsObject(j)) {
        const cJSON *ja = cJSON_GetObjectItemCaseSensitive(j, "addr");
        const cJSON *js = cJSON_GetObjectItemCaseSensitive(j, "sda");
        const cJSON *jc = cJSON_GetObjectItemCaseSensitive(j, "scl");
        int na = cfg->oled_addr;
        int ns = cfg->oled_sda;
        int nc = cfg->oled_scl;
        bool bad = false;
        if (ja && !json_int_in_range(ja, OLED_ADDR_MIN, OLED_ADDR_MAX, &na)) bad = true;
        if (js && !json_int_in_range(js, -128, 127, &ns)) bad = true;
        if (jc && !json_int_in_range(jc, -128, 127, &nc)) bad = true;
        if (!bad && settings_valid_oled((uint8_t)na, ns, nc)) {
            cfg->oled_addr = (uint8_t)na;
            cfg->oled_sda = (int8_t)ns;
            cfg->oled_scl = (int8_t)nc;
        } else {
            ESP_LOGW(TAG, "ignoring invalid oled config addr=%d sda=%d scl=%d", na, ns, nc);
        }
    }

    if ((j = cJSON_GetObjectItemCaseSensitive(root, "display")) && cJSON_IsObject(j)) {
        // Partial display objects only override the keys that are present.
        uint8_t flags = cfg->display_flags;
        static const struct { const char *key; uint8_t bit; } kMap[] = {
            { "overview", DISP_FLAG_OVERVIEW }, { "trend", DISP_FLAG_TREND },
            { "rolling", DISP_FLAG_ROLLING }, { "weekly", DISP_FLAG_WEEKLY },
            { "monthly", DISP_FLAG_MONTHLY }, { "ds_breakdown", DISP_FLAG_DS_BREAK },
        };
        for (size_t k = 0; k < sizeof(kMap) / sizeof(kMap[0]); k++) {
            const cJSON *jb = cJSON_GetObjectItemCaseSensitive(j, kMap[k].key);
            if (!cJSON_IsBool(jb)) continue;
            if (cJSON_IsTrue(jb)) flags |= kMap[k].bit;
            else flags &= (uint8_t)~kMap[k].bit;
        }
        if (!(flags & (DISP_FLAG_ROLLING | DISP_FLAG_WEEKLY | DISP_FLAG_MONTHLY))) {
            flags |= DISP_FLAG_ROLLING;
        }
        cfg->display_flags = flags;
    }

    const cJSON *accs = cJSON_GetObjectItemCaseSensitive(root, "accounts");
    if (cJSON_IsArray(accs)) {
        memset(cfg->accounts, 0, sizeof(cfg->accounts));
        cfg->account_count = 0;
        const cJSON *item;
        cJSON_ArrayForEach(item, accs) {
            if (cfg->account_count >= MAX_ACCOUNTS) break;
            if (!cJSON_IsObject(item)) continue;
            const cJSON *jt = cJSON_GetObjectItemCaseSensitive(item, "type");
            const cJSON *jn = cJSON_GetObjectItemCaseSensitive(item, "name");
            const cJSON *jk = cJSON_GetObjectItemCaseSensitive(item, "key");
            if (!cJSON_IsString(jk) || !jk->valuestring[0]) continue;
            account_t *dst = &cfg->accounts[cfg->account_count];
            dst->type = (cJSON_IsString(jt) && strcmp(jt->valuestring, "deepseek") == 0)
                            ? ACC_TYPE_DEEPSEEK
                            : ACC_TYPE_OPENCODE;
            sanitize_name(cJSON_IsString(jn) ? jn->valuestring : NULL, dst->name,
                          sizeof(dst->name),
                          dst->type == ACC_TYPE_DEEPSEEK ? "DeepSeek" : "OpenCode Go");
            strncpy(dst->api_key, jk->valuestring, sizeof(dst->api_key) - 1);
            cfg->account_count++;
        }
    }

    return true;
}

static void erase_partition(const esp_partition_t *part)
{
    if (esp_partition_erase_range(part, 0, part->size) == ESP_OK) {
        ESP_LOGI(TAG, "provision partition cleared");
    } else {
        ESP_LOGW(TAG, "failed to clear provision partition");
    }
}

bool provision_import_and_clear(void)
{
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, PROV_SUBTYPE, "provision");
    if (!part) {
        ESP_LOGD(TAG, "no provision partition in this build");
        return false;
    }

    uint8_t hdr[PROV_HEADER_SIZE];
    if (esp_partition_read(part, 0, hdr, sizeof(hdr)) != ESP_OK) {
        ESP_LOGW(TAG, "cannot read provision partition header");
        return false;
    }

    bool blank = true;
    for (size_t i = 0; i < sizeof(hdr); i++) {
        if (hdr[i] != 0xFF) {
            blank = false;
            break;
        }
    }
    if (blank) return false;

    if (memcmp(hdr, PROV_MAGIC, 4) != 0 || hdr[4] != PROV_VERSION) {
        ESP_LOGW(TAG, "unknown provision data, clearing partition");
        erase_partition(part);
        return false;
    }

    uint32_t len = read_le32(&hdr[8]);
    uint32_t crc = read_le32(&hdr[12]);
    if (len == 0 || len > PROV_MAX_PAYLOAD || len + PROV_HEADER_SIZE > part->size) {
        ESP_LOGW(TAG, "provision payload length %lu out of range, clearing",
                 (unsigned long)len);
        erase_partition(part);
        return false;
    }

    char *buf = (char *)malloc(len + 1);
    if (!buf) {
        ESP_LOGE(TAG, "out of memory for provision payload");
        return false;
    }
    bool ok = false;
    bool keep_partition = false;  // keep on NVS save failure so import can retry
    if (esp_partition_read(part, PROV_HEADER_SIZE, buf, len) != ESP_OK) {
        ESP_LOGW(TAG, "failed to read provision payload, keeping partition for retry");
        keep_partition = true;
    } else {
        buf[len] = '\0';
        if (crc32_calc((const uint8_t *)buf, len) != crc) {
            ESP_LOGW(TAG, "provision payload CRC mismatch, ignoring");
        } else {
            cJSON *root = cJSON_Parse(buf);
            if (!root) {
                ESP_LOGW(TAG, "provision payload is not valid JSON");
            } else {
                settings_t cfg;
                settings_get(&cfg);
                if (apply_json(root, &cfg)) {
                    ok = settings_set(&cfg);
                    if (ok) {
                        ESP_LOGI(TAG, "provisioned settings imported: wifi=%s accounts=%u lang=%u",
                                 cfg.ssid[0] ? "yes" : "no", cfg.account_count, cfg.lang);
                    } else {
                        ESP_LOGE(TAG, "failed to save provisioned settings to NVS, keeping partition for retry");
                        keep_partition = true;
                    }
                } else {
                    ESP_LOGW(TAG, "provision payload has unexpected structure");
                }
                cJSON_Delete(root);
            }
        }
    }
    free(buf);

    // Clear the raw partition after processing so credentials do not remain in
    // flash outside NVS — except when NVS saving failed, so the import can be
    // retried on the next boot instead of losing the only copy.
    if (keep_partition) {
        ESP_LOGW(TAG, "provision partition retained for retry");
    } else {
        erase_partition(part);
    }
    return ok;
}
