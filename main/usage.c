#include "usage.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <math.h>
#include <ctype.h>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "cJSON.h"

static const char *TAG = "usage";

#define RESP_BUF_SIZE 768

typedef struct {
    char buf[RESP_BUF_SIZE];
    int len;
    bool overflow;   // response exceeded buf capacity
} http_ctx_t;

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    http_ctx_t *ctx = (http_ctx_t *)evt->user_data;
    if (!ctx) return ESP_OK;
    switch (evt->event_id) {
    case HTTP_EVENT_ON_DATA:
        if (evt->data && evt->data_len > 0) {
            int remaining = RESP_BUF_SIZE - 1 - ctx->len;
            int n = evt->data_len;
            if (n > remaining) {
                ctx->overflow = true;
                n = remaining > 0 ? remaining : 0;
            }
            if (n > 0) {
                memcpy(ctx->buf + ctx->len, evt->data, (size_t)n);
                ctx->len += n;
                ctx->buf[ctx->len] = '\0';
            }
        }
        break;
    default:
        break;
    }
    return ESP_OK;
}

// Performs a GET request and stores the body in ctx.
// Returns USAGE_OK when the request completed (see *status_out for HTTP code; if
// the body exceeded the buffer, ctx->overflow is set and callers should treat a
// 2xx response as USAGE_ERR_PARSE), USAGE_ERR_NET on transport failure.
static usage_err_t http_get_json(const char *url, const char *api_key,
                                 http_ctx_t *ctx, int *status_out)
{
    memset(ctx, 0, sizeof(*ctx));
    *status_out = 0;

    char auth[192];
    snprintf(auth, sizeof(auth), "Bearer %s", api_key);

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 10000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = http_event_handler,
        .user_data = ctx,
        .buffer_size = 512,
        .buffer_size_tx = 512,
        .disable_auto_redirect = true,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return USAGE_ERR_NET;

    esp_http_client_set_header(client, "Authorization", auth);
    esp_http_client_set_header(client, "Accept", "application/json");
    esp_http_client_set_header(client, "User-Agent", "esp32c3-opencode-monitor/" APP_VERSION);

    esp_err_t err = esp_http_client_perform(client);
    *status_out = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "http request failed: %s", esp_err_to_name(err));
        return USAGE_ERR_NET;
    }
    if (ctx->overflow) {
        ESP_LOGW(TAG, "response truncated at %d bytes (buffer %d)", ctx->len, RESP_BUF_SIZE - 1);
    }
    return USAGE_OK;
}

static usage_err_t map_http_status(int status)
{
    switch (status) {
    case 200: return USAGE_OK;
    case 401: return USAGE_ERR_401;
    case 403: return USAGE_ERR_403;
    case 429: return USAGE_ERR_429;
    default: return USAGE_ERR_HTTP;
    }
}

// Converts an ISO8601 / RFC3339 timestamp with optional fractional seconds
// and Z or +/-HH:MM offset to a UTC epoch. Returns 0 on failure.
static int digits2(const char *p)
{
    return (p[0] - '0') * 10 + (p[1] - '0');
}

static time_t parse_iso8601_utc(const char *s)
{
    if (!s || strlen(s) < 19) return 0;
    // Require the fixed zero-padded shape YYYY-MM-DDTHH:MM:SS.
    for (int i = 0; i < 19; i++) {
        char c = s[i];
        bool sep = (i == 4 || i == 7) ? (c == '-')
                 : (i == 10) ? (c == 'T')
                 : (i == 13 || i == 16) ? (c == ':')
                 : false;
        bool digit_pos = (i != 4 && i != 7 && i != 10 && i != 13 && i != 16);
        if (digit_pos && !isdigit((unsigned char)c)) return 0;
        if (!digit_pos && !sep) return 0;
    }

    int Y = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
    int M = digits2(s + 5);
    int D = digits2(s + 8);
    int h = digits2(s + 11);
    int m = digits2(s + 14);
    int sec = digits2(s + 17);
    if (Y < 1970 || M < 1 || M > 12) return 0;
    if (h > 23 || m > 59 || sec > 60) return 0;
    static const int kDaysInMonth[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (Y % 4 == 0) && ((Y % 100 != 0) || (Y % 400 == 0));
    int dim = kDaysInMonth[M - 1] + ((M == 2 && leap) ? 1 : 0);
    if (D < 1 || D > dim) return 0;
    if (sec == 60) sec = 59;  // tolerate a leap second

    const char *p = s + 19;
    if (*p == '.') {
        p++;
        if (!isdigit((unsigned char)*p)) return 0;
        while (isdigit((unsigned char)*p)) p++;
    }
    int offset = 0;
    if (*p == 'Z' || *p == 'z') {
        p++;
    } else if (*p == '+' || *p == '-') {
        int sign = (*p == '+') ? 1 : -1;
        if (!isdigit((unsigned char)p[1]) || !isdigit((unsigned char)p[2]) ||
            p[3] != ':' ||
            !isdigit((unsigned char)p[4]) || !isdigit((unsigned char)p[5])) {
            return 0;
        }
        int oh = digits2(p + 1);
        int om = digits2(p + 4);
        if (oh > 14 || om > 59 || (oh == 14 && om > 0)) return 0;
        offset = sign * (oh * 3600 + om * 60);
        p += 6;
    } else {
        return 0;
    }
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '\0') return 0;

    // days_from_civil (Howard Hinnant)
    int y = Y - (M <= 2 ? 1 : 0);
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153u * (unsigned)(M + (M > 2 ? -3 : 9)) + 2u) / 5u + (unsigned)D - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    int64_t days = (int64_t)era * 146097 + (int64_t)doe - 719468;
    int64_t epoch = days * 86400 + (int64_t)h * 3600 + (int64_t)m * 60 + sec - offset;
    if (epoch <= 0) return 0;
    return (time_t)epoch;
}

static bool parse_meter(const cJSON *usage, const char *name, usage_meter_t *out)
{
    const cJSON *m = cJSON_GetObjectItemCaseSensitive(usage, name);
    if (!cJSON_IsObject(m)) return false;

    const cJSON *pct = cJSON_GetObjectItemCaseSensitive(m, "percent");
    if (!cJSON_IsNumber(pct) || !isfinite(pct->valuedouble)) return false;
    int p = (int)pct->valuedouble;
    if (p < 0) p = 0;
    if (p > 100) p = 100;

    const cJSON *status = cJSON_GetObjectItemCaseSensitive(m, "status");
    bool limited = false;
    if (status && !cJSON_IsNull(status)) {
        if (!cJSON_IsString(status)) return false;
        limited = strcmp(status->valuestring, "rate-limited") == 0;
    }

    const cJSON *resets = cJSON_GetObjectItemCaseSensitive(m, "resetsAt");
    time_t t = 0;
    if (resets && !cJSON_IsNull(resets)) {
        if (!cJSON_IsString(resets)) return false;
        t = parse_iso8601_utc(resets->valuestring);
        if (t == 0) return false;
    }

    out->percent = p;
    out->limited = limited;
    out->resets_at = t;
    return true;
}

usage_err_t usage_fetch(const char *api_key, account_result_t *out)
{
    out->fetched_at = time(NULL);
    out->http_status = 0;
    if (!api_key || !api_key[0]) {
        out->err = USAGE_ERR_401;
        return out->err;
    }

    http_ctx_t *ctx = calloc(1, sizeof(http_ctx_t));
    if (!ctx) {
        out->err = USAGE_ERR_PARSE;
        return out->err;
    }

    int status = 0;
    usage_err_t err = http_get_json(USAGE_URL, api_key, ctx, &status);
    out->http_status = status;
    if (err != USAGE_OK) {
        free(ctx);
        out->err = err;
        return err;
    }

    err = map_http_status(status);
    if (err != USAGE_OK) {
        if (err == USAGE_ERR_HTTP) ESP_LOGW(TAG, "usage: unexpected HTTP status %d", status);
        free(ctx);
        out->err = err;
        return err;
    }
    if (ctx->overflow) {
        free(ctx);
        out->err = USAGE_ERR_PARSE;
        return out->err;
    }

    cJSON *root = cJSON_Parse(ctx->buf);
    if (!root) {
        ESP_LOGW(TAG, "usage: invalid JSON (%d bytes)", ctx->len);
        free(ctx);
        out->err = USAGE_ERR_PARSE;
        return out->err;
    }

    const cJSON *usage = cJSON_GetObjectItemCaseSensitive(root, "usage");
    usage_meter_t r = {0}, w = {0}, m = {0};
    bool ok = cJSON_IsObject(usage) &&
              parse_meter(usage, "rolling", &r) &&
              parse_meter(usage, "weekly", &w) &&
              parse_meter(usage, "monthly", &m);
    cJSON_Delete(root);
    free(ctx);

    if (!ok) {
        ESP_LOGW(TAG, "usage: missing usage meters in response");
        out->err = USAGE_ERR_PARSE;
        return out->err;
    }

    out->rolling = r;
    out->weekly = w;
    out->monthly = m;
    out->err = USAGE_OK;
    out->valid = true;
    ESP_LOGI(TAG, "usage: 5h=%d%% (%s) week=%d%% month=%d%%",
             r.percent, r.limited ? "limited" : "ok", w.percent, m.percent);
    return USAGE_OK;
}

static bool json_number_or_str(const cJSON *obj, const char *key, double *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    double d;
    if (cJSON_IsNumber(v)) {
        d = v->valuedouble;
    } else if (cJSON_IsString(v) && v->valuestring && v->valuestring[0]) {
        char *end = NULL;
        d = strtod(v->valuestring, &end);
        if (end == v->valuestring) return false;
        while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') end++;
        if (*end != '\0') return false;
    } else {
        return false;
    }
    if (!isfinite(d)) return false;
    *out = d;
    return true;
}

usage_err_t deepseek_fetch(const char *api_key, account_result_t *out)
{
    out->fetched_at = time(NULL);
    out->http_status = 0;
    if (!api_key || !api_key[0]) {
        out->err = USAGE_ERR_401;
        return out->err;
    }

    http_ctx_t *ctx = calloc(1, sizeof(http_ctx_t));
    if (!ctx) {
        out->err = USAGE_ERR_PARSE;
        return out->err;
    }

    int status = 0;
    usage_err_t err = http_get_json(DEEPSEEK_BALANCE_URL, api_key, ctx, &status);
    out->http_status = status;
    if (err != USAGE_OK) {
        free(ctx);
        out->err = err;
        return err;
    }

    err = map_http_status(status);
    if (err != USAGE_OK) {
        if (err == USAGE_ERR_HTTP) ESP_LOGW(TAG, "deepseek: unexpected HTTP status %d", status);
        free(ctx);
        out->err = err;
        return err;
    }
    if (ctx->overflow) {
        free(ctx);
        out->err = USAGE_ERR_PARSE;
        return out->err;
    }

    cJSON *root = cJSON_Parse(ctx->buf);
    if (!root) {
        ESP_LOGW(TAG, "deepseek: invalid JSON (%d bytes)", ctx->len);
        free(ctx);
        out->err = USAGE_ERR_PARSE;
        return out->err;
    }

    const cJSON *avail = cJSON_GetObjectItemCaseSensitive(root, "is_available");
    const cJSON *infos = cJSON_GetObjectItemCaseSensitive(root, "balance_infos");
    if (!cJSON_IsBool(avail) || (cJSON_IsTrue(avail) && !cJSON_IsArray(infos))) {
        cJSON_Delete(root);
        free(ctx);
        ESP_LOGW(TAG, "deepseek: missing is_available / balance_infos");
        out->err = USAGE_ERR_PARSE;
        return out->err;
    }

    bool available = cJSON_IsTrue(avail);
    const cJSON *first = NULL;
    const cJSON *cny = NULL;
    const cJSON *it = NULL;
    if (cJSON_IsArray(infos)) {
        cJSON_ArrayForEach(it, infos) {
            if (!cJSON_IsObject(it)) continue;
            if (!first) first = it;
            const cJSON *cur = cJSON_GetObjectItemCaseSensitive(it, "currency");
            if (cJSON_IsString(cur) && strcmp(cur->valuestring, "CNY") == 0) {
                cny = it;
                break;
            }
        }
    }
    const cJSON *sel = cny ? cny : first;

    double total = 0.0, granted = 0.0, topped = 0.0;
    char currency[sizeof(out->ds_currency)];
    snprintf(currency, sizeof(currency), "CNY");
    if (sel) {
        const cJSON *cur = cJSON_GetObjectItemCaseSensitive(sel, "currency");
        if (cJSON_IsString(cur) && cur->valuestring[0]) {
            strncpy(currency, cur->valuestring, sizeof(currency) - 1);
            currency[sizeof(currency) - 1] = '\0';
        } else {
            cJSON_Delete(root);
            free(ctx);
            ESP_LOGW(TAG, "deepseek: missing balance currency");
            out->err = USAGE_ERR_PARSE;
            return out->err;
        }
        if (!json_number_or_str(sel, "total_balance", &total) ||
            !json_number_or_str(sel, "granted_balance", &granted) ||
            !json_number_or_str(sel, "topped_up_balance", &topped)) {
            cJSON_Delete(root);
            free(ctx);
            ESP_LOGW(TAG, "deepseek: invalid balance fields");
            out->err = USAGE_ERR_PARSE;
            return out->err;
        }
    } else if (available) {
        cJSON_Delete(root);
        free(ctx);
        ESP_LOGW(TAG, "deepseek: available but no balance_infos entry");
        out->err = USAGE_ERR_PARSE;
        return out->err;
    }
    memcpy(out->ds_currency, currency, sizeof(currency));
    out->ds_total = total;
    out->ds_granted = granted;
    out->ds_topped = topped;
    out->ds_available = available;

    cJSON_Delete(root);
    free(ctx);

    out->err = USAGE_OK;
    out->valid = true;
    ESP_LOGI(TAG, "deepseek: %s %.2f %s (granted %.2f, topped %.2f)",
             available ? "available" : "unavailable",
             out->ds_total, out->ds_currency, out->ds_granted, out->ds_topped);
    return USAGE_OK;
}
