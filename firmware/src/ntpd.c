#include "ntpd.h"
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"
#include "espconn.h"

#include "ntp.h"
#include "settings.h"
#include "timesync.h"

static struct espconn sock;
static esp_udp sock_udp;
static bool running;

static void ICACHE_FLASH_ATTR on_recv(void *arg, char *data, unsigned short len) {
    (void)arg;
    uint64_t rx = 0, tx = 0;
    const bool settled = timesync_settled();
    if (settled) timesync_now(&rx);
    remot_info *from;
    if (espconn_get_connection_info(&sock, &from, 0) != ESPCONN_OK) return;
    os_memcpy(sock_udp.remote_ip, from->remote_ip, 4);
    sock_udp.remote_port = from->remote_port;

    sync_info info;
    timesync_info(&info);
    uint8_t packet[NTP_PACKET_LEN];
    if (settled) timesync_now(&tx);
    if (ntp_reply(packet, (const uint8_t *)data, len, &info.source, rx, tx)) {
        espconn_sendto(&sock, packet, sizeof(packet));
    }
}

void ICACHE_FLASH_ATTR ntpd_apply(void) {
    if (settings.ntp_server == running) return;
    if (running) {
        espconn_delete(&sock);
        running = false;
    } else {
        os_memset(&sock, 0, sizeof(sock));
        sock.type = ESPCONN_UDP;
        sock.proto.udp = &sock_udp;
        sock_udp.local_port = NTP_PORT;
        espconn_regist_recvcb(&sock, on_recv);
        running = espconn_create(&sock) == ESPCONN_OK;
    }
    os_printf("ntpd: %s\n", running ? "listening on port 123"
                                    : settings.ntp_server ? "no socket" : "stopped");
}
