// Runtime settings, changed on the configuration page or with the keys, kept in flash.
//
// Storage: two sectors used alternately (A/B). Each save writes the sector not holding the
// newest record, with a higher sequence number and a CRC-32; loading takes the valid record
// with the highest sequence. A power cut during a save leaves the previous record intact.
#pragma once
#ifdef HOST_TEST
#include <stdbool.h>
#else
#include "c_types.h"
#endif
#include <stdint.h>

#include "tz.h"
#include "tz_zones_api.h"

#define SETTINGS_SECTOR_A 0xF9000u
#define SETTINGS_SECTOR_B 0xFA000u

#define BRIGHTNESS_AUTO 0xFF   // brightness_fixed: 0..7 = fixed level, BRIGHTNESS_AUTO = sensor

typedef struct {
    uint8_t night_off_hour;    // 0..23; equal to night_on_hour: no night
    uint8_t night_on_hour;     // 0..23
    uint16_t night_wake_s;     // 5..600
    uint8_t brightness_fixed;  // 0..7 or BRIGHTNESS_AUTO
    uint8_t brightness_step;   // 10..200: ADC counts per level in auto mode (stock 50)
    uint8_t show_seconds;      // 0 / 1
    uint8_t reserved;
    char tz_name[TZ_NAME_MAX];     // zone from the list (tz_zones.h) or "custom"
    char tz_posix[TZ_POSIX_MAX];   // POSIX TZ rule, see tz.h
} settings_t;

// Stored record (100 bytes, a multiple of 4 for spi_flash_write).
typedef struct {
    uint32_t magic;            // SETTINGS_MAGIC
    uint32_t seq;
    settings_t s;
    uint32_t crc;              // CRC-32 over all bytes before it
} settings_record;

#define SETTINGS_MAGIC 0x3246564Fu   // "OVF2"; version 1 ("OVFS", no time zone) is migrated

void settings_defaults(settings_t *s);            // values from config.h
bool settings_valid(const settings_t *s);
uint32_t crc32(const void *data, uint32_t len);   // IEEE 802.3, as zlib.crc32
bool settings_record_ok(const settings_record *r);
void settings_record_seal(settings_record *r);    // sets magic and crc

// Version 1 record, read once to migrate (night, brightness and seconds settings are kept).
typedef struct {
    uint32_t magic;            // SETTINGS_MAGIC_V1
    uint32_t seq;
    uint8_t s[8];              // the first 8 bytes of settings_t
    uint8_t pad[12];
    uint32_t crc;
} settings_record_v1;
#define SETTINGS_MAGIC_V1 0x5346564Fu   // "OVFS"
bool settings_migrate_v1(const settings_record_v1 *old, settings_t *s);

#ifndef HOST_TEST
extern settings_t settings;                       // current values
extern tz_rule settings_tz;                       // parsed settings.tz_posix
void settings_load(void);
bool settings_save(void);                         // stores `settings`, updates settings_tz
#endif
