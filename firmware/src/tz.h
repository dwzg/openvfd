// UTC -> local time from a POSIX TZ rule, computed without libc.
//
// Format (POSIX.1, with the RFC 8536 extensions used by the tz database):
//   std offset [dst [offset] ,start[/time],end[/time]]
//   std, dst   3+ letters, or <...> with letters, digits, + and -
//   offset     [+|-]hh[:mm[:ss]], positive = west of Greenwich (CET-1 is UTC+1)
//   start/end  Mm.w.d (month, week 1..5 with 5 = last, weekday 0 = Sunday),
//              Jn (day 1..365, February 29 never counted) or n (day 0..365)
//   time       [+|-]hh[:mm[:ss]], hours -167..167, default 02:00; start is in standard time,
//              end in daylight time
// Example: Europe/Berlin = "CET-1CEST,M3.5.0,M10.5.0/3".
#pragma once
#ifdef HOST_TEST
#include <stdbool.h>
#else
#include "c_types.h"
#endif
#include <stdint.h>

#define TZ_ABBR_MAX 8

typedef struct {
    uint8_t kind;          // 'M', 'J' or 'N'
    uint8_t month, week, wday;
    uint16_t day;          // J: 1..365, N: 0..365
    int32_t time;          // seconds after local midnight, may be negative or > 24 h
} tz_transition;

typedef struct {
    int32_t std_east;      // seconds east of UTC in standard time
    int32_t dst_east;
    bool has_dst;
    tz_transition start, end;
    char std_abbr[TZ_ABBR_MAX], dst_abbr[TZ_ABBR_MAX];
} tz_rule;

typedef struct {
    int year, month, day;  // month 1..12, day 1..31
    int hour, minute, second;
    int wday;              // 0 = Sunday
    bool dst;              // the rule's second (dst) offset applies
    const char *abbr;      // points into the tz_rule
} local_time;

bool tz_parse(const char *posix, tz_rule *rule);   // false: not a valid rule
void tz_local(uint32_t utc, const tz_rule *rule, local_time *out);

// Civil date helpers (proleptic Gregorian, days since 1970-01-01).
int32_t tz_days_from_civil(int y, int m, int d);
void tz_civil_from_days(int32_t days, int *y, int *m, int *d);
