#include "ntp.h"

#ifdef HOST_TEST
#define ICACHE_FLASH_ATTR
#endif

#define NTP_TO_UNIX      2208988800u   // seconds from 1900 to 1970

#define OFS_STRATUM      1
#define OFS_ORIGINATE    24
#define OFS_RECEIVE      32
#define OFS_TRANSMIT     40

uint64_t ICACHE_FLASH_ATTR mono_extend(uint64_t last, uint32_t now32) {
    const int32_t delta = (int32_t)(now32 - (uint32_t)last);
    return delta > 0 ? last + (uint32_t)delta : last;
}

static uint32_t ICACHE_FLASH_ATTR be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// NTP timestamp to microseconds since 1970. The 32-bit subtraction also covers NTP era 1, which
// starts in February 2036.
static uint64_t ICACHE_FLASH_ATTR unix_us(const uint8_t *p) {
    const uint32_t sec = be32(p) - NTP_TO_UNIX;
    return (uint64_t)sec * 1000000u + (((uint64_t)be32(p + 4) * 1000000u) >> 32);
}

void ICACHE_FLASH_ATTR ntp_request(uint8_t out[NTP_PACKET_LEN],
                                   const uint8_t cookie[NTP_COOKIE_LEN]) {
    for (int i = 0; i < NTP_PACKET_LEN; i++) out[i] = 0;
    out[0] = 4 << 3 | 3;   // version 4, mode 3 (client)
    for (int i = 0; i < NTP_COOKIE_LEN; i++) out[OFS_TRANSMIT + i] = cookie[i];
}

bool ICACHE_FLASH_ATTR ntp_parse(const uint8_t *p, uint32_t len,
                                 const uint8_t cookie[NTP_COOKIE_LEN], uint64_t sent_us,
                                 uint64_t recv_us, uint64_t *utc_us, uint32_t *rtt_us) {
    if (len < NTP_PACKET_LEN || recv_us < sent_us) return false;
    if ((p[0] & 7) != 4) return false;                               // not a server answer
    if (p[0] >> 6 == 3) return false;                                // server not synchronized
    if (p[OFS_STRATUM] < 1 || p[OFS_STRATUM] > 15) return false;     // 0: kiss of death
    for (int i = 0; i < NTP_COOKIE_LEN; i++) {
        if (p[OFS_ORIGINATE + i] != cookie[i]) return false;
    }
    // All zero = not set. Without this check it would read as the start of era 1, 2036.
    if (be32(p + OFS_TRANSMIT) == 0 && be32(p + OFS_TRANSMIT + 4) == 0) return false;
    const uint64_t rx = unix_us(p + OFS_RECEIVE), tx = unix_us(p + OFS_TRANSMIT);
    if (tx < (uint64_t)UTC_FLOOR * 1000000u || tx < rx) return false;

    // Network time = time until the answer, minus what the server spent on it. Half of it is
    // taken as the way back.
    const uint64_t total = recv_us - sent_us, server = tx - rx;
    const uint64_t rtt = total > server ? total - server : 0;
    if (rtt > NTP_MAX_RTT_US) return false;
    *rtt_us = (uint32_t)rtt;
    *utc_us = tx + rtt / 2;
    return true;
}
