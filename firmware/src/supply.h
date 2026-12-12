// Tube supply: 25 kHz PWM on GPIO9 (most likely the filament drive) and enable on GPIO10 (most
// likely the high voltage). Values and order copied from the stock firmware, see docs/hardware.md.
#pragma once
#include "c_types.h"
#include <stdint.h>

#define SUPPLY_PWM_FREQ   25000
#define SUPPLY_PWM_RANGE  255
#define SUPPLY_PWM_DUTY   20     // stock value; do not raise without measuring what GPIO9 drives

// PWM only (GPIO10 untouched). For measurements and as first stage of supply_on().
void supply_pwm_start(void);
void supply_pwm_stop(void);
bool supply_pwm_running(void);

// Stock sequence: PWM, 500 ms, GPIO10 high. Off: GPIO10 low, 500 ms, PWM off. Non-blocking.
void supply_on(void);
void supply_off(void);

typedef struct {
    uint32_t pulses;       // NMIs since start
    uint32_t high_min;     // shortest measured high time, APB ticks (12.5 ns)
    uint32_t high_max;     // longest
} supply_stats;

void supply_get_stats(supply_stats *out, bool reset_minmax);
uint32_t supply_high_ticks(void);
uint32_t supply_period_ticks(void);
