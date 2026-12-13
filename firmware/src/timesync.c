#include "timesync.h"
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"
#include "espconn.h"

#include "net.h"
#include "ntp.h"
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

static bool synced;
static uint64_t sync_mono_us, sync_utc_us;   // the last answer: UTC at that monotonic time

uint64_t ICACHE_FLASH_ATTR mono_us(void) {
    static uint64_t last;
    last = mono_extend(last, system_get_time());
    return last;
}

uint32_t ICACHE_FLASH_ATTR uptime_s(void) { return (uint32_t)(mono_us() / 1000000u); }

bool ICACHE_FLASH_ATTR timesync_utc_us(uint64_t *utc) {
    if (!synced) return false;
    *utc = sync_utc_us + (mono_us() - sync_mono_us);
    return true;
}

uint32_t ICACHE_FLASH_ATTR timesync_age_s(void) {
    return (uint32_t)((mono_us() - sync_mono_us) / 1000000u);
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

    if (synced) {
        const int64_t step = (int64_t)(utc - (sync_utc_us + (now - sync_mono_us)));
        const bool big = step > 1000000000 || step < -1000000000;
        os_printf("sntp: answer after %u us, clock corrected by %d %s after %u s\n", rtt,
                  (int)(big ? step / 1000000 : step), big ? "s" : "us", timesync_age_s());
    } else {
        os_printf("sntp: first answer from " IPSTR " after %u us\n", IP2STR(&server_ip), rtt);
    }
    sync_utc_us = utc;
    sync_mono_us = now;
    synced = true;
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
