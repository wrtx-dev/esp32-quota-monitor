#pragma once

#include <stdint.h>

// Software capacitive touch sensing for the two bare copper pads on PCB2
// (TP1/GPIO0 on the left, TP2/GPIO1 on the right).
//
// ESP32-C3 has no hardware touch peripheral, so this driver measures the
// charge time of each pad through the internal pull-up resistor. A finger
// adds capacitance and increases the measured time.
//
// The boards also work without electrodes (PCB1): the tiny unconnected pads
// stay below the detection threshold.

#define TOUCH_PAD_LEFT  (1u << 0)  // TP1 -> GPIO0
#define TOUCH_PAD_RIGHT (1u << 1)  // TP2 -> GPIO1

// Calibrates the untouched baseline of both pads. Call once after GPIO init,
// before the main loop (takes a few milliseconds).
void touch_init(void);

// Scans both pads. Call every ~20 ms. Returns a bitmask of pads that were
// newly pressed (debounced), using TOUCH_PAD_LEFT / TOUCH_PAD_RIGHT.
uint8_t touch_scan(void);

// Returns a bitmask of pads currently held down (debounced).
uint8_t touch_held(void);
