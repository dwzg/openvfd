// Epson RX-8025T real-time clock (I2C 0x32, CR1220 backup). Holds UTC.
//
// Registers 0x00..0x06: seconds, minutes, hours (24 h), weekday (one-hot, bit 0 = Sunday), day,
// month, year (00..99 = 2000..2099), all BCD. 0x0E flags: VLF (bit 1) = oscillation stopped or
// backup voltage lost, time invalid. 0x0F control: CSEL (bits 7:6) temperature compensation
// interval, RESET (bit 0).
// Registers 0x07..0x0A (RAM and the unused alarm) hold the UTC second of the last NTP sync, big
// endian, so its age is known after a power cut.
#pragma once
#ifdef HOST_TEST
#include <stdbool.h>
#else
#include "c_types.h"
#endif
#include <stdint.h>

#define RTC_TIME_REGS 7

// Pure conversions (host-tested). decode returns false for out-of-range or non-BCD values.
bool rtc_decode(const uint8_t regs[RTC_TIME_REGS], uint32_t *utc);
void rtc_encode(uint32_t utc, uint8_t regs[RTC_TIME_REGS]);

#ifndef HOST_TEST
typedef enum { RTC_OK, RTC_NO_ANSWER, RTC_INVALID } rtc_status;

void rtc_init(void);
// RTC_INVALID: VLF set or registers out of range. last_sync: as written, not checked.
rtc_status rtc_read(uint32_t *utc, uint32_t *last_sync);
bool rtc_write(uint32_t utc);         // after an NTP sync; also stores last_sync, clears VLF
#endif
