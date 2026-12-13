// The clock's time: kept by the RTC, which NTP sets once an hour.
//
// Display and NTP server use the RTC's time only; rtc_clock.h adds the fraction of the second.
// If the RTC does not answer, the time goes on from the last sync with the ESP8266's counter.
//
// The SDK's SNTP client is not used: it drops the fraction of the second. One request per hour;
// without an answer again after 5 s, doubling up to 5 min.
#pragma once
#include "c_types.h"
#include <stdint.h>

#include "ntp.h"

uint64_t mono_us(void);             // microseconds since start; call at least every 35 minutes
uint32_t uptime_s(void);

void timesync_init(void);           // reads the RTC (after rtc_init())
void timesync_tick(void);           // every 50 ms
void timesync_online(void);         // WiFi has an IP address: sends a request if one is due

bool timesync_now(uint64_t *utc_us);   // microseconds since 1970 UTC; false: no valid time
bool timesync_settled(void);           // the fraction of the second is known

typedef struct {
    ntp_source source;       // for the NTP server; last_sync survives a power cut (RTC)
    bool corrected;          // correction_us is valid: the clock had a time before the last sync
    int32_t correction_us;   // of the last sync, saturated
} sync_info;
void timesync_info(sync_info *info);
