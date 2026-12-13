// NTP packets and time arithmetic without hardware access (host-tested); RFC 4330, RFC 5905.
#pragma once
#ifdef HOST_TEST
#include <stdbool.h>
#else
#include "c_types.h"
#endif
#include <stdint.h>

#define NTP_PORT         123
#define NTP_PACKET_LEN   48
#define NTP_COOKIE_LEN   8
#define NTP_MAX_RTT_US   1000000     // slower answers are rejected; the error is at most rtt / 2
#define UTC_FLOOR        1767225600u // 2026-01-01: anything earlier is not a valid time

// Extends a wrapping 32-bit microsecond counter to 64 bits. Needs a call at least every 35
// minutes. A counter that steps back a little keeps the last value instead of wrapping.
uint64_t mono_extend(uint64_t last, uint32_t now32);

// ---- client ----

typedef struct {
    uint64_t utc_us;         // time of receiving the answer, microseconds since 1970 (until 2106)
    uint32_t rtt_us;
    uint8_t stratum;         // of the server, 1..15
    uint32_t root_delay_us;  // from the server to its reference clock
    uint32_t root_disp_us;
} ntp_answer;

// Request with a random cookie as the transmit timestamp: the server returns it, which ties the
// answer to this request. The clock's own time is not needed for that and not disclosed.
void ntp_request(uint8_t out[NTP_PACKET_LEN], const uint8_t cookie[NTP_COOKIE_LEN]);

// sent_us/recv_us: local monotonic time of sending and receiving. False: do not use the answer.
bool ntp_parse(const uint8_t *p, uint32_t len, const uint8_t cookie[NTP_COOKIE_LEN],
               uint64_t sent_us, uint64_t recv_us, ntp_answer *a);

// ---- server ----

#define NTP_HOLDOVER_S        (3 * 3600)  // no sync for longer than this: running on the RTC
#define NTP_HOLDOVER_STRATUM  10          // clients with a better server prefer that one
#define NTP_RTC_DRIFT_PPM     10          // RX-8025T: 3.8 (0..50 degC), plus aging and voltage
#define NTP_MAX_DISP_US       16000000    // RFC 5905 MAXDISP: beyond this, not synchronized

// What the clock knows about its own time.
typedef struct {
    uint32_t last_sync;      // UTC of the last NTP sync, 0 = unknown
    bool upstream_known;     // the last sync was after the start: `upstream` is valid
    ntp_answer upstream;
    uint8_t upstream_ip[4];
    uint32_t error_us;       // of reading the RTC
} ntp_source;

// Answer to a client request. rx_us/tx_us: UTC of receiving and sending, 0 = no valid time (the
// answer then says "not synchronized"). False: not a client request, do not answer.
bool ntp_reply(uint8_t out[NTP_PACKET_LEN], const uint8_t *req, uint32_t len, const ntp_source *s,
               uint64_t rx_us, uint64_t tx_us);
