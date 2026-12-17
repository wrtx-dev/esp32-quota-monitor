#include "usage.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "cJSON.h"

static const char *TAG = "usage";

#define RESP_BUF_SIZE 768

typedef struct {
    char buf[RESP_BUF_SIZE];
    int len;
} http_ctx_t;

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    http_ctx_t *ctx = (http_ctx_t *)evt->user_data;
    if (!ctx) return ESP_OK;
    switch (evt->event_id) {
    case HTTP_EVENT_ON_DATA:
        if (evt->data && evt->data_len > 0 && ctx->len < RESP_BUF_SIZE - 1) {
            int n = evt->data_len;
            if (n > RESP_BUF_SIZE - 1 - ctx->len) n = RESP_BUF_SIZE - 1 - ctx->len;
            memcpy(ctx->buf + ctx->len, evt->data, n);
            ctx->len += n;
            ctx->buf[ctx->len] = '\0';
        }
        break;
    default:
        break;
    }
    return ESP_OK;
}

// Performs a GET request and stores the body in ctx.
// Returns USAGE_OK when the request completed (see *status_out for HTTP code),
// USAGE_ERR_NET on transport failure.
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

// Converts "YYYY-MM-DDTHH:MM:SS(.sss)Z" to a UTC epoch. Returns 0 on failure.
static time_t parse_iso8601_utc(const char *s)
{
    if (!s) return 0;
    int Y, M, D, h, m, sec;
    if (sscanf(s, "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &m, &sec) != 6) return 0;
    if (M < 1 || M > 12 || D < 1 || D > 31) return 0;

    // days_from_civil (Howard Hinnant)
    int y = Y - (M <= 2 ? 1 : 0);
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153u * (unsigned)(M + (M > 2 ? -3 : 9)) + 2u) / 5u + (unsigned)D - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    long long days = (long long)era * 146097LL + (long long)doe - 719468LL;

    long long epoch = days * 86400LL + (long long)h * 3600LL + (long long)m * 60LL + sec;
    if (epoch < 0) return 0;
    return (time_t)epoch;
}

static bool parse_meter(const cJSON *usage, const char *name, usage_meter_t *out)
{
    const cJSON *m = cJSON_GetObjectItemCaseSensitive(usage, name);
    if (!cJSON_IsObject(m)) return false;

    const cJSON *pct = cJSON_GetObjectItemCaseSensitive(m, "percent");
    int p = 0;
    if (cJSON_IsNumber(pct)) p = pct->valueint;
    if (p < 0) p = 0;
    if (p > 100) p = 100;

    const cJSON *status = cJSON_GetObjectItemCaseSensitive(m, "status");
    bool limited = cJSON_IsString(status) && strcmp(status->valuestring, "rate-limited") == 0;

    const cJSON *resets = cJSON_GetObjectItemCaseSensitive(m, "resetsAt");
    time_t t = 0;
    if (cJSON_IsString(resets)) t = parse_iso8601_utc(resets->valuestring);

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

static double json_number_or_str(const cJSON *obj, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsNumber(v)) return v->valuedouble;
    if (cJSON_IsString(v) && v->valuestring) return strtod(v->valuestring, NULL);
    return 0.0;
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

    cJSON *root = cJSON_Parse(ctx->buf);
    if (!root) {
        ESP_LOGW(TAG, "deepseek: invalid JSON (%d bytes)", ctx->len);
        free(ctx);
        out->err = USAGE_ERR_PARSE;
        return out->err;
    }

    const cJSON *avail = cJSON_GetObjectItemCaseSensitive(root, "is_available");
    const cJSON *infos = cJSON_GetObjectItemCaseSensitive(root, "balance_infos");
    if (!cJSON_IsBool(avail) || !cJSON_IsArray(infos)) {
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
    cJSON_ArrayForEach(it, infos) {
        if (!cJSON_IsObject(it)) continue;
        if (!first) first = it;
        const cJSON *cur = cJSON_GetObjectItemCaseSensitive(it, "currency");
        if (cJSON_IsString(cur) && strcmp(cur->valuestring, "CNY") == 0) {
            cny = it;
            break;
        }
    }
    const cJSON *sel = cny ? cny : first;

    if (sel) {
        const cJSON *cur = cJSON_GetObjectItemCaseSensitive(sel, "currency");
        if (cJSON_IsString(cur)) {
            strncpy(out->ds_currency, cur->valuestring, sizeof(out->ds_currency) - 1);
            out->ds_currency[sizeof(out->ds_currency) - 1] = '\0';
        } else {
            snprintf(out->ds_currency, sizeof(out->ds_currency), "CNY");
        }
        out->ds_total = json_number_or_str(sel, "total_balance");
        out->ds_granted = json_number_or_str(sel, "granted_balance");
        out->ds_topped = json_number_or_str(sel, "topped_up_balance");
    } else {
        snprintf(out->ds_currency, sizeof(out->ds_currency), "CNY");
        out->ds_total = 0.0;
        out->ds_granted = 0.0;
        out->ds_topped = 0.0;
    }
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
