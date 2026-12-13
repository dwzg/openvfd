// Sets the RTC from NTP once an hour. Display and everything else read only the RTC (rtc.h).
//
// The SDK's SNTP client is not used: it drops the fraction of the second, so it is up to 1 s late.
// Without an answer the next request follows after 5 s, doubling up to 5 min.
#pragma once
#include "c_types.h"
#include <stdint.h>

uint64_t mono_us(void);             // microseconds since start; call at least every 35 minutes
uint32_t uptime_s(void);

void timesync_online(void);         // WiFi has an IP address: sends a request if one is due
bool timesync_age_s(uint32_t *age); // since the RTC was last set; false: not since the start
