// SNTP packets and time arithmetic without hardware access (host-tested); RFC 4330.
#pragma once
#ifdef HOST_TEST
#include <stdbool.h>
#else
#include "c_types.h"
#endif
#include <stdint.h>

#define NTP_PACKET_LEN   48
#define NTP_COOKIE_LEN   8
#define NTP_MAX_RTT_US   1000000     // slower answers are rejected; the error is at most rtt / 2
#define UTC_FLOOR        1767225600u // 2026-01-01: anything earlier is not a valid time

// Extends a wrapping 32-bit microsecond counter to 64 bits. Needs a call at least every 35
// minutes. A counter that steps back a little keeps the last value instead of wrapping.
uint64_t mono_extend(uint64_t last, uint32_t now32);

// Request with a random cookie as the transmit timestamp: the server returns it, which ties the
// answer to this request. The clock's own time is not needed for that and not disclosed.
void ntp_request(uint8_t out[NTP_PACKET_LEN], const uint8_t cookie[NTP_COOKIE_LEN]);

// Evaluates an answer. sent_us/recv_us: local monotonic time of sending and receiving.
// On success *utc_us is the time at recv_us in microseconds since 1970 UTC (valid until 2106).
bool ntp_parse(const uint8_t *p, uint32_t len, const uint8_t cookie[NTP_COOKIE_LEN],
               uint64_t sent_us, uint64_t recv_us, uint64_t *utc_us, uint32_t *rtt_us);
