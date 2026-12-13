#include "rtc.h"
#include "tz.h"

#ifdef HOST_TEST
#define ICACHE_FLASH_ATTR
#else
#include "board.h"
#include "i2c.h"
#include "osapi.h"
#endif

#define REG_SYNC    0x07
#define REG_FLAG    0x0E
#define FLAG_VLF    (1u << 1)

static bool bcd_ok(uint8_t v, uint8_t max) {
    return (v & 0x0F) <= 9 && (v >> 4) <= 9 && (v >> 4) * 10 + (v & 0x0F) <= max;
}
static uint8_t from_bcd(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0F)); }
static uint8_t to_bcd(uint8_t v) { return (uint8_t)((v / 10) << 4 | v % 10); }

static const uint8_t DAYS_IN_MONTH[12] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

bool ICACHE_FLASH_ATTR rtc_decode(const uint8_t r[RTC_TIME_REGS], uint32_t *utc) {
    if (!bcd_ok(r[0] & 0x7F, 59) || !bcd_ok(r[1] & 0x7F, 59) || !bcd_ok(r[2] & 0x3F, 23) ||
        !bcd_ok(r[4] & 0x3F, 31) || !bcd_ok(r[5] & 0x1F, 12) || !bcd_ok(r[6], 99)) {
        return false;
    }
    const int year = 2000 + from_bcd(r[6]);
    const int month = from_bcd(r[5] & 0x1F);
    const int day = from_bcd(r[4] & 0x3F);
    if (month < 1 || day < 1 || day > DAYS_IN_MONTH[month - 1]) return false;
    if (month == 2 && day == 29 && (year % 4 != 0)) return false;   // 2000..2099: %4 is exact
    const int32_t days = tz_days_from_civil(year, month, day);
    *utc = (uint32_t)days * 86400u + from_bcd(r[2] & 0x3F) * 3600u + from_bcd(r[1] & 0x7F) * 60u +
           from_bcd(r[0] & 0x7F);
    return true;
}

void ICACHE_FLASH_ATTR rtc_encode(uint32_t utc, uint8_t r[RTC_TIME_REGS]) {
    const int32_t days = (int32_t)(utc / 86400);
    const uint32_t secs = utc % 86400;
    int y, m, d;
    tz_civil_from_days(days, &y, &m, &d);
    r[0] = to_bcd((uint8_t)(secs % 60));
    r[1] = to_bcd((uint8_t)(secs / 60 % 60));
    r[2] = to_bcd((uint8_t)(secs / 3600));
    r[3] = (uint8_t)(1u << ((days + 4) % 7));   // 1970-01-01 was a Thursday; bit 0 = Sunday
    r[4] = to_bcd((uint8_t)d);
    r[5] = to_bcd((uint8_t)m);
    r[6] = to_bcd((uint8_t)(y % 100));
}

#ifndef HOST_TEST
void ICACHE_FLASH_ATTR rtc_init(void) { i2c_init(); }

rtc_status ICACHE_FLASH_ATTR rtc_read(uint32_t *utc, uint32_t *last_sync) {
    uint8_t r[16];   // 0x00..0x0F in one transfer: time and flags are consistent
    if (!i2c_read_reg(RTC_ADDR, 0x00, r, sizeof(r))) return RTC_NO_ANSWER;
    if (r[REG_FLAG] & FLAG_VLF) return RTC_INVALID;
    const uint8_t *s = r + REG_SYNC;
    *last_sync = (uint32_t)s[0] << 24 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 8 | s[3];
    return rtc_decode(r, utc) ? RTC_OK : RTC_INVALID;
}

bool ICACHE_FLASH_ATTR rtc_write(uint32_t utc) {
    uint8_t r[RTC_TIME_REGS + 4];
    rtc_encode(utc, r);
    for (int i = 0; i < 4; i++) r[REG_SYNC + i] = (uint8_t)(utc >> (24 - 8 * i));
    // Extension 0x0D: TEST must be 0; keep the other bits. Flags 0x0E: clear VLF and all
    // event flags. Control 0x0F: CSEL = 01 (2 s compensation, the default), no interrupts, so
    // the alarm registers are plain memory.
    uint8_t ext;
    if (!i2c_read_reg(RTC_ADDR, 0x0D, &ext, 1)) return false;
    const uint8_t ctrl_regs[3] = {(uint8_t)(ext & 0x7F), 0x00, 0x40};
    return i2c_write_reg(RTC_ADDR, 0x00, r, sizeof(r)) &&
           i2c_write_reg(RTC_ADDR, 0x0D, ctrl_regs, sizeof(ctrl_regs));
}
#endif
