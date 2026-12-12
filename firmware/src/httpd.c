#include "httpd.h"
#include "ets_sys.h"
#include "osapi.h"
#include "mem.h"
#include "user_interface.h"
#include "espconn.h"
#include "upgrade.h"

#include "app.h"
#include "config.h"
#include "http_util.h"
#include "settings.h"
#include "tz.h"

#define HTTP_PORT     80
#define RX_MAX        1536   // request incl. body; the settings form is ~150 bytes
#define TX_MAX        4096
#define CHUNK         1400
#define IDLE_TIMEOUT  10     // seconds

static struct espconn listener;
static esp_tcp listener_tcp;
static struct espconn *client;
static char *rx, *tx;
static uint32_t rx_len, tx_len, tx_off;
static bool responding;
static os_timer_t close_timer;
static char token[17];   // per boot, hex

static void ICACHE_FLASH_ATTR release(void) {
    if (rx) os_free(rx);
    if (tx) os_free(tx);
    rx = tx = NULL;
    rx_len = tx_len = tx_off = 0;
    responding = false;
}

static void ICACHE_FLASH_ATTR close_client(void *arg) {
    (void)arg;
    if (client) espconn_disconnect(client);
}

static void ICACHE_FLASH_ATTR send_next(void) {
    if (!client || !tx) return;
    if (tx_off >= tx_len) {   // done; espconn_disconnect is not allowed inside callbacks
        os_timer_disarm(&close_timer);
        os_timer_setfn(&close_timer, close_client, NULL);
        os_timer_arm(&close_timer, 10, 0);
        return;
    }
    const uint32_t n = tx_len - tx_off < CHUNK ? tx_len - tx_off : CHUNK;
    espconn_send(client, (uint8 *)tx + tx_off, (uint16)n);
    tx_off += n;
}

// Status line and headers; the body follows at tx + tx_len.
static void ICACHE_FLASH_ATTR begin(const char *status, const char *extra_headers) {
    tx_len = os_sprintf(tx,
                        "HTTP/1.1 %s\r\nContent-Type: text/html; charset=utf-8\r\n"
                        "Cache-Control: no-store\r\nConnection: close\r\n%s\r\n",
                        status, extra_headers);
}

static void ICACHE_FLASH_ATTR simple(const char *status, const char *extra, const char *msg) {
    begin(status, extra);
    tx_len += os_sprintf(tx + tx_len, "%s\n", msg);
}

static const char STYLE[] =
    "<style>:root{color-scheme:light dark;--a:#5B7FA5;--b:#A0C4E2}"
    "body{font:15px system-ui,sans-serif;max-width:34em;margin:2em auto;padding:0 1em}"
    "h1{font-size:1.4em;border-bottom:2px solid var(--a);padding-bottom:.3em}"
    "h2{font-size:1.1em;color:var(--a);margin-top:1.6em}"
    "table{border-collapse:collapse;width:100%}td{padding:.25em 0}td:first-child{width:55%}"
    "input,select{font:inherit;width:6em}input[type=checkbox]{width:auto}"
    "button{font:inherit;background:var(--a);color:#fff;border:0;padding:.45em 1.4em;"
    "border-radius:4px;margin-top:1em}small{opacity:.7}"
    "@media(prefers-color-scheme:dark){h2{color:var(--b)}}</style>";

static void ICACHE_FLASH_ATTR page(bool saved) {
    app_status st;
    app_get_status(&st);
    char when[40] = "no valid time";
    if (st.utc) {
        local_time lt;
        tz_eu_local(st.utc, TZ_STD_OFFSET_S, &lt);
        os_sprintf(when, "%04d-%02d-%02d %02d:%02d:%02d %s", lt.year, lt.month, lt.day, lt.hour,
                   lt.minute, lt.second, lt.dst ? "CEST" : "CET");
    }
    const char *tube = !st.tube_on ? (st.night ? "off (night)" : "off")
                                   : (st.waking ? "on (key, night)" : "on");
    const settings_t *s = &settings;

    begin("200 OK", "");
    char *p = tx + tx_len;
    p += os_sprintf(p,
                    "<!doctype html><html lang=en><meta name=viewport "
                    "content='width=device-width,initial-scale=1'><title>openVFD</title>%s"
                    "<h1>openVFD</h1>%s<h2>Status</h2><table>"
                    "<tr><td>Time<td>%s <small>(%s)</small>"
                    "<tr><td>Tube<td>%s"
                    "<tr><td>Brightness<td>level %u, light sensor %u"
                    "<tr><td>WiFi signal<td>%d dBm"
                    "<tr><td>Firmware slot<td>%u"
                    "<tr><td>Uptime<td>%u h %02u min"
                    "<tr><td>Free memory<td>%u bytes</table>",
                    STYLE, saved ? "<p><b>Saved.</b>" : "", when, st.source, tube, st.brightness,
                    st.light, wifi_station_get_rssi(),
                    system_upgrade_userbin_check() == UPGRADE_FW_BIN1 ? 1 : 2,
                    st.uptime_s / 3600, st.uptime_s / 60 % 60, system_get_free_heap_size());
    p += os_sprintf(p,
                    "<h2>Settings</h2><form method=post action=/><input type=hidden name=t "
                    "value=%s><table>"
                    "<tr><td>Night from (hour)<td><input type=number name=off min=0 max=23 "
                    "value=%u>"
                    "<tr><td>Night until (hour)<td><input type=number name=on min=0 max=23 "
                    "value=%u>"
                    "<tr><td>Key1 at night shows the time for (s)<td><input type=number name=wake "
                    "min=5 max=600 value=%u>"
                    "<tr><td>Seconds hand<td><input type=checkbox name=sec value=1%s>",
                    token, s->night_off_hour, s->night_on_hour, s->night_wake_s,
                    s->show_seconds ? " checked" : "");
    p += os_sprintf(p, "<tr><td>Brightness<td><select name=br><option value=8%s>auto</option>",
                    s->brightness_fixed == BRIGHTNESS_AUTO ? " selected" : "");
    for (uint32_t i = 0; i <= 7; i++) {
        p += os_sprintf(p, "<option value=%u%s>%u</option>", i,
                        s->brightness_fixed == i ? " selected" : "", i);
    }
    p += os_sprintf(p,
                    "</select><tr><td>Auto: sensor counts per level <small>(stock 50; lower ="
                    " brighter)</small><td><input type=number name=step min=10 max=200 value=%u>"
                    "</table><p><small>Same hour in both fields: no night.</small>"
                    "<button>Save</button></form>",
                    s->brightness_step);
    tx_len = (uint32_t)(p - tx);
}

static void ICACHE_FLASH_ATTR handle_post(const char *body, uint32_t len) {
    char t[sizeof(token)];
    if (!http_form_str(body, len, "t", t, sizeof(t)) || os_strcmp(t, token) != 0) {
        simple("403 Forbidden", "", "The form has expired (the clock restarted). Reload the page.");
        return;
    }
    settings_t n = settings;
    int32_t off, on, wake, br, step;
    if (!http_form_int(body, len, "off", 0, 23, &off) || !http_form_int(body, len, "on", 0, 23, &on) ||
        !http_form_int(body, len, "wake", 5, 600, &wake) || !http_form_int(body, len, "br", 0, 8, &br) ||
        !http_form_int(body, len, "step", 10, 200, &step)) {
        simple("400 Bad Request", "", "Invalid value. Go back and check the fields.");
        return;
    }
    char sec[2];
    n.night_off_hour = (uint8_t)off;
    n.night_on_hour = (uint8_t)on;
    n.night_wake_s = (uint16_t)wake;
    n.brightness_fixed = br == 8 ? BRIGHTNESS_AUTO : (uint8_t)br;
    n.brightness_step = (uint8_t)step;
    n.show_seconds = http_form_str(body, len, "sec", sec, sizeof(sec)) ? 1 : 0;
    settings = n;
    const bool ok = settings_save();
    app_settings_changed();
    char bright[10] = "auto";
    if (n.brightness_fixed != BRIGHTNESS_AUTO) os_sprintf(bright, "fixed %u", n.brightness_fixed);
    os_printf("httpd: settings %s: night %02u-%02u, wake %u s, brightness %s, step %u, seconds %u\n",
              ok ? "saved" : "applied, SAVE FAILED", n.night_off_hour, n.night_on_hour,
              n.night_wake_s, bright, n.brightness_step, n.show_seconds);
    if (ok) {
        simple("303 See Other", "Location: /?saved\r\n", "Saved.");
    } else {
        simple("500 Internal Server Error", "", "Applied, but saving to flash failed.");
    }
}

static void ICACHE_FLASH_ATTR handle_request(uint32_t hdr_len) {
    tx = os_malloc(TX_MAX);
    if (!tx) {
        close_client(NULL);
        return;
    }
    responding = true;
    if (os_strncmp(rx, "GET / ", 6) == 0) {
        page(false);
    } else if (os_strncmp(rx, "GET /?saved ", 12) == 0) {
        page(true);
    } else if (os_strncmp(rx, "POST / ", 7) == 0) {
        handle_post(rx + hdr_len, rx_len - hdr_len);
    } else if (os_strncmp(rx, "GET /favicon.ico ", 17) == 0) {
        begin("204 No Content", "");
    } else {
        simple("404 Not Found", "", "Not found.");
    }
    send_next();
}

static void ICACHE_FLASH_ATTR recv_cb(void *arg, char *data, unsigned short len) {
    (void)arg;
    if (responding || !rx) return;
    if (rx_len + len > RX_MAX) {
        release();
        tx = os_malloc(256);
        if (!tx) return;
        responding = true;
        simple("413 Payload Too Large", "", "Request too large.");
        send_next();
        return;
    }
    os_memcpy(rx + rx_len, data, len);
    rx_len += len;
    const uint32_t hdr = http_header_end(rx, rx_len);
    if (hdr == 0) return;   // wait for the rest of the header
    if (rx_len < hdr + http_content_length(rx, hdr)) return;   // wait for the body
    handle_request(hdr);
}

static void ICACHE_FLASH_ATTR sent_cb(void *arg) {
    (void)arg;
    send_next();
}

static void ICACHE_FLASH_ATTR disconnect_cb(void *arg) {
    if (arg == client) client = NULL;
    release();
}

static void ICACHE_FLASH_ATTR reconnect_cb(void *arg, sint8 err) {
    (void)err;
    disconnect_cb(arg);
}

static void ICACHE_FLASH_ATTR connect_cb(void *arg) {
    struct espconn *c = arg;
    release();
    rx = os_malloc(RX_MAX);
    if (!rx) return;
    client = c;
    espconn_regist_recvcb(c, recv_cb);
    espconn_regist_sentcb(c, sent_cb);
    espconn_regist_disconcb(c, disconnect_cb);
    espconn_regist_reconcb(c, reconnect_cb);
}

void ICACHE_FLASH_ATTR httpd_init(void) {
    uint8_t r[8];
    os_get_random(r, sizeof(r));
    for (int i = 0; i < 8; i++) os_sprintf(token + 2 * i, "%02x", r[i]);

    listener.type = ESPCONN_TCP;
    listener.state = ESPCONN_NONE;
    listener.proto.tcp = &listener_tcp;
    listener_tcp.local_port = HTTP_PORT;
    espconn_regist_connectcb(&listener, connect_cb);
    espconn_accept(&listener);
    espconn_tcp_set_max_con_allow(&listener, 1);
    espconn_regist_time(&listener, IDLE_TIMEOUT, 0);
    os_printf("httpd: listening on port %u\n", HTTP_PORT);
}
