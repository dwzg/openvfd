// Sub-second time from an RTC that only tells whole seconds (host-tested, no hardware access).
//
// The RTC is the time; the ESP8266's microsecond counter only interpolates between its seconds.
// Every RTC read says that the RTC's time lies within one known second. The intersection of these
// statements is an interval for the RTC's offset to the microsecond counter; its middle is used.
// A read close to the expected second boundary halves the interval, whatever it returns.
#pragma once
#ifdef HOST_TEST
#include <stdbool.h>
#else
#include "c_types.h"
#endif
#include <stdint.h>

#define RTC_CLOCK_DRIFT_PPM 50   // RTC and ESP8266 crystal against each other, generous

typedef struct {
    bool valid;
    uint8_t jumps;       // successive reads that contradict the interval by more than a second
    int64_t lo, hi;      // bounds of (RTC time - microsecond counter), microseconds
    uint64_t updated;    // counter value the bounds refer to
} rtc_clock;

// The RTC returned `utc` in a read between counter values t0 and t1.
void rtc_clock_read(rtc_clock *c, uint64_t t0, uint64_t t1, uint32_t utc);
// The RTC was set to the start of second `utc` between t0 and t1.
void rtc_clock_set(rtc_clock *c, uint64_t t0, uint64_t t1, uint32_t utc);

uint64_t rtc_clock_utc_us(const rtc_clock *c, uint64_t now);     // only if valid
uint32_t rtc_clock_error_us(const rtc_clock *c, uint64_t now);   // bound of the interpolation error
