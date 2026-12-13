#include "timesync.h"
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"
#include "espconn.h"

#include "net.h"
#include "ntp.h"
#include "rtc.h"
#include "rtc_clock.h"
#include "secrets.h"

#ifndef NTP_SERVER
#define NTP_SERVER "pool.ntp.org"
#endif

#define POLL_S         3600
#define RETRY_MIN_S    5
#define RETRY_MAX_S    300
#define DNS_TIMEOUT_S  10
#define REPLY_TIMEOUT_S 3

typedef enum { ST_WAIT, ST_DNS, ST_REPLY } sync_state;

static struct espconn sock;
static esp_udp sock_udp;
static bool sock_ready;
static ip_addr_t server_ip;
static os_timer_t timer;               // next request, or timeout of the current one
static sync_state state;
static bool due = true;                // a request is due but WiFi is down
static uint32_t retry_s = RETRY_MIN_S;

static uint8_t cookie[NTP_COOKIE_LEN];
static uint64_t sent_us;

#define SETTLED_US     100000   // reading error below this: the RTC's second boundary is known
#define SET_LATE_US    10000    // RTC write later than this after the second: take the next one

static rtc_clock rtc;
static os_timer_t read_timer, set_timer;
static int64_t ntp_offset;             // UTC - mono_us() from the answer being written to the RTC
static ntp_answer answer;
static sync_info info;

uint64_t ICACHE_FLASH_ATTR mono_us(void) {
    static uint64_t last;
    last = mono_extend(last, system_get_time());
    return last;
}

uint32_t ICACHE_FLASH_ATTR uptime_s(void) { return (uint32_t)(mono_us() / 1000000u); }

// ---- RTC ----

bool ICACHE_FLASH_ATTR timesync_now(uint64_t *utc_us) {
    if (!rtc.valid) return false;
    *utc_us = rtc_clock_utc_us(&rtc, mono_us());
    return true;
}

bool ICACHE_FLASH_ATTR timesync_settled(void) {
    return rtc.valid && rtc_clock_error_us(&rtc, mono_us()) < SETTLED_US;
}

void ICACHE_FLASH_ATTR timesync_info(sync_info *out) {
    *out = info;
    out->source.error_us = rtc.valid ? rtc_clock_error_us(&rtc, mono_us()) : 0xFFFFFFFFu;
}

static rtc_status ICACHE_FLASH_ATTR read_rtc(void) {
    uint32_t utc, last_sync;
    const uint64_t t0 = mono_us();
    const rtc_status st = rtc_read(&utc, &last_sync);
    if (st != RTC_OK) return st;
    if (utc < UTC_FLOOR) return RTC_INVALID;
    const bool first = !rtc.valid;
    rtc_clock_read(&rtc, t0, mono_us(), utc);
    if (first && last_sync >= UTC_FLOOR && last_sync <= utc) info.source.last_sync = last_sync;
    return RTC_OK;
}

// Once a second, as close to the RTC's second boundary as known: most informative there.
static void ICACHE_FLASH_ATTR on_read_timer(void *arg) {
    (void)arg;
    read_rtc();
    uint64_t now;
    uint32_t ms = 1000;
    if (timesync_now(&now)) {
        ms = 1000 - (uint32_t)(now % 1000000u) / 1000;
        if (ms < 100) ms += 1000;   // fired a little early: this boundary is done
    }
    os_timer_arm(&read_timer, ms, 0);
}

void ICACHE_FLASH_ATTR timesync_init(void) {
    const rtc_status st = read_rtc();
    uint64_t now;
    if (timesync_now(&now)) {
        os_printf("rtc: %u s since 1970 UTC, last sync at %u\n", (uint32_t)(now / 1000000u),
                  info.source.last_sync);
    } else {
        os_printf("rtc: %s\n", st == RTC_NO_ANSWER ? "no answer" : "time invalid");
    }
    os_timer_disarm(&read_timer);
    os_timer_setfn(&read_timer, on_read_timer, NULL);
    os_timer_arm(&read_timer, 1000, 0);
}

void ICACHE_FLASH_ATTR timesync_tick(void) {
    if (rtc.valid && !timesync_settled()) read_rtc();   // after the start: find the boundary
}

static void ICACHE_FLASH_ATTR arm_set(void) {
    const uint64_t utc = (uint64_t)((int64_t)mono_us() + ntp_offset);
    os_timer_arm(&set_timer, 1000 - (uint32_t)(utc % 1000000u) / 1000, 0);
}

// Writing the time restarts the RTC's second, so this runs at the start of a UTC second.
static void ICACHE_FLASH_ATTR on_set_timer(void *arg) {
    (void)arg;
    uint64_t t0 = mono_us();
    const uint64_t utc = (uint64_t)((int64_t)t0 + ntp_offset);
    const uint32_t sec = (uint32_t)(utc / 1000000u), late = (uint32_t)(utc % 1000000u);
    if (late > SET_LATE_US) {
        arm_set();
        return;
    }
    uint64_t before;
    info.corrected = timesync_settled() && timesync_now(&before);
    if (info.corrected) {
        const int64_t d = (int64_t)(utc - before);
        info.correction_us = d > 0x7FFFFFFF ? 0x7FFFFFFF : d < -0x7FFFFFFF ? -0x7FFFFFFF : (int32_t)d;
    }
    const bool ok = rtc_write(sec);
    uint64_t t1 = mono_us();
    if (!ok) t0 = t1 = (uint64_t)((int64_t)t0 - (int64_t)late);   // without RTC: as from NTP
    rtc_clock_set(&rtc, t0, t1, sec);

    info.source.last_sync = sec;
    info.source.upstream_known = true;
    info.source.upstream = answer;
    os_memcpy(info.source.upstream_ip, &server_ip.addr, 4);
    os_printf("rtc: set from ntp, round trip %u us, write %s %u us late, corrected by %d us%s\n",
              answer.rtt_us, ok ? "ok" : "FAILED", late, info.corrected ? info.correction_us : 0,
              info.corrected ? "" : " (no time before)");
}

// ---- NTP client ----

static void ICACHE_FLASH_ATTR on_timer(void *arg);

static void ICACHE_FLASH_ATTR arm(uint32_t seconds) {
    os_timer_disarm(&timer);
    os_timer_setfn(&timer, on_timer, NULL);
    os_timer_arm(&timer, seconds * 1000, 0);
}

static void ICACHE_FLASH_ATTR failed(const char *why) {
    os_printf("sntp: %s, next try in %u s\n", why, retry_s);
    state = ST_WAIT;
    arm(retry_s);
    retry_s = retry_s * 2 < RETRY_MAX_S ? retry_s * 2 : RETRY_MAX_S;
}

static void ICACHE_FLASH_ATTR send_request(void) {
    uint8_t packet[NTP_PACKET_LEN];
    os_get_random(cookie, sizeof(cookie));
    ntp_request(packet, cookie);
    os_memcpy(sock_udp.remote_ip, &server_ip.addr, 4);
    sock_udp.remote_port = NTP_PORT;
    state = ST_REPLY;
    arm(REPLY_TIMEOUT_S);
    sent_us = mono_us();
    if (espconn_sendto(&sock, packet, sizeof(packet)) != ESPCONN_OK) failed("sending failed");
}

static void ICACHE_FLASH_ATTR on_dns(const char *name, ip_addr_t *ip, void *arg) {
    (void)name;
    (void)arg;
    if (state != ST_DNS) return;   // late: that request already timed out
    if (!ip) {
        failed("server name not found");
        return;
    }
    server_ip = *ip;
    send_request();
}

static void ICACHE_FLASH_ATTR on_recv(void *arg, char *data, unsigned short len) {
    (void)arg;
    const uint64_t now = mono_us();
    if (state != ST_REPLY) return;
    // Not an answer to this request, or an unusable one: the timeout handles it.
    if (!ntp_parse((const uint8_t *)data, len, cookie, sent_us, now, &answer)) return;
    ntp_offset = (int64_t)(answer.utc_us - now);
    os_timer_disarm(&set_timer);
    os_timer_setfn(&set_timer, on_set_timer, NULL);
    arm_set();
    state = ST_WAIT;
    retry_s = RETRY_MIN_S;
    arm(POLL_S);
}

static void ICACHE_FLASH_ATTR request(void) {
    if (!net_has_ip()) {
        due = true;   // timesync_online() continues
        return;
    }
    due = false;
    if (!sock_ready) {
        sock.type = ESPCONN_UDP;
        sock.proto.udp = &sock_udp;
        sock_udp.local_port = espconn_port();
        espconn_regist_recvcb(&sock, on_recv);
        if (espconn_create(&sock) != ESPCONN_OK) {
            failed("no socket");
            return;
        }
        sock_ready = true;
    }
    state = ST_DNS;
    arm(DNS_TIMEOUT_S);
    const err_t err = espconn_gethostbyname(&sock, NTP_SERVER, &server_ip, on_dns);
    if (err == ESPCONN_OK) {
        send_request();            // an IP address, or cached
    } else if (err != ESPCONN_INPROGRESS) {
        failed("name lookup failed");
    }
}

static void ICACHE_FLASH_ATTR on_timer(void *arg) {
    (void)arg;
    if (state == ST_WAIT) {
        request();
    } else {
        failed(state == ST_DNS ? "name lookup timed out" : "no usable answer");
    }
}

void ICACHE_FLASH_ATTR timesync_online(void) {
    if (!due) return;              // running, or the next request is scheduled
    retry_s = RETRY_MIN_S;
    request();
}
