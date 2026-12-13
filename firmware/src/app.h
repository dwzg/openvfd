// State of the clock application, for the configuration page.
#pragma once
#include "c_types.h"
#include <stdint.h>

typedef struct {
    uint32_t utc;            // 0 = no valid time
    const char *source;      // "sntp", "rtc", "none"
    bool tube_on;
    bool night;
    bool waking;
    uint8_t brightness;      // current level 0..7
    uint32_t light;          // averaged light sensor reading
    uint32_t uptime_s;
    bool synced;             // at least one SNTP answer since the start
    uint32_t sync_age_s;     // since the last one
} app_status;

void app_get_status(app_status *st);
void app_settings_changed(void);   // apply `settings` immediately
