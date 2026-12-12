#include "tz_zones_api.h"

#ifdef HOST_TEST
#define ICACHE_FLASH_ATTR
static uint8_t flash_byte(const char *p) { return (uint8_t)*p; }
#else
#include "c_types.h"
// The list is in flash, which allows only aligned 32-bit reads.
static uint8_t ICACHE_FLASH_ATTR flash_byte(const char *p) {
    const uint32_t a = (uint32_t)p;
    return (uint8_t)(*(const uint32_t *)(a & ~3u) >> ((a & 3u) * 8));
}
#endif

#define TZ_ZONES_TABLE
#include "tz_zones.h"

// Copies the string at p (flash) to out, at most out_len - 1 characters; returns the position
// after its terminating NUL, or 0 if it does not fit.
static const char *ICACHE_FLASH_ATTR copy(const char *p, char *out, uint32_t out_len) {
    uint32_t n = 0;
    for (;;) {
        const char c = (char)flash_byte(p++);
        if (out) {
            if (n + 1 > out_len) return 0;
            out[n] = c;
        }
        n++;
        if (!c) return p;
    }
}

bool ICACHE_FLASH_ATTR tz_zone_at(uint32_t index, char *name, uint32_t name_len, char *posix,
                                  uint32_t posix_len) {
    const char *p = TZ_ZONES;
    for (uint32_t i = 0; flash_byte(p); i++) {
        if (i == index) {
            return (p = copy(p, name, name_len)) != 0 && copy(p, posix, posix_len) != 0;
        }
        p = copy(copy(p, 0, 0), 0, 0);
    }
    return false;
}

bool ICACHE_FLASH_ATTR tz_zone_find(const char *name, char *posix, uint32_t posix_len) {
    const char *p = TZ_ZONES;
    while (flash_byte(p)) {
        const char *q = p;
        const char *n = name;
        while (*n && flash_byte(q) == (uint8_t)*n) {
            q++;
            n++;
        }
        const bool match = !*n && !flash_byte(q);
        p = copy(p, 0, 0);
        if (match) return copy(p, posix, posix_len) != 0;
        p = copy(p, 0, 0);
    }
    return false;
}
