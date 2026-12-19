#include "ota.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <time.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "ota";

#define OTA_NS "ota"
#define OTA_STORE_MAGIC 0x4F544131UL   // "OTA1"
#define OTA_MAX_FIRMWARE_SIZE 0x180000UL
#define OTA_BUF_SIZE 1024

typedef struct {
    uint32_t magic;
    uint32_t last_check;     // UTC epoch of last check attempt (0 = never)
    uint32_t release_time;   // UTC epoch of manifest built_at
    uint32_t size;
    char version[24];
    char file[48];
    char sha256[65];
} ota_store_t;

typedef struct {
    char buf[OTA_BUF_SIZE];
    int len;
    bool overflow;
} ota_http_buf_t;

static SemaphoreHandle_t s_mtx;
static volatile bool s_running;
static volatile bool s_check_req;
static volatile bool s_install_req;
static portMUX_TYPE s_req_mux = portMUX_INITIALIZER_UNLOCKED;
static ota_info_t s_info;
static ota_store_t s_store;

static void lock(void)
{
    if (s_mtx) xSemaphoreTake(s_mtx, portMAX_DELAY);
}

static void unlock(void)
{
    if (s_mtx) xSemaphoreGive(s_mtx);
}

// ---------------------------------------------------------------------------
// Version / date helpers
// ---------------------------------------------------------------------------

static void parse_version(const char *s, int nums[3], bool *pre)
{
    nums[0] = nums[1] = nums[2] = 0;
    *pre = false;
    if (!s) return;
    while (*s == ' ' || *s == '\t' || *s == 'v' || *s == 'V') s++;
    for (int i = 0; i < 3; i++) {
        if (!isdigit((unsigned char)*s)) break;
        long v = 0;
        while (isdigit((unsigned char)*s)) {
            v = v * 10 + (*s - '0');
            if (v > 100000) v = 100000;
            s++;
        }
        nums[i] = (int)v;
        if (*s == '.') {
            s++;
            continue;
        }
        break;
    }
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '\0' || *s == '+') {
        *pre = false;
    } else {
        *pre = true;  // -beta / -test / other prerelease-style suffix
    }
}

// Returns >0 when a is newer than b, 0 when equal, <0 when older.
static int version_compare(const char *a, const char *b)
{
    int na[3], nb[3];
    bool pa, pb;
    parse_version(a, na, &pa);
    parse_version(b, nb, &pb);
    for (int i = 0; i < 3; i++) {
        if (na[i] != nb[i]) return na[i] > nb[i] ? 1 : -1;
    }
    if (pa != pb) return pa ? -1 : 1;  // stable release > prerelease of same version
    return 0;
}

static int64_t days_from_civil(int y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153u * (m + (m > 2 ? -3 : 9)) + 2u) / 5u + d - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

// Parses "YYYY-MM-DDTHH:MM:SSZ" (fractional/offset ignored) to UTC epoch.
static int64_t parse_iso8601_utc(const char *s)
{
    if (!s || strlen(s) < 19) return 0;
    for (int i = 0; i < 19; i++) {
        char c = s[i];
        if (i == 4 || i == 7) {
            if (c != '-') return 0;
        } else if (i == 10) {
            if (c != 'T') return 0;
        } else if (i == 13 || i == 16) {
            if (c != ':') return 0;
        } else if (!isdigit((unsigned char)c)) {
            return 0;
        }
    }
    int Y = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
    int M = (s[5] - '0') * 10 + (s[6] - '0');
    int D = (s[8] - '0') * 10 + (s[9] - '0');
    int h = (s[11] - '0') * 10 + (s[12] - '0');
    int m = (s[14] - '0') * 10 + (s[15] - '0');
    int sec = (s[17] - '0') * 10 + (s[18] - '0');
    if (Y < 1970 || M < 1 || M > 12 || D < 1 || D > 31 || h > 23 || m > 59 || sec > 60) return 0;
    static const int dim[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (Y % 4 == 0) && ((Y % 100 != 0) || (Y % 400 == 0));
    int max_d = dim[M - 1] + ((M == 2 && leap) ? 1 : 0);
    if (D > max_d) return 0;
    int64_t days = days_from_civil(Y, (unsigned)M, (unsigned)D);
    int64_t epoch = days * 86400 + (int64_t)h * 3600 + (int64_t)m * 60 + sec;
    return epoch > 0 ? epoch : 0;
}

static bool valid_filename(const char *s)
{
    if (!s || !s[0]) return false;
    size_t n = strlen(s);
    if (n >= sizeof(((ota_info_t *)0)->file)) return false;
    if (strstr(s, "..")) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!(isalnum(c) || c == '.' || c == '_' || c == '-')) return false;
    }
    return true;
}

static bool valid_sha256(const char *s)
{
    if (!s || strlen(s) != 64) return false;
    for (int i = 0; i < 64; i++) {
        if (!isxdigit((unsigned char)s[i])) return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// NVS persistence
// ---------------------------------------------------------------------------

static void load_store(void)
{
    memset(&s_store, 0, sizeof(s_store));
    nvs_handle_t h;
    if (nvs_open(OTA_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t len = sizeof(s_store);
    ota_store_t tmp;
    if (nvs_get_blob(h, "st", &tmp, &len) == ESP_OK &&
        len == sizeof(tmp) && tmp.magic == OTA_STORE_MAGIC) {
        s_store = tmp;
        s_store.version[sizeof(s_store.version) - 1] = '\0';
        s_store.file[sizeof(s_store.file) - 1] = '\0';
        s_store.sha256[sizeof(s_store.sha256) - 1] = '\0';
    }
    nvs_close(h);
}

static void persist_store(void)
{
    ota_store_t tmp;
    lock();
    tmp = s_store;
    unlock();
    tmp.magic = OTA_STORE_MAGIC;
    nvs_handle_t h;
    if (nvs_open(OTA_NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "nvs open failed");
        return;
    }
    esp_err_t err = nvs_set_blob(h, "st", &tmp, sizeof(tmp));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) ESP_LOGW(TAG, "OTA state save failed: %s", esp_err_to_name(err));
}

static void store_from_info_locked(void)
{
    s_store.magic = OTA_STORE_MAGIC;
    s_store.release_time = s_info.available ? (uint32_t)s_info.release_time : 0;
    s_store.size = s_info.available ? s_info.size : 0;
    snprintf(s_store.version, sizeof(s_store.version), "%s", s_info.available ? s_info.version : "");
    snprintf(s_store.file, sizeof(s_store.file), "%s", s_info.available ? s_info.file : "");
    snprintf(s_store.sha256, sizeof(s_store.sha256), "%s", s_info.available ? s_info.sha256 : "");
}

// ---------------------------------------------------------------------------
// HTTP helpers
// ---------------------------------------------------------------------------

static esp_err_t http_event(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->user_data) {
        ota_http_buf_t *ctx = (ota_http_buf_t *)evt->user_data;
        if (evt->data && evt->data_len > 0) {
            int remain = (int)sizeof(ctx->buf) - 1 - ctx->len;
            if (evt->data_len > remain) ctx->overflow = true;
            int n = evt->data_len > remain ? remain : evt->data_len;
            if (n > 0) {
                memcpy(ctx->buf + ctx->len, evt->data, (size_t)n);
                ctx->len += n;
                ctx->buf[ctx->len] = '\0';
            }
        }
    }
    return ESP_OK;
}

static bool fetch_manifest(char *out, size_t out_size)
{
    ota_http_buf_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    esp_http_client_config_t cfg = {
        .url = OTA_MANIFEST_URL,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 10000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = http_event,
        .user_data = &ctx,
        .buffer_size = 512,
        .buffer_size_tx = 512,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return false;
    esp_http_client_set_header(client, "Accept", "application/json");
    esp_http_client_set_header(client, "User-Agent", "esp32c3-opencode-monitor/" APP_VERSION);
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (err != ESP_OK || status != 200 || ctx.overflow || ctx.len == 0) {
        ESP_LOGW(TAG, "manifest fetch failed: err=%s status=%d len=%d overflow=%d",
                 esp_err_to_name(err), status, ctx.len, ctx.overflow ? 1 : 0);
        return false;
    }
    if ((size_t)ctx.len >= out_size) return false;
    memcpy(out, ctx.buf, (size_t)ctx.len + 1);
    return true;
}

static void set_error_locked(const char *msg)
{
    s_info.status = OTA_STATUS_ERROR;
    snprintf(s_info.error, sizeof(s_info.error), "%s", msg ? msg : "error");
}

// ---------------------------------------------------------------------------
// Manifest check worker
// ---------------------------------------------------------------------------

static void ota_do_check(void)
{
    lock();
    s_info.status = OTA_STATUS_CHECKING;
    s_info.progress = 0;
    s_info.error[0] = '\0';
    unlock();

    char body[OTA_BUF_SIZE + 1];
    if (!fetch_manifest(body, sizeof(body))) {
        time_t now = time(NULL);
        lock();
        set_error_locked("manifest fetch failed");
        if (now >= 1700000000) s_store.last_check = (uint32_t)now;
        unlock();
        persist_store();
        return;
    }

    cJSON *root = cJSON_Parse(body);
    bool valid = false;
    bool newer = false;
    char ver[24] = "", file[48] = "", sha[65] = "";
    uint32_t size = 0;
    int64_t release = 0;
    if (root && cJSON_IsObject(root)) {
        const cJSON *jch = cJSON_GetObjectItemCaseSensitive(root, "channel");
        const cJSON *jv = cJSON_GetObjectItemCaseSensitive(root, "version");
        const cJSON *jf = cJSON_GetObjectItemCaseSensitive(root, "ota_file");
        const cJSON *jsz = cJSON_GetObjectItemCaseSensitive(root, "ota_size");
        const cJSON *jsh = cJSON_GetObjectItemCaseSensitive(root, "ota_sha256");
        const cJSON *jb = cJSON_GetObjectItemCaseSensitive(root, "built_at");
        bool channel_ok = cJSON_IsString(jch) && strcmp(jch->valuestring, "stable") == 0;
        if (channel_ok && cJSON_IsString(jv) && jv->valuestring[0] &&
            strlen(jv->valuestring) < sizeof(ver) &&
            cJSON_IsString(jf) && valid_filename(jf->valuestring) &&
            cJSON_IsNumber(jsz) && jsz->valuedouble > 0 &&
            jsz->valuedouble <= (double)OTA_MAX_FIRMWARE_SIZE &&
            cJSON_IsString(jsh) && valid_sha256(jsh->valuestring) &&
            cJSON_IsString(jb) && parse_iso8601_utc(jb->valuestring) > 0) {
            snprintf(ver, sizeof(ver), "%s", jv->valuestring);
            snprintf(file, sizeof(file), "%s", jf->valuestring);
            for (int i = 0; i < 64; i++) sha[i] = (char)tolower((unsigned char)jsh->valuestring[i]);
            sha[64] = '\0';
            size = (uint32_t)jsz->valuedouble;
            release = parse_iso8601_utc(jb->valuestring);
            valid = true;
            newer = version_compare(ver, APP_VERSION) > 0;
        }
    }
    if (root) cJSON_Delete(root);

    if (!valid) {
        time_t now = time(NULL);
        lock();
        set_error_locked("invalid manifest");
        if (now >= 1700000000) s_store.last_check = (uint32_t)now;
        unlock();
        persist_store();
        ESP_LOGW(TAG, "invalid stable manifest");
        return;
    }

    time_t now = time(NULL);
    lock();
    if (newer) {
        s_info.available = true;
        snprintf(s_info.version, sizeof(s_info.version), "%s", ver);
        snprintf(s_info.file, sizeof(s_info.file), "%s", file);
        snprintf(s_info.sha256, sizeof(s_info.sha256), "%s", sha);
        s_info.size = size;
        s_info.release_time = release;
        s_info.progress = 0;
    } else {
        s_info.available = false;
        s_info.version[0] = '\0';
        s_info.file[0] = '\0';
        s_info.sha256[0] = '\0';
        s_info.size = 0;
        s_info.release_time = 0;
        s_info.progress = 0;
    }
    s_info.status = OTA_STATUS_IDLE;
    s_info.error[0] = '\0';
    if (now >= 1700000000) s_store.last_check = (uint32_t)now;
    store_from_info_locked();
    unlock();
    persist_store();
    if (newer) ESP_LOGI(TAG, "stable update available: v%s (current v%s)", ver, APP_VERSION);
    else ESP_LOGI(TAG, "firmware up to date (stable v%s, current v%s)", ver, APP_VERSION);
}

// ---------------------------------------------------------------------------
// OTA download / flash worker
// ---------------------------------------------------------------------------

static void ota_fail(esp_ota_handle_t *handle, bool handle_active, esp_http_client_handle_t client,
                     mbedtls_sha256_context *sha, uint8_t *buf, const char *msg)
{
    if (handle_active && handle) esp_ota_abort(*handle);
    if (sha) mbedtls_sha256_free(sha);
    free(buf);
    if (client) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
    }
    lock();
    set_error_locked(msg);
    unlock();
    ESP_LOGE(TAG, "OTA failed: %s", msg);
}

static void ota_do_install(void)
{
    ota_info_t info;
    ota_get_info(&info);
    if (!info.available || !valid_filename(info.file) || !valid_sha256(info.sha256) ||
        info.size == 0 || info.size > OTA_MAX_FIRMWARE_SIZE) {
        lock();
        set_error_locked("no valid update");
        unlock();
        return;
    }

    char url[128];
    snprintf(url, sizeof(url), "%s%s", OTA_FIRMWARE_BASE_URL, info.file);

    lock();
    s_info.status = OTA_STATUS_DOWNLOADING;
    s_info.progress = 0;
    s_info.error[0] = '\0';
    unlock();

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 20000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 2048,
        .buffer_size_tx = 512,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        ota_fail(NULL, false, NULL, NULL, NULL, "http init failed");
        return;
    }
    esp_http_client_set_header(client, "Accept", "application/octet-stream");
    esp_http_client_set_header(client, "User-Agent", "esp32c3-opencode-monitor/" APP_VERSION);
    if (esp_http_client_open(client, 0) != ESP_OK) {
        ota_fail(NULL, false, client, NULL, NULL, "download connect failed");
        return;
    }
    int64_t content_length = esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);
    if (status != 200) {
        ota_fail(NULL, false, client, NULL, NULL, "firmware http status error");
        return;
    }
    if (content_length > 0 && (uint64_t)content_length != info.size) {
        ota_fail(NULL, false, client, NULL, NULL, "firmware size mismatch");
        return;
    }

    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part || info.size > part->size) {
        ota_fail(NULL, false, client, NULL, NULL, "no OTA partition space");
        return;
    }
    esp_ota_handle_t handle = 0;
    esp_err_t err = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &handle);
    if (err != ESP_OK) {
        ota_fail(NULL, false, client, NULL, NULL, "esp_ota_begin failed");
        return;
    }
    bool handle_active = true;

    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    if (mbedtls_sha256_starts(&sha, 0) != 0) {
        ota_fail(&handle, handle_active, client, &sha, NULL, "sha init failed");
        return;
    }
    uint8_t *buf = (uint8_t *)malloc(OTA_BUF_SIZE);
    if (!buf) {
        ota_fail(&handle, handle_active, client, &sha, NULL, "out of memory");
        return;
    }

    int total = 0;
    const char *fail_msg = NULL;
    while (1) {
        int r = esp_http_client_read(client, (char *)buf, OTA_BUF_SIZE);
        if (r < 0) {
            fail_msg = "firmware download error";
            break;
        }
        if (r == 0) break;
        total += r;
        if ((uint32_t)total > info.size) {
            fail_msg = "firmware too large";
            break;
        }
        mbedtls_sha256_update(&sha, buf, (size_t)r);
        err = esp_ota_write(handle, buf, (size_t)r);
        if (err != ESP_OK) {
            fail_msg = "flash write failed";
            break;
        }
        uint8_t prog = (uint8_t)((int64_t)total * 100 / (int64_t)info.size);
        if (prog > 99) prog = 99;
        lock();
        s_info.progress = prog;
        unlock();
    }
    if (fail_msg) {
        ota_fail(&handle, handle_active, client, &sha, buf, fail_msg);
        return;
    }
    if ((uint32_t)total != info.size) {
        ota_fail(&handle, handle_active, client, &sha, buf, "firmware size mismatch");
        return;
    }

    lock();
    s_info.status = OTA_STATUS_VERIFYING;
    unlock();

    uint8_t digest[32];
    int sret = mbedtls_sha256_finish(&sha, digest);
    mbedtls_sha256_free(&sha);
    free(buf);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    if (sret != 0) {
        ota_fail(&handle, handle_active, NULL, NULL, NULL, "sha finish failed");
        return;
    }
    char hex[65];
    for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    hex[64] = '\0';
    if (strcasecmp(hex, info.sha256) != 0) {
        ota_fail(&handle, handle_active, NULL, NULL, NULL, "sha256 mismatch");
        return;
    }
    err = esp_ota_end(handle);
    handle_active = false;
    if (err != ESP_OK) {
        ota_fail(NULL, false, NULL, NULL, NULL, "esp_ota_end failed");
        return;
    }
    err = esp_ota_set_boot_partition(part);
    if (err != ESP_OK) {
        ota_fail(NULL, false, NULL, NULL, NULL, "set boot partition failed");
        return;
    }
    lock();
    s_info.status = OTA_STATUS_REBOOTING;
    s_info.progress = 100;
    s_info.error[0] = '\0';
    unlock();
    ESP_LOGI(TAG, "OTA written to %s, restarting", part->label);
    vTaskDelay(pdMS_TO_TICKS(800));
    esp_restart();
}

static void ota_task(void *arg)
{
    int job = (int)(intptr_t)arg;
    if (job == OTA_JOB_CHECK) ota_do_check();
    else if (job == OTA_JOB_INSTALL) ota_do_install();
    s_running = false;
    vTaskDelete(NULL);
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

void ota_init(void)
{
    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
    memset(&s_info, 0, sizeof(s_info));
    s_info.status = OTA_STATUS_IDLE;
    s_info.available = false;
    load_store();
    if (s_store.version[0] && version_compare(s_store.version, APP_VERSION) > 0 &&
        valid_filename(s_store.file) && valid_sha256(s_store.sha256) &&
        s_store.size > 0 && s_store.size <= OTA_MAX_FIRMWARE_SIZE && s_store.release_time > 0) {
        s_info.available = true;
        snprintf(s_info.version, sizeof(s_info.version), "%s", s_store.version);
        snprintf(s_info.file, sizeof(s_info.file), "%s", s_store.file);
        snprintf(s_info.sha256, sizeof(s_info.sha256), "%s", s_store.sha256);
        s_info.size = s_store.size;
        s_info.release_time = s_store.release_time;
        ESP_LOGI(TAG, "cached update available: v%s", s_info.version);
    }
}

void ota_mark_valid(void)
{
    esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "mark app valid failed: %s", esp_err_to_name(err));
    }
}

void ota_request_check(void)
{
    taskENTER_CRITICAL(&s_req_mux);
    s_check_req = true;
    taskEXIT_CRITICAL(&s_req_mux);
}

bool ota_request_install(void)
{
    ota_info_t info;
    ota_get_info(&info);
    if (!info.available || s_running) return false;
    taskENTER_CRITICAL(&s_req_mux);
    s_install_req = true;
    taskEXIT_CRITICAL(&s_req_mux);
    return true;
}

bool ota_is_running(void)
{
    return s_running;
}

ota_job_t ota_next_job(bool net)
{
    if (!net || s_running) return OTA_JOB_NONE;
    if (s_install_req) {
        ota_info_t info;
        ota_get_info(&info);
        if (info.available) return OTA_JOB_INSTALL;
        taskENTER_CRITICAL(&s_req_mux);
        s_install_req = false;
        taskEXIT_CRITICAL(&s_req_mux);
        return OTA_JOB_NONE;
    }
    if (s_check_req) return OTA_JOB_CHECK;
    time_t now = time(NULL);
    if (now >= 1700000000) {
        uint32_t last;
        lock();
        last = s_store.last_check;
        unlock();
        if (last == 0 || (int64_t)now - (int64_t)last >= OTA_CHECK_INTERVAL_SEC) {
            return OTA_JOB_CHECK;
        }
    }
    return OTA_JOB_NONE;
}

bool ota_start_job(ota_job_t job)
{
    if (job == OTA_JOB_NONE || s_running) return false;
    bool was_check, was_install;
    taskENTER_CRITICAL(&s_req_mux);
    was_check = s_check_req;
    was_install = s_install_req;
    if (job == OTA_JOB_CHECK) s_check_req = false;
    else if (job == OTA_JOB_INSTALL) s_install_req = false;
    taskEXIT_CRITICAL(&s_req_mux);
    if (job == OTA_JOB_INSTALL) {
        ota_info_t info;
        ota_get_info(&info);
        if (!info.available) {
            taskENTER_CRITICAL(&s_req_mux);
            s_check_req = was_check;
            s_install_req = was_install;
            taskEXIT_CRITICAL(&s_req_mux);
            return false;
        }
    }
    s_running = true;
    if (xTaskCreate(ota_task, "ota", 12288, (void *)(intptr_t)job, 2, NULL) != pdPASS) {
        s_running = false;
        taskENTER_CRITICAL(&s_req_mux);
        s_check_req = was_check;
        s_install_req = was_install;
        taskEXIT_CRITICAL(&s_req_mux);
        return false;
    }
    return true;
}

void ota_get_info(ota_info_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    lock();
    *out = s_info;
    out->last_check = s_store.last_check;
    unlock();
    time_t now = time(NULL);
    if (out->release_time > 0 && now >= 1700000000 && now >= out->release_time) {
        out->days = (int)((now - out->release_time) / 86400);
    } else {
        out->days = 0;
    }
}
