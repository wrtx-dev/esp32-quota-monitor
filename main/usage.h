#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

typedef enum {
    USAGE_OK = 0,
    USAGE_ERR_NET,     // DNS/TCP/TLS/timeout
    USAGE_ERR_401,     // bad / missing API key
    USAGE_ERR_403,     // no active subscription for this key
    USAGE_ERR_429,     // rate limited
    USAGE_ERR_HTTP,    // any other HTTP status
    USAGE_ERR_PARSE,   // malformed response
} usage_err_t;

typedef struct {
    int percent;        // 0..100
    bool limited;       // status == "rate-limited"
    time_t resets_at;   // UTC epoch, 0 if unknown
} usage_meter_t;

typedef struct {
    bool valid;             // at least one successful fetch
    usage_err_t err;
    int http_status;
    time_t fetched_at;

    // OpenCode Go meters
    usage_meter_t rolling;  // 5-hour window
    usage_meter_t weekly;
    usage_meter_t monthly;

    // DeepSeek balance
    bool ds_available;
    char ds_currency[8];
    double ds_total;
    double ds_granted;
    double ds_topped;
} account_result_t;

// OpenCode Go subscription usage. Never blocks forever (10 second timeout).
usage_err_t usage_fetch(const char *api_key, account_result_t *out);

// DeepSeek official API balance. Never blocks forever (10 second timeout).
usage_err_t deepseek_fetch(const char *api_key, account_result_t *out);
