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
} settings_t;

// Stored record (32 bytes, a multiple of 4 for spi_flash_write).
typedef struct {
    uint32_t magic;            // SETTINGS_MAGIC
    uint32_t seq;
    settings_t s;
    uint8_t pad[12];
    uint32_t crc;              // CRC-32 over all bytes before it
} settings_record;

#define SETTINGS_MAGIC 0x5346564Fu   // "OVFS"

void settings_defaults(settings_t *s);            // values from config.h
bool settings_valid(const settings_t *s);
uint32_t crc32(const void *data, uint32_t len);   // IEEE 802.3, as zlib.crc32
bool settings_record_ok(const settings_record *r);
void settings_record_seal(settings_record *r);    // sets magic and crc

#ifndef HOST_TEST
extern settings_t settings;                       // current values
void settings_load(void);
bool settings_save(void);                         // stores `settings`
#endif
