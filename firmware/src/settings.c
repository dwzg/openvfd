#include "settings.h"
#include "config.h"
#include "tz_zones.h"

#include <stddef.h>

#ifdef HOST_TEST
#include <string.h>
#define ICACHE_FLASH_ATTR
#else
#include "osapi.h"
#include "spi_flash.h"
#endif

_Static_assert(sizeof(settings_t) == 88, "settings_t layout");
_Static_assert(sizeof(settings_record) == 100, "settings_record layout");
_Static_assert(sizeof(settings_record_v1) == 32, "settings_record_v1 layout");

static void str_copy(char *dst, const char *src, uint32_t len) {
    uint32_t i = 0;
    for (; i + 1 < len && src[i]; i++) dst[i] = src[i];
    while (i < len) dst[i++] = '\0';   // zero padding: the record bytes are deterministic
}

static bool str_ok(const char *s, uint32_t len) {   // NUL-terminated, printable ASCII
    for (uint32_t i = 0; i < len; i++) {
        if (!s[i]) return i > 0;
        if (s[i] < 0x20 || s[i] > 0x7E) return false;
    }
    return false;
}

void ICACHE_FLASH_ATTR settings_defaults(settings_t *s) {
    s->night_off_hour = NIGHT_OFF_HOUR;
    s->night_on_hour = NIGHT_ON_HOUR;
    s->night_wake_s = NIGHT_WAKE_S;
    s->brightness_fixed = BRIGHTNESS_AUTO;
    s->brightness_step = BRIGHTNESS_STEP;
    s->show_seconds = 1;
    s->reserved = 0;
    str_copy(s->tz_name, TZ_DEFAULT_NAME, sizeof(s->tz_name));
    str_copy(s->tz_posix, TZ_DEFAULT_POSIX, sizeof(s->tz_posix));
}

bool ICACHE_FLASH_ATTR settings_valid(const settings_t *s) {
    return s->night_off_hour <= 23 && s->night_on_hour <= 23 && s->night_wake_s >= 5 &&
           s->night_wake_s <= 600 &&
           (s->brightness_fixed <= 7 || s->brightness_fixed == BRIGHTNESS_AUTO) &&
           s->brightness_step >= 10 && s->brightness_step <= 200 && s->show_seconds <= 1 &&
           str_ok(s->tz_name, sizeof(s->tz_name)) && str_ok(s->tz_posix, sizeof(s->tz_posix)) &&
           tz_parse(s->tz_posix, &(tz_rule){0});
}

bool ICACHE_FLASH_ATTR settings_migrate_v1(const settings_record_v1 *old, settings_t *s) {
    if (old->magic != SETTINGS_MAGIC_V1 ||
        old->crc != crc32(old, offsetof(settings_record_v1, crc))) {
        return false;
    }
    settings_defaults(s);
    s->night_off_hour = old->s[0];
    s->night_on_hour = old->s[1];
    s->night_wake_s = (uint16_t)(old->s[2] | old->s[3] << 8);
    s->brightness_fixed = old->s[4];
    s->brightness_step = old->s[5];
    s->show_seconds = old->s[6];
    if (!settings_valid(s)) settings_defaults(s);
    return true;
}

uint32_t ICACHE_FLASH_ATTR crc32(const void *data, uint32_t len) {
    const uint8_t *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    while (len--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1u));
    }
    return ~crc;
}

bool ICACHE_FLASH_ATTR settings_record_ok(const settings_record *r) {
    return r->magic == SETTINGS_MAGIC && r->crc == crc32(r, offsetof(settings_record, crc)) &&
           settings_valid(&r->s);
}

void ICACHE_FLASH_ATTR settings_record_seal(settings_record *r) {
    r->magic = SETTINGS_MAGIC;
    r->crc = crc32(r, offsetof(settings_record, crc));
}

#ifndef HOST_TEST
settings_t settings;
tz_rule settings_tz;
static uint32_t current_seq;
static uint32_t current_addr;   // sector holding the newest record, 0 = none

static bool ICACHE_FLASH_ATTR read_record(uint32_t addr, settings_record *r) {
    return spi_flash_read(addr, (uint32 *)r, sizeof(*r)) == SPI_FLASH_RESULT_OK &&
           settings_record_ok(r);
}

void ICACHE_FLASH_ATTR settings_load(void) {
    settings_record a, b;
    const bool ok_a = read_record(SETTINGS_SECTOR_A, &a);
    const bool ok_b = read_record(SETTINGS_SECTOR_B, &b);
    if (ok_a && (!ok_b || (int32_t)(a.seq - b.seq) > 0)) {
        settings = a.s;
        current_seq = a.seq;
        current_addr = SETTINGS_SECTOR_A;
    } else if (ok_b) {
        settings = b.s;
        current_seq = b.seq;
        current_addr = SETTINGS_SECTOR_B;
    } else {
        // No version 2 record: migrate a version 1 record, or start from the defaults.
        settings_record_v1 v1a, v1b;
        const bool v_a = spi_flash_read(SETTINGS_SECTOR_A, (uint32 *)&v1a, sizeof(v1a)) ==
                             SPI_FLASH_RESULT_OK && settings_migrate_v1(&v1a, &settings);
        const bool v_b = spi_flash_read(SETTINGS_SECTOR_B, (uint32 *)&v1b, sizeof(v1b)) ==
                             SPI_FLASH_RESULT_OK && settings_migrate_v1(&v1b, &settings);
        current_seq = 0;
        current_addr = 0;
        if (v_a && (!v_b || (int32_t)(v1a.seq - v1b.seq) > 0)) {
            settings_migrate_v1(&v1a, &settings);
            current_seq = v1a.seq;
            current_addr = SETTINGS_SECTOR_A;
        } else if (v_b) {
            settings_migrate_v1(&v1b, &settings);
            current_seq = v1b.seq;
            current_addr = SETTINGS_SECTOR_B;
        } else {
            settings_defaults(&settings);
        }
    }
    tz_parse(settings.tz_posix, &settings_tz);   // valid: checked by settings_valid()
}

bool ICACHE_FLASH_ATTR settings_save(void) {
    if (!settings_valid(&settings)) return false;
    tz_parse(settings.tz_posix, &settings_tz);   // applies even if the flash write fails
    settings_record r;
    os_memset(&r, 0, sizeof(r));
    r.seq = current_seq + 1;
    r.s = settings;
    settings_record_seal(&r);
    const uint32_t addr = current_addr == SETTINGS_SECTOR_A ? SETTINGS_SECTOR_B : SETTINGS_SECTOR_A;
    if (spi_flash_erase_sector((uint16)(addr / 4096)) != SPI_FLASH_RESULT_OK ||
        spi_flash_write(addr, (uint32 *)&r, sizeof(r)) != SPI_FLASH_RESULT_OK) {
        return false;
    }
    settings_record check;
    if (!read_record(addr, &check) || check.seq != r.seq) return false;
    current_seq = r.seq;
    current_addr = addr;
    return true;
}
#endif
