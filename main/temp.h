#pragma once

#include <stdbool.h>

// Number of recent temperature samples kept in RAM (one per temp_update()).
#define TEMP_HISTORY_LEN 60

// Internal ESP32-C3 temperature sensor (approximate die temperature).
// Install/enable the sensor once at boot; returns false if unavailable.
bool temp_init(void);

// Reads the sensor, updates the cached value and appends one history sample
// (call about every 5 seconds from the main task).
bool temp_update(void);

// Returns the latest cached reading in degrees Celsius.
bool temp_get_celsius(float *out);

// Copies the history chronologically (oldest first), returning the count.
int temp_history_snapshot(float *out, int max);
