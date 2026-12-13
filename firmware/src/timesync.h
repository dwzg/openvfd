// Network time: an SNTP client that keeps the sub-second part and the age of the last answer.
// (The SDK's client drops the fraction, so it is up to 1 s late, and does not tell how old its
// time is.)
//
// One request per hour. Without an answer: again after 5 s, doubling up to 5 min.
#pragma once
#include "c_types.h"
#include <stdint.h>

uint64_t mono_us(void);             // microseconds since start; call at least every 35 minutes
uint32_t uptime_s(void);

void timesync_online(void);         // WiFi has an IP address: sends a request if one is due
bool timesync_utc_us(uint64_t *utc);   // microseconds since 1970 UTC; false before the first answer
uint32_t timesync_age_s(void);      // since the last answer; only valid after the first one
