// Display decisions without hardware access (host-tested): night window, brightness from the
// light sensor, and whether the tube supply should be on.
#pragma once
#ifdef HOST_TEST
#include <stdbool.h>
#else
#include "c_types.h"
#endif
#include <stdint.h>

// True if hour (0..23) lies in [off_hour, on_hour), wrapping past midnight. off == on: never.
bool night_window(int hour, int off_hour, int on_hour);

// Next brightness level (0..7) from the current one and the averaged ADC reading.
uint8_t brightness_level(uint8_t current, uint32_t adc, uint32_t step, uint32_t hyst);

// Tube supply state. Day: Key1 toggles it, and the next night start or end resets the
// toggle. Night: off; Key1 shows the time for wake_ms, a second press ends that early.
typedef struct {
    bool night;
    bool user_off;
    bool waking;
    uint32_t wake_until_ms;
} tube_policy;

void tube_policy_update(tube_policy *p, bool night, uint32_t now_ms);
void tube_policy_key(tube_policy *p, uint32_t now_ms, uint32_t wake_ms);
bool tube_policy_on(const tube_policy *p);
