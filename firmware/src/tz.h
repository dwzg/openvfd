// UTC -> local time with the EU daylight saving rule, computed without libc.
// EU rule: summer time from the last Sunday of March 01:00 UTC to the last Sunday of October
// 01:00 UTC, the same instant in every EU time zone.
#pragma once
#ifdef HOST_TEST
#include <stdbool.h>
#else
#include "c_types.h"
#endif
#include <stdint.h>

typedef struct {
    int year, month, day;          // month 1..12, day 1..31
    int hour, minute, second;
    int wday;                      // 0 = Sunday
    bool dst;
} local_time;

// std_offset_s: standard time offset from UTC in seconds (Europe/Berlin: 3600).
void tz_eu_local(uint32_t utc, int32_t std_offset_s, local_time *out);

// Civil date helpers (proleptic Gregorian, days since 1970-01-01).
int32_t tz_days_from_civil(int y, int m, int d);
void tz_civil_from_days(int32_t days, int *y, int *m, int *d);
