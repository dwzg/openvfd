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
#include "timesync.h"
#include "tz.h"
#include "tz_zones_api.h"

#define HTTP_PORT     80
#define RX_MAX        1536   // request incl. body; the settings form is ~150 bytes
#define TX_MAX        8192   // the page is ~7 KB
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

// The stylesheet is the largest constant: keep it in flash (irom), not in scarce DRAM. Flash
// allows only aligned 32-bit reads, so it is copied word by word.
static const char STYLE[] ICACHE_RODATA_ATTR STORE_ATTR =
    "<style>"
    ":root{color-scheme:light dark;--a:#5B7FA5;--bg:#f3f5f7;--card:#fff;--line:#d9dfe6;"
    "--mut:#5f6b78}"
    "@media(prefers-color-scheme:dark){:root{--a:#A0C4E2;--bg:#14171b;--card:#1d2227;"
    "--line:#2d343c;--mut:#97a3af}}"
    "body{margin:0;background:var(--bg);font:15px/1.45 system-ui,sans-serif}"
    "main{max-width:28em;margin:0 auto;padding:1.2em 1em 2em}"
    "header{text-align:center;margin:.6em 0 1.4em}"
    "h1{font-size:.8em;letter-spacing:.25em;text-transform:uppercase;color:var(--mut);margin:0}"
    ".clock{font-size:3.4em;font-weight:250;line-height:1.1;color:var(--a);"
    "font-variant-numeric:tabular-nums}"
    ".date{color:var(--mut)}"
    ".card{background:var(--card);border:1px solid var(--line);border-radius:12px;"
    "padding:1em 1.2em;margin-bottom:1em}"
    "h2{font-size:1em;margin:0 0 .7em}"
    "dl{display:grid;grid-template-columns:auto 1fr;gap:.4em 1em;margin:0}"
    "dt{color:var(--mut)}dd{margin:0;text-align:right;font-variant-numeric:tabular-nums}"
    "fieldset{border:0;padding:0;margin:0 0 1.1em}"
    "legend{font-weight:600;color:var(--a);padding:0;margin-bottom:.3em}"
    ".row{display:flex;align-items:center;gap:.5em;margin:.45em 0}.row label{flex:1}"
    "select,input{font:inherit;padding:.3em .45em;border:1px solid var(--line);"
    "border-radius:7px;background:var(--bg);color:inherit}"
    "input[type=number]{width:4.5em;text-align:right}"
    "input[type=checkbox]{width:1.25em;height:1.25em;accent-color:var(--a)}"
    ".hint{font-size:.85em;color:var(--mut);margin:.1em 0 .5em}"
    "button{width:100%;font:inherit;font-weight:600;background:#5B7FA5;color:#fff;border:0;"
    "border-radius:8px;padding:.65em;cursor:pointer}button:hover{filter:brightness(1.1)}"
    ".ok{background:#5B7FA5;color:#fff;border-radius:8px;padding:.55em 1em;"
    "margin-bottom:1em;text-align:center}"
    "footer{text-align:center;font-size:.8em;color:var(--mut)}footer a{color:inherit}"
    "</style>";

static char *ICACHE_FLASH_ATTR copy_flash_str(char *dst, const char *src) {
    const uint32_t *w = (const uint32_t *)src;
    for (;;) {
        uint32_t v = *w++;
        for (int i = 0; i < 4; i++, v >>= 8) {
            if (!(v & 0xFF)) {
                *dst = '\0';
                return dst;
            }
            *dst++ = (char)(v & 0xFF);
        }
    }
}

static char *ICACHE_FLASH_ATTR hour_select(char *p, const char *name, uint8_t value) {
    p += os_sprintf(p, "<select name=%s>", name);
    for (uint32_t h = 0; h < 24; h++) {
        p += os_sprintf(p, "<option value=%u%s>%02u:00", h, h == value ? " selected" : "", h);
    }
    return p + os_sprintf(p, "</select>");
}

static const char *ICACHE_FLASH_ATTR signal_word(int rssi) {
    if (rssi > 0) return "";
    return rssi >= -60 ? " (good)" : rssi >= -70 ? " (fair)" : " (weak)";
}

static void ICACHE_FLASH_ATTR format_uptime(char *out, uint32_t s) {
    if (s >= 86400) {
        os_sprintf(out, "%u d %u h", s / 86400, s / 3600 % 24);
    } else if (s >= 3600) {
        os_sprintf(out, "%u h %02u min", s / 3600, s / 60 % 60);
    } else {
        os_sprintf(out, "%u min", s / 60);
    }
}

static void ICACHE_FLASH_ATTR page(bool saved) {
    static const char *const WDAY[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    app_status st;
    app_get_status(&st);
    const settings_t *s = &settings;
    const int rssi = wifi_station_get_rssi();
    const unsigned slot = system_upgrade_userbin_check() == UPGRADE_FW_BIN1 ? 1 : 2;

    begin("200 OK", "");
    char *p = tx + tx_len;
    p += os_sprintf(p, "<!doctype html><html lang=en><meta name=viewport "
                       "content='width=device-width,initial-scale=1'><title>openVFD</title>");
    p = copy_flash_str(p, STYLE);
    p += os_sprintf(p, "<main><header><h1>openVFD</h1>");
    if (st.utc) {
        local_time lt;
        tz_local(st.utc, &settings_tz, &lt);
        p += os_sprintf(p,
                        "<div class=clock>%02d:%02d</div><div class=date>%s %04d-%02d-%02d · %s"
                        "</div>",
                        lt.hour, lt.minute, WDAY[lt.wday], lt.year, lt.month, lt.day, lt.abbr);
    } else {
        p += os_sprintf(p, "<div class=clock>--:--</div><div class=date>no valid time yet</div>");
    }
    p += os_sprintf(p, "</header>%s", saved ? "<div class=ok>Settings saved</div>" : "");

    char uptime[24], sync[64] = "unknown";
    format_uptime(uptime, st.uptime_s);
    sync_info si;
    timesync_info(&si);
    if (si.source.last_sync && st.utc) {
        const uint32_t last = si.source.last_sync;
        format_uptime(sync, st.utc > last ? st.utc - last : 0);
        char *e = sync + os_strlen(sync);
        e += os_sprintf(e, " ago");
        if (si.corrected) os_sprintf(e, " (corrected by %d ms)", si.correction_us / 1000);
    }
    const char *tube = !st.tube_on ? (st.night ? "off · night" : "off")
                                   : (st.waking ? "on · Key1 at night" : "on");
    p += os_sprintf(p,
                    "<section class=card><h2>Status</h2><dl>"
                    "<dt>Tube<dd>%s"
                    "<dt>Brightness<dd>level %u of 7 · sensor %u"
                    "<dt>WiFi signal<dd>%d dBm%s"
                    "<dt>Last time sync<dd>%s"
                    "<dt>Uptime<dd>%s"
                    "<dt>Free memory<dd>%u bytes</dl></section>",
                    tube, st.brightness, st.light, rssi, signal_word(rssi), sync, uptime,
                    system_get_free_heap_size());

    p += os_sprintf(p, "<section class=card><h2>Settings</h2><form method=post action=/>"
                       "<input type=hidden name=t value=%s>"
                       "<fieldset><legend>Time zone</legend><div class=row><select name=tz "
                       "style='flex:1' onchange=\"p.hidden=value!='custom'\">",
                    token);
    const bool custom = os_strcmp(s->tz_name, "custom") == 0;
    char zone[TZ_NAME_MAX];
    for (uint32_t i = 0; tz_zone_at(i, zone, sizeof(zone), 0, 0); i++) {
        p += os_sprintf(p, "<option%s>%s", os_strcmp(zone, s->tz_name) == 0 ? " selected" : "",
                        zone);
    }
    p += os_sprintf(p,
                    "<option value=custom%s>other: POSIX TZ rule</select></div>"
                    "<div id=p%s><div class=row><input name=tzp maxlength=%u value=\"%s\" "
                    "style='flex:1'></div><p class=hint>For example CET-1CEST,M3.5.0,M10.5.0/3 "
                    "(the last line of the zone file in /usr/share/zoneinfo).</p></div>"
                    "</fieldset><fieldset><legend>Night</legend><div class=row>"
                    "<label>Tube off from</label>",
                    custom ? " selected" : "", custom ? "" : " hidden", TZ_POSIX_MAX - 1,
                    s->tz_posix);
    p = hour_select(p, "off", s->night_off_hour);
    p += os_sprintf(p, "<span>to</span>");
    p = hour_select(p, "on", s->night_on_hour);
    p += os_sprintf(p,
                    "</div><p class=hint>The same hour twice switches night mode off.</p>"
                    "<div class=row><label for=w>Key1 shows the time for</label><input id=w "
                    "type=number name=wake min=5 max=600 value=%u><span>s</span></div>"
                    "</fieldset><fieldset><legend>Display</legend>"
                    "<div class=row><label for=c>Seconds hand</label><input id=c type=checkbox "
                    "name=sec value=1%s></div>"
                    "<div class=row><label for=b>Brightness</label><select id=b name=br>"
                    "<option value=8%s>automatic",
                    s->night_wake_s, s->show_seconds ? " checked" : "",
                    s->brightness_fixed == BRIGHTNESS_AUTO ? " selected" : "");
    for (uint32_t i = 0; i <= 7; i++) {
        p += os_sprintf(p, "<option value=%u%s>level %u", i,
                        s->brightness_fixed == i ? " selected" : "", i);
    }
    p += os_sprintf(p,
                    "</select></div><div class=row><label for=k>Sensor counts per level</label>"
                    "<input id=k type=number name=step min=10 max=200 value=%u></div>"
                    "<p class=hint>Automatic: level = light sensor ÷ this value, at most 7. "
                    "Lower is brighter; the original firmware used 50.</p></fieldset>"
                    "<fieldset><legend>Network</legend><div class=row><label for=n>NTP server"
                    "</label><input id=n type=checkbox name=ntp value=1%s></div></fieldset>"
                    "<button>Save</button></form></section>"
                    "<footer>firmware slot %u · <a href=https://github.com/dwzg/openvfd>source"
                    "</a></footer></main>",
                    s->brightness_step, s->ntp_server ? " checked" : "", slot);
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
    char zone[TZ_NAME_MAX], posix[TZ_POSIX_MAX];
    if (!http_form_str(body, len, "tz", zone, sizeof(zone))) {
        simple("400 Bad Request", "", "No time zone selected.");
        return;
    }
    if (os_strcmp(zone, "custom") == 0) {
        tz_rule rule;
        if (!http_form_str(body, len, "tzp", posix, sizeof(posix)) || !tz_parse(posix, &rule)) {
            simple("400 Bad Request", "", "That is not a valid POSIX TZ rule. Go back and check it.");
            return;
        }
    } else if (!tz_zone_find(zone, posix, sizeof(posix))) {
        simple("400 Bad Request", "", "Unknown time zone.");
        return;
    }
    os_memset(n.tz_name, 0, sizeof(n.tz_name));
    os_memset(n.tz_posix, 0, sizeof(n.tz_posix));
    os_strcpy(n.tz_name, zone);
    os_strcpy(n.tz_posix, posix);
    char sec[2];
    n.night_off_hour = (uint8_t)off;
    n.night_on_hour = (uint8_t)on;
    n.night_wake_s = (uint16_t)wake;
    n.brightness_fixed = br == 8 ? BRIGHTNESS_AUTO : (uint8_t)br;
    n.brightness_step = (uint8_t)step;
    n.show_seconds = http_form_str(body, len, "sec", sec, sizeof(sec)) ? 1 : 0;
    n.ntp_server = http_form_str(body, len, "ntp", sec, sizeof(sec)) ? 1 : 0;
    settings = n;
    const bool ok = settings_save();
    app_settings_changed();
    char bright[10] = "auto";
    if (n.brightness_fixed != BRIGHTNESS_AUTO) os_sprintf(bright, "fixed %u", n.brightness_fixed);
    os_printf("httpd: settings %s: night %02u-%02u, wake %u s, brightness %s, step %u, seconds %u, "
              "ntp server %u, zone %s (%s)\n",
              ok ? "saved" : "applied, SAVE FAILED", n.night_off_hour, n.night_on_hour,
              n.night_wake_s, bright, n.brightness_step, n.show_seconds, n.ntp_server, n.tz_name,
              n.tz_posix);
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
