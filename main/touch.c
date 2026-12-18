#include "touch.h"
#include "config.h"

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_cpu.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "touch";
static portMUX_TYPE s_touch_mux = portMUX_INITIALIZER_UNLOCKED;

// Number of consecutive scans to confirm a press/release (scan period is
// ~20 ms in the main loop -> ~60 ms debounce).
#define TOUCH_DEBOUNCE_SCANS 3

// A finger must add at least this many CPU cycles to the charge time.
// ESP32-C3 runs at 160 MHz -> 400 cycles = 2.5 us. Tune here if your pads
// need more/less sensitivity.
#define TOUCH_MIN_DELTA_CYCLES 400

// Take several measurements per scan and use the minimum. Instruction-cache
// misses (e.g. after the fetch task runs TLS) and interrupt preemption can
// only inflate the measured charge time; the minimum rejects those spikes
// while a real finger increases every sample.
#define TOUCH_SAMPLE_COUNT 3

// Abort a measurement that looks stuck (about 125 us at 160 MHz).
#define TOUCH_TIMEOUT_CYCLES 20000

// Samples used for the initial untouched baseline (minimum is used so a
// finger resting on a pad at boot is ignored).
#define TOUCH_CALIBRATION_SAMPLES 32

typedef struct {
    gpio_num_t pin;
    uint32_t baseline;
    uint32_t threshold;
    uint8_t count;   // debounce counter 0..TOUCH_DEBOUNCE_SCANS
    bool held;
} touch_pad_t;

static touch_pad_t s_pads[2] = {
    { .pin = PIN_TOUCH_LEFT },
    { .pin = PIN_TOUCH_RIGHT },
};

static uint32_t measure_pad(gpio_num_t pin)
{
    // Release the pull-up before driving low so the output driver does not
    // fight the internal pull-up (and the following charge starts from zero).
    gpio_set_pull_mode(pin, GPIO_FLOATING);
    // Discharge the pad strongly through the output driver.
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 0);
    esp_rom_delay_us(4);

    // Release the pin and charge it through the internal pull-up. The time
    // from enabling the pull-up until the input reads high grows with the
    // pad's capacitance (a finger adds ~tens of pF). The charge measurement
    // runs with interrupts disabled (bounded by TOUCH_TIMEOUT_CYCLES ~125 us)
    // so an ISR/preemption cannot inflate the cycle count.
    gpio_set_direction(pin, GPIO_MODE_INPUT);
    uint32_t elapsed;
    portENTER_CRITICAL(&s_touch_mux);
    uint32_t start = (uint32_t)esp_cpu_get_cycle_count();
    gpio_set_pull_mode(pin, GPIO_PULLUP_ONLY);
    while (gpio_get_level(pin) == 0) {
        if ((uint32_t)(esp_cpu_get_cycle_count() - start) > TOUCH_TIMEOUT_CYCLES) {
            break;
        }
    }
    elapsed = (uint32_t)(esp_cpu_get_cycle_count() - start);
    portEXIT_CRITICAL(&s_touch_mux);
    return elapsed > TOUCH_TIMEOUT_CYCLES ? TOUCH_TIMEOUT_CYCLES : elapsed;
}

static void apply_baseline(touch_pad_t *p, uint32_t baseline)
{
    p->baseline = baseline;
    // Keep the delta threshold proportional to the baseline so a baseline
    // snap (e.g. after a finger removed from a pad during boot calibration)
    // cannot leave a stale, overly high threshold.
    uint32_t threshold = baseline / 2;
    if (threshold < TOUCH_MIN_DELTA_CYCLES) threshold = TOUCH_MIN_DELTA_CYCLES;
    p->threshold = threshold;
}

void touch_init(void)
{
    for (int i = 0; i < 2; i++) {
        touch_pad_t *p = &s_pads[i];
        gpio_reset_pin(p->pin);
        gpio_set_direction(p->pin, GPIO_MODE_INPUT);
        gpio_set_pull_mode(p->pin, GPIO_FLOATING);

        uint32_t min = UINT32_MAX;
        for (int n = 0; n < TOUCH_CALIBRATION_SAMPLES; n++) {
            uint32_t d = measure_pad(p->pin);
            if (d < min) min = d;
            esp_rom_delay_us(150);
        }
        apply_baseline(p, min);
        p->count = 0;
        p->held = false;
        ESP_LOGI(TAG, "GPIO%d baseline=%lu cycles (~%lu us), delta threshold=%lu cycles",
                 p->pin, (unsigned long)p->baseline,
                 (unsigned long)(p->baseline / 160), (unsigned long)p->threshold);
    }
}

uint8_t touch_scan(void)
{
    uint8_t pressed = 0;
    for (int i = 0; i < 2; i++) {
        touch_pad_t *p = &s_pads[i];
        uint32_t d = UINT32_MAX;
        for (int s = 0; s < TOUCH_SAMPLE_COUNT; s++) {
            uint32_t m = measure_pad(p->pin);
            if (m < d) d = m;
        }
        bool raw = d > p->baseline + p->threshold;

        // Slow baseline tracking while untouched compensates for temperature
        // and humidity drift; touching only raises the measured time.
        if (!raw && p->count == 0) {
            if (d < p->baseline) {
                apply_baseline(p, d);
            } else if (d > p->baseline) {
                apply_baseline(p, p->baseline + ((d - p->baseline) >> 6));
            }
        }

        if (raw) {
            if (p->count < TOUCH_DEBOUNCE_SCANS) p->count++;
            if (p->count >= TOUCH_DEBOUNCE_SCANS && !p->held) {
                p->held = true;
                pressed |= (uint8_t)(1u << i);
                ESP_LOGI(TAG, "pad %d press: d=%lu base=%lu th=%lu",
                         i, (unsigned long)d, (unsigned long)p->baseline,
                         (unsigned long)p->threshold);
            }
        } else {
            if (p->count > 0) p->count--;
            if (p->count == 0 && p->held) {
                p->held = false;
                ESP_LOGI(TAG, "pad %d release: d=%lu base=%lu th=%lu",
                         i, (unsigned long)d, (unsigned long)p->baseline,
                         (unsigned long)p->threshold);
            }
        }
    }
    return pressed;
}

uint8_t touch_held(void)
{
    uint8_t mask = 0;
    for (int i = 0; i < 2; i++) {
        if (s_pads[i].held) mask |= (uint8_t)(1u << i);
    }
    return mask;
}
