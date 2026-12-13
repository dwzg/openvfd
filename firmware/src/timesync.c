#include "timesync.h"
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"
#include "espconn.h"

#include "net.h"
#include "ntp.h"
#include "rtc.h"
#include "secrets.h"

#ifndef NTP_SERVER
#define NTP_SERVER "pool.ntp.org"
#endif

#define NTP_PORT       123
#define POLL_S         3600
#define RETRY_MIN_S    5
#define RETRY_MAX_S    300
#define DNS_TIMEOUT_S  10
#define REPLY_TIMEOUT_S 3
#define SET_LATE_US    10000   // RTC write later than this after the second: take the next one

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

static os_timer_t set_timer;
static uint64_t ntp_offset;            // UTC - mono_us(), from the last answer
static bool synced;
static uint64_t synced_us;             // mono_us() when the RTC was last set

uint64_t ICACHE_FLASH_ATTR mono_us(void) {
    static uint64_t last;
    last = mono_extend(last, system_get_time());
    return last;
}

uint32_t ICACHE_FLASH_ATTR uptime_s(void) { return (uint32_t)(mono_us() / 1000000u); }

bool ICACHE_FLASH_ATTR timesync_age_s(uint32_t *age) {
    *age = (uint32_t)((mono_us() - synced_us) / 1000000u);
    return synced;
}

static void ICACHE_FLASH_ATTR arm_set(void) {
    os_timer_arm(&set_timer, 1000 - (uint32_t)((mono_us() + ntp_offset) % 1000000u) / 1000, 0);
}

// Writing the time restarts the RTC's second, so this runs at the start of a UTC second.
static void ICACHE_FLASH_ATTR on_set_timer(void *arg) {
    (void)arg;
    const uint64_t utc = mono_us() + ntp_offset;
    const uint32_t sec = (uint32_t)(utc / 1000000u), late = (uint32_t)(utc % 1000000u);
    if (late > SET_LATE_US) {
        arm_set();
        return;
    }
    uint32_t before = 0;
    const bool had_time = rtc_read(&before) == RTC_OK;
    if (!rtc_write(sec)) {
        os_printf("rtc: write FAILED\n");
        return;
    }
    synced = true;
    synced_us = mono_us();
    if (had_time) {
        os_printf("rtc: set from ntp, was off by %d s\n", (int)(before - sec));
    } else {
        os_printf("rtc: set from ntp, had no valid time\n");
    }
}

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
    uint64_t utc;
    uint32_t rtt;
    // Not an answer to this request, or an unusable one: the timeout handles it.
    if (!ntp_parse((const uint8_t *)data, len, cookie, sent_us, now, &utc, &rtt)) return;

    os_printf("sntp: answer from " IPSTR " after %u us\n", IP2STR(&server_ip), rtt);
    ntp_offset = utc - now;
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
