#include "rtc_clock.h"

#ifdef HOST_TEST
#define ICACHE_FLASH_ATTR
#endif

#define SECOND_US 1000000
#define JUMP_READS 3   // a single wrong read does not move the clock

static int64_t ICACHE_FLASH_ATTR widening(const rtc_clock *c, uint64_t now) {
    return now > c->updated ? (int64_t)((now - c->updated) * RTC_CLOCK_DRIFT_PPM / 1000000u) + 1 : 0;
}

void ICACHE_FLASH_ATTR rtc_clock_read(rtc_clock *c, uint64_t t0, uint64_t t1, uint32_t utc) {
    const int64_t start = (int64_t)utc * SECOND_US;
    const int64_t lo = start - (int64_t)t1, hi = start + SECOND_US - (int64_t)t0;
    if (c->valid) {
        const int64_t w = widening(c, t1);
        const int64_t old_lo = c->lo - w, old_hi = c->hi + w;
        if (lo > old_hi + SECOND_US || hi < old_lo - SECOND_US) {
            if (++c->jumps < JUMP_READS) return;   // else start over with this read
        } else {
            c->jumps = 0;
            c->lo = lo > old_lo ? lo : old_lo;
            c->hi = hi < old_hi ? hi : old_hi;
            if (c->lo > c->hi) {   // just past each other: the new read decides
                if (lo > old_hi) c->hi = c->lo; else c->lo = c->hi;
            }
            c->updated = t1;
            return;
        }
    }
    c->valid = true;
    c->jumps = 0;
    c->lo = lo;
    c->hi = hi;
    c->updated = t1;
}

void ICACHE_FLASH_ATTR rtc_clock_set(rtc_clock *c, uint64_t t0, uint64_t t1, uint32_t utc) {
    c->valid = true;
    c->jumps = 0;
    c->lo = (int64_t)utc * SECOND_US - (int64_t)t1;
    c->hi = (int64_t)utc * SECOND_US - (int64_t)t0;
    c->updated = t1;
}

uint64_t ICACHE_FLASH_ATTR rtc_clock_utc_us(const rtc_clock *c, uint64_t now) {
    return (uint64_t)((int64_t)now + c->lo + (c->hi - c->lo) / 2);
}

uint32_t ICACHE_FLASH_ATTR rtc_clock_error_us(const rtc_clock *c, uint64_t now) {
    const int64_t e = (c->hi - c->lo) / 2 + widening(c, now);
    return e > 0xFFFFFFFFll ? 0xFFFFFFFFu : (uint32_t)e;
}
