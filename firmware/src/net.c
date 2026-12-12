#include "net.h"
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"
#include "sntp.h"

#include "secrets.h"

#ifndef NTP_SERVER
#define NTP_SERVER "pool.ntp.org"
#endif

static bool has_ip;
static bool sntp_started;
static char ntp_server[] = NTP_SERVER;   // the SDK keeps the pointer, so it must be static

static void ICACHE_FLASH_ATTR start_sntp(void) {
    if (sntp_started) return;
    sntp_setservername(0, ntp_server);
    sntp_set_timezone(0);                 // UTC; local time is computed in tz.c
    sntp_init();
    sntp_started = true;
    os_printf("sntp: started, server %s\n", ntp_server);
}

static void ICACHE_FLASH_ATTR on_wifi_event(System_Event_t *e) {
    switch (e->event) {
        case EVENT_STAMODE_CONNECTED:
            os_printf("wifi: associated, channel %u\n", e->event_info.connected.channel);
            break;
        case EVENT_STAMODE_DISCONNECTED:
            has_ip = false;
            os_printf("wifi: disconnected, reason %u\n", e->event_info.disconnected.reason);
            break;
        case EVENT_STAMODE_AUTHMODE_CHANGE:
            os_printf("wifi: auth mode changed %u -> %u\n", e->event_info.auth_change.old_mode,
                      e->event_info.auth_change.new_mode);
            break;
        case EVENT_STAMODE_GOT_IP:
            has_ip = true;
            os_printf("wifi: ip " IPSTR ", gateway " IPSTR "\n", IP2STR(&e->event_info.got_ip.ip),
                      IP2STR(&e->event_info.got_ip.gw));
            start_sntp();
            break;
        default:
            break;
    }
}

void ICACHE_FLASH_ATTR net_init(void) {
    wifi_set_opmode_current(STATION_MODE);
    wifi_station_set_hostname("openvfd");

    struct station_config cfg;
    os_memset(&cfg, 0, sizeof(cfg));
    os_strncpy((char *)cfg.ssid, WIFI_SSID, sizeof(cfg.ssid));
    os_strncpy((char *)cfg.password, WIFI_PASSWORD, sizeof(cfg.password));
    cfg.threshold.authmode = AUTH_WPA2_PSK;   // refuse anything weaker than WPA2
    cfg.open_and_wep_mode_disable = true;
    wifi_station_set_config_current(&cfg);   // _current: not written to the flash config sector

    wifi_station_set_reconnect_policy(true);
    wifi_set_event_handler_cb(on_wifi_event);
}

bool ICACHE_FLASH_ATTR net_has_ip(void) { return has_ip; }

uint32_t ICACHE_FLASH_ATTR net_utc(void) {
    if (!sntp_started) return 0;
    // Until the first answer the SDK prints "please start sntp first !" on every call; mute it.
    const uint8 print = system_get_os_print();
    system_set_os_print(0);
    const uint32_t t = sntp_get_current_timestamp();
    system_set_os_print(print);
    return t;
}
