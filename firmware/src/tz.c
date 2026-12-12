#include "tz.h"

#ifdef HOST_TEST
#define ICACHE_FLASH_ATTR
#endif

// Howard Hinnant's algorithms (http://howardhinnant.github.io/date_algorithms.html).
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

static int weekday(int32_t days) { return (int)(((days + 4) % 7 + 7) % 7); }   // 1970-01-01: Thu

static bool is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

// ---- parser ----

static bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool is_digit(char c) { return c >= '0' && c <= '9'; }

static const char *ICACHE_FLASH_ATTR parse_abbr(const char *p, char *out) {
    uint32_t n = 0;
    if (*p == '<') {
        p++;
        while (*p && *p != '>') {
            if (!is_alpha(*p) && !is_digit(*p) && *p != '+' && *p != '-') return 0;
            if (n + 1 >= TZ_ABBR_MAX) return 0;
            out[n++] = *p++;
        }
        if (*p != '>') return 0;
        p++;
    } else {
        while (is_alpha(*p)) {
            if (n + 1 >= TZ_ABBR_MAX) return 0;
            out[n++] = *p++;
        }
    }
    if (n < 3) return 0;
    out[n] = '\0';
    return p;
}

static const char *ICACHE_FLASH_ATTR parse_num(const char *p, int32_t max, int32_t *out) {
    if (!is_digit(*p)) return 0;
    int32_t v = 0;
    while (is_digit(*p)) {
        v = v * 10 + (*p++ - '0');
        if (v > max) return 0;
    }
    *out = v;
    return p;
}

// [+|-]hh[:mm[:ss]] in seconds.
static const char *ICACHE_FLASH_ATTR parse_hms(const char *p, int32_t max_h, int32_t *out) {
    int32_t sign = 1, h, m = 0, s = 0;
    if (*p == '+' || *p == '-') sign = *p++ == '-' ? -1 : 1;
    if (!(p = parse_num(p, max_h, &h))) return 0;
    if (*p == ':') {
        if (!(p = parse_num(p + 1, 59, &m))) return 0;
        if (*p == ':' && !(p = parse_num(p + 1, 59, &s))) return 0;
    }
    *out = sign * (h * 3600 + m * 60 + s);
    return p;
}

static const char *ICACHE_FLASH_ATTR parse_transition(const char *p, tz_transition *t) {
    int32_t a, b, c;
    if (*p == 'M') {
        if (!(p = parse_num(p + 1, 12, &a)) || *p != '.' || !(p = parse_num(p + 1, 5, &b)) ||
            *p != '.' || !(p = parse_num(p + 1, 6, &c)) || a < 1 || b < 1) {
            return 0;
        }
        t->kind = 'M';
        t->month = (uint8_t)a;
        t->week = (uint8_t)b;
        t->wday = (uint8_t)c;
    } else if (*p == 'J') {
        if (!(p = parse_num(p + 1, 365, &a)) || a < 1) return 0;
        t->kind = 'J';
        t->day = (uint16_t)a;
    } else {
        if (!(p = parse_num(p, 365, &a))) return 0;
        t->kind = 'N';
        t->day = (uint16_t)a;
    }
    t->time = 2 * 3600;
    if (*p == '/' && !(p = parse_hms(p + 1, 167, &t->time))) return 0;
    return p;
}

bool ICACHE_FLASH_ATTR tz_parse(const char *p, tz_rule *r) {
    int32_t off;
    if (!p || !(p = parse_abbr(p, r->std_abbr)) || !(p = parse_hms(p, 24, &off))) return false;
    r->std_east = -off;
    r->has_dst = false;
    r->dst_east = r->std_east;
    r->dst_abbr[0] = '\0';
    if (*p == '\0') return true;
    if (!(p = parse_abbr(p, r->dst_abbr))) return false;
    r->dst_east = r->std_east + 3600;
    if (*p != ',' && *p != '\0') {
        if (!(p = parse_hms(p, 24, &off))) return false;
        r->dst_east = -off;
    }
    // Rules are required: every tz database rule has them, and POSIX leaves the default open.
    if (*p != ',' || !(p = parse_transition(p + 1, &r->start)) || *p != ',' ||
        !(p = parse_transition(p + 1, &r->end)) || *p != '\0') {
        return false;
    }
    r->has_dst = true;
    return true;
}

// ---- conversion ----

// Day (days since 1970) of a transition in year y.
static int32_t ICACHE_FLASH_ATTR transition_day(const tz_transition *t, int y) {
    const int32_t jan1 = tz_days_from_civil(y, 1, 1);
    if (t->kind == 'J') return jan1 + t->day - 1 + (is_leap(y) && t->day >= 60);
    if (t->kind == 'N') return jan1 + t->day;
    static const uint8_t mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const int32_t first = tz_days_from_civil(y, t->month, 1);
    int32_t day = first + (t->wday - weekday(first) + 7) % 7 + (t->week - 1) * 7;
    const int32_t len = mdays[t->month - 1] + (t->month == 2 && is_leap(y));
    while (day >= first + len) day -= 7;   // week 5 = last
    return day;
}

// UTC instants of the transitions in year y.
static int64_t ICACHE_FLASH_ATTR start_utc(const tz_rule *r, int y) {
    return (int64_t)transition_day(&r->start, y) * 86400 + r->start.time - r->std_east;
}
static int64_t ICACHE_FLASH_ATTR end_utc(const tz_rule *r, int y) {
    return (int64_t)transition_day(&r->end, y) * 86400 + r->end.time - r->dst_east;
}

static bool ICACHE_FLASH_ATTR in_dst(int64_t utc, const tz_rule *r) {
    if (!r->has_dst) return false;
    int y, m, d;
    tz_civil_from_days((int32_t)((utc + r->std_east) / 86400), &y, &m, &d);
    // DST periods that start in the previous, this or the next calendar year: transitions with
    // large times or offsets can cross the year boundary.
    for (int yy = y - 1; yy <= y + 1; yy++) {
        const int64_t start = start_utc(r, yy);
        int64_t end = end_utc(r, yy);
        if (end <= start) end = end_utc(r, yy + 1);   // DST across New Year (southern style)
        if (utc >= start && utc < end) return true;
    }
    return false;
}

void ICACHE_FLASH_ATTR tz_local(uint32_t utc, const tz_rule *r, local_time *out) {
    out->dst = in_dst(utc, r);
    out->abbr = out->dst ? r->dst_abbr : r->std_abbr;
    const int64_t local = (int64_t)utc + (out->dst ? r->dst_east : r->std_east);
    const int32_t days = (int32_t)(local >= 0 ? local / 86400 : (local - 86399) / 86400);
    const int32_t secs = (int32_t)(local - (int64_t)days * 86400);
    tz_civil_from_days(days, &out->year, &out->month, &out->day);
    out->hour = secs / 3600;
    out->minute = secs / 60 % 60;
    out->second = secs % 60;
    out->wday = weekday(days);
}
