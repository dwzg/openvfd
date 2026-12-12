#include "tz.h"

#ifdef HOST_TEST
#define ICACHE_FLASH_ATTR
#endif

// Howard Hinnant's algorithms (http://howardhinnant.github.io/date_algorithms.html),
// valid for any year in range here.
int32_t ICACHE_FLASH_ATTR tz_days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    const int32_t era = (y >= 0 ? y : y - 399) / 400;
    const int32_t yoe = y - era * 400;                                  // [0, 399]
    const int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; // [0, 365]
    const int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;          // [0, 146096]
    return era * 146097 + doe - 719468;
}

void ICACHE_FLASH_ATTR tz_civil_from_days(int32_t z, int *y, int *m, int *d) {
    z += 719468;
    const int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int32_t doe = z - era * 146097;                                   // [0, 146096]
    const int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; // [0, 399]
    const int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);            // [0, 365]
    const int32_t mp = (5 * doy + 2) / 153;                                 // [0, 11]
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = yoe + era * 400 + (*m <= 2);
}

static int weekday(int32_t days) { return (int)((days + 4) % 7); }   // 1970-01-01 was a Thursday

static int32_t last_sunday(int year, int month) {
    const int32_t first_next = tz_days_from_civil(month == 12 ? year + 1 : year,
                                                  month == 12 ? 1 : month + 1, 1);
    const int32_t last = first_next - 1;
    return last - weekday(last);
}

void ICACHE_FLASH_ATTR tz_eu_local(uint32_t utc, int32_t std_offset_s, local_time *out) {
    int y, m, d;
    tz_civil_from_days((int32_t)(utc / 86400), &y, &m, &d);   // UTC year decides the rule
    const uint32_t start = (uint32_t)last_sunday(y, 3) * 86400u + 3600u;
    const uint32_t end = (uint32_t)last_sunday(y, 10) * 86400u + 3600u;
    out->dst = utc >= start && utc < end;

    const uint32_t local = utc + (uint32_t)std_offset_s + (out->dst ? 3600u : 0u);
    const int32_t days = (int32_t)(local / 86400);
    const uint32_t secs = local % 86400;
    tz_civil_from_days(days, &out->year, &out->month, &out->day);
    out->hour = (int)(secs / 3600);
    out->minute = (int)(secs / 60 % 60);
    out->second = (int)(secs % 60);
    out->wday = weekday(days);
}
