#pragma once

#include <stdbool.h>

// Internal ESP32-C3 temperature sensor (approximate die temperature).
// Install/enable the sensor once at boot; returns false if unavailable.
bool temp_init(void);

// Reads the sensor and updates the cached value (main task only).
bool temp_update(void);

// Returns the latest cached reading in degrees Celsius.
bool temp_get_celsius(float *out);
