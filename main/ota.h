#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    OTA_JOB_NONE = 0,
    OTA_JOB_CHECK,
    OTA_JOB_INSTALL,
} ota_job_t;

enum {
    OTA_STATUS_IDLE = 0,
    OTA_STATUS_CHECKING,
    OTA_STATUS_DOWNLOADING,
    OTA_STATUS_VERIFYING,
    OTA_STATUS_ERROR,
    OTA_STATUS_REBOOTING,
};

typedef struct {
    bool available;
    char version[24];
    char file[48];
    char sha256[65];
    uint32_t size;
    int64_t release_time;  // UTC epoch of manifest built_at
    int days;              // whole days since release
    uint32_t last_check;   // UTC epoch of last successful/attempted check
    uint8_t status;        // OTA_STATUS_*
    uint8_t progress;      // 0..100
    char error[64];
} ota_info_t;

// Loads cached OTA state from NVS and initialises internal mutex.
void ota_init(void);

// Marks the running OTA image as valid (cancels pending rollback if any).
void ota_mark_valid(void);

// Requests an immediate stable-channel manifest check / OTA install.
void ota_request_check(void);
bool ota_request_install(void);

// Worker lifecycle used by the main loop (one-shot task, fetch paused).
bool ota_is_running(void);
ota_job_t ota_next_job(bool net);
bool ota_start_job(ota_job_t job);

// Thread-safe snapshot of OTA state for the web UI / status endpoint.
void ota_get_info(ota_info_t *out);
