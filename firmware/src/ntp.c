#include "ntp.h"

#ifdef HOST_TEST
#define ICACHE_FLASH_ATTR
#endif

#define NTP_TO_UNIX      2208988800u   // seconds from 1900 to 1970

#define LI_UNSYNC        3             // leap indicator: clock not synchronized
#define MODE_CLIENT      3
#define MODE_SERVER      4

#define OFS_STRATUM      1
#define OFS_POLL         2
#define OFS_PRECISION    3
#define OFS_ROOT_DELAY   4
#define OFS_ROOT_DISP    8
#define OFS_REFID        12
#define OFS_REFERENCE    16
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
    out[0] = 4 << 3 | MODE_CLIENT;   // version 4
    for (int i = 0; i < NTP_COOKIE_LEN; i++) out[OFS_TRANSMIT + i] = cookie[i];
}

static uint32_t ICACHE_FLASH_ATTR short_to_us(const uint8_t *p) {   // 16.16 seconds
    const uint64_t us = ((uint64_t)be32(p) * 1000000u) >> 16;
    return us > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)us;
}

bool ICACHE_FLASH_ATTR ntp_parse(const uint8_t *p, uint32_t len,
                                 const uint8_t cookie[NTP_COOKIE_LEN], uint64_t sent_us,
                                 uint64_t recv_us, ntp_answer *a) {
    if (len < NTP_PACKET_LEN || recv_us < sent_us) return false;
    if ((p[0] & 7) != MODE_SERVER) return false;
    if (p[0] >> 6 == LI_UNSYNC) return false;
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
    a->rtt_us = (uint32_t)rtt;
    a->utc_us = tx + rtt / 2;
    a->stratum = p[OFS_STRATUM];
    a->root_delay_us = short_to_us(p + OFS_ROOT_DELAY);
    a->root_disp_us = short_to_us(p + OFS_ROOT_DISP);
    return true;
}

// ---- server ----

static void ICACHE_FLASH_ATTR put32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (24 - 8 * i));
}

static void ICACHE_FLASH_ATTR put_time(uint8_t *p, uint64_t utc_us) {
    put32(p, (uint32_t)(utc_us / 1000000u) + NTP_TO_UNIX);
    put32(p + 4, (uint32_t)((((utc_us % 1000000u) << 32) + 999999u) / 1000000u));
}

static void ICACHE_FLASH_ATTR put_short(uint8_t *p, uint64_t us) {   // rounded up
    put32(p, (uint32_t)(((us << 16) + 999999u) / 1000000u));
}

bool ICACHE_FLASH_ATTR ntp_reply(uint8_t out[NTP_PACKET_LEN], const uint8_t *req, uint32_t len,
                                 const ntp_source *s, uint64_t rx_us, uint64_t tx_us) {
    if (len < NTP_PACKET_LEN || (req[0] & 7) != MODE_CLIENT) return false;
    const uint8_t version = req[0] >> 3 & 7;
    if (version < 1 || version > 4) return false;
    for (int i = 0; i < NTP_PACKET_LEN; i++) out[i] = 0;
    out[OFS_POLL] = req[OFS_POLL];
    out[OFS_PRECISION] = (uint8_t)-9;   // 2 ms
    for (int i = 0; i < 8; i++) out[OFS_ORIGINATE + i] = req[OFS_TRANSMIT + i];

    const uint32_t now = (uint32_t)(tx_us / 1000000u);
    if (tx_us && s->last_sync >= UTC_FLOOR && s->last_sync <= now + 1) {
        const uint32_t age = now > s->last_sync ? now - s->last_sync : 0;
        uint64_t disp = (uint64_t)s->error_us + (uint64_t)age * NTP_RTC_DRIFT_PPM;
        uint64_t delay = 0;
        uint8_t stratum = NTP_HOLDOVER_STRATUM;
        if (s->upstream_known) {
            disp += s->upstream.root_disp_us;
            delay = (uint64_t)s->upstream.root_delay_us + s->upstream.rtt_us;
        } else {
            disp += NTP_MAX_RTT_US / 2;   // worst case of that sync: its round trip is not stored
        }
        const uint8_t local_clock[4] = {127, 127, 1, 1};
        const uint8_t *refid = local_clock;
        if (s->upstream_known && age < NTP_HOLDOVER_S) {
            stratum = s->upstream.stratum + 1;
            refid = s->upstream_ip;
        }
        if (disp + delay / 2 <= NTP_MAX_DISP_US && stratum <= 15) {
            out[0] = (uint8_t)(version << 3 | MODE_SERVER);
            out[OFS_STRATUM] = stratum;
            put_short(out + OFS_ROOT_DELAY, delay);
            put_short(out + OFS_ROOT_DISP, disp);
            for (int i = 0; i < 4; i++) out[OFS_REFID + i] = refid[i];
            put_time(out + OFS_REFERENCE, (uint64_t)s->last_sync * 1000000u);
            put_time(out + OFS_RECEIVE, rx_us);
            put_time(out + OFS_TRANSMIT, tx_us);
            return true;
        }
    }
    out[0] = (uint8_t)(LI_UNSYNC << 6 | version << 3 | MODE_SERVER);   // stratum 0, no times
    return true;
}
