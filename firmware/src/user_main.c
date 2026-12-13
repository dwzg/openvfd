// openVFD firmware, NONOS SDK.
//
// Time: SNTP over WiFi (timesync.h). Before the first answer, and when the last one is too old,
// the RX-8025T RTC, which holds UTC and is set from SNTP (rtc.h). tz.c converts to local time with
// the configured POSIX TZ rule. Without any valid time the face shows the numerals with the dot
// blinking.
// Display: brightness follows the light sensor; the tube supply is off at night.
// Key1: tube on/off by day, show the time for a while at night. Key2: seconds hand on/off.
// Settings: configuration page (httpd.h), kept in flash (settings.h); defaults in config.h.
// Status on UART0 (115200) once a minute. Updates over WiFi: see ota.h and tools/ota.py.
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"

#include "app.h"
#include "board.h"
#include "config.h"
#include "face.h"
#include "gpio.h"
#include "httpd.h"
#include "net.h"
#include "ntp.h"
#include "ota.h"
#include "policy.h"
#include "pt6315.h"
#include "rollback.h"
#include "rtc.h"
#include "settings.h"
#include "supply.h"
#include "timesync.h"
#include "tz.h"

// 1 MB flash, two OTA slots (512 KB + 512 KB map), Espressif bootloader v1.7 at 0x0.
// The bootloader, slot addresses and the system sectors are fixed by the SDK for this map.
static const partition_item_t partitions[] = {
    {SYSTEM_PARTITION_BOOTLOADER, 0x00000, 0x1000},
    {SYSTEM_PARTITION_OTA_1, 0x01000, 0x6A000},
    {SYSTEM_PARTITION_OTA_2, 0x81000, 0x6A000},
    {SYSTEM_PARTITION_RF_CAL, 0xFB000, 0x1000},
    {SYSTEM_PARTITION_PHY_DATA, 0xFC000, 0x1000},
    {SYSTEM_PARTITION_SYSTEM_PARAMETER, 0xFD000, 0x3000},
};

// Entry point named by the SDK linker script (ENTRY(call_user_start1)). The SDK's own version
// (libdriver, system_patch_apply.c) only patches one flash chip, ID 0x1560eb; ours reports
// 5e/3214, so jump straight into the SDK start code. Must stay in IRAM: flash is not mapped yet.
extern void call_user_start(void);
void call_user_start1(void) { call_user_start(); }

void ICACHE_FLASH_ATTR user_pre_init(void) {
    if (!system_partition_table_regist(partitions, sizeof(partitions) / sizeof(partitions[0]),
                                       FLASH_SIZE_8M_MAP_512_512)) {
        os_printf("partition table rejected\n");
        while (1) {
        }
    }
}

#define FRAME_MS        50

static os_timer_t frame_timer, key_timer;
static face_frame frame;
static bool tube_on;
static uint32_t last_pulses;
static uint32_t shown_utc;
static tube_policy policy;
static uint8_t brightness = 7;
static uint32_t adc_avg16;              // light sensor, exponential average, x16
static bool redraw;

#define RTC_RESYNC_S   (6 * 3600)    // write SNTP time to the RTC at most this often
#define RTC_FRESH_S    60            // and only this soon after an SNTP answer
#define RTC_PHASE_US   (2 * FRAME_MS * 1000)   // and this soon after the second boundary
#define SNTP_STALE_S   (3 * 3600)    // SNTP answer older than this: the RTC is more accurate

typedef enum { SRC_NONE, SRC_RTC, SRC_SNTP } time_source;
static const char *const SRC_NAME[] = {"none", "rtc", "sntp"};

static time_source shown_src;
static uint32_t rtc_written_utc;       // 0 = not written since boot
static uint32_t rtc_probe_start_us;    // != 0: measuring when the RTC's next second starts
static uint32_t rtc_probe_value;

// For the tube policy; wraps after 49.7 days, which its comparisons allow for.
static uint32_t ICACHE_FLASH_ATTR now_ms(void) { return (uint32_t)(mono_us() / 1000u); }

static void ICACHE_FLASH_ATTR report(const local_time *lt) {
    supply_stats st;
    supply_get_stats(&st, true);
    if (st.pulses == last_pulses) st.high_min = st.high_max = 0;   // no pulses: no range
    os_printf("%04d-%02d-%02d %02d:%02d:%02d %s (%s) | wifi %s | tube %s, pwm high %u..%u ticks, "
              "+%u pulses | ldr %u, level %u%s | heap %u\n",
              lt->year, lt->month, lt->day, lt->hour, lt->minute, lt->second,
              lt->abbr, SRC_NAME[shown_src], net_has_ip() ? "up" : "down",
              tube_on ? "on" : "off", st.high_min, st.high_max, st.pulses - last_pulses,
              adc_avg16 / 16, brightness, policy.night ? ", night" : "",
              system_get_free_heap_size());
    last_pulses = st.pulses;
}

static void ICACHE_FLASH_ATTR set_tube(bool on) {
    tube_on = on;
    last_pulses = 0;
    if (on) supply_on(); else supply_off();
    os_printf("tube supply %s\n", on ? "on (PWM, 500 ms, GPIO10)" : "off (GPIO10, 500 ms, PWM)");
}

// Light sensor every 200 ms: average over ~1.6 s, brightness with hysteresis.
static void ICACHE_FLASH_ATTR update_brightness(void) {
    const uint32_t adc = system_adc_read();
    if (adc_avg16 == 0) adc_avg16 = adc * 16 + 1;
    adc_avg16 = adc_avg16 + adc * 2 - adc_avg16 / 8;   // avg += (adc*16 - avg) / 8
    const uint8_t level = settings.brightness_fixed != BRIGHTNESS_AUTO
                              ? settings.brightness_fixed
                              : brightness_level(brightness, adc_avg16 / 16,
                                                 settings.brightness_step, BRIGHTNESS_HYST);
    if (level != brightness) {
        brightness = level;
        pt6315_display(true, brightness);
    }
}

static void ICACHE_FLASH_ATTR apply_policy(void) {
    tube_policy_update(&policy, policy.night, now_ms());
    const bool on = tube_policy_on(&policy);
    if (on != tube_on) set_tube(on);
}

// Called on each new SNTP second. Writes only shortly after an answer, so the drift of the
// ESP8266 during a WiFi outage never reaches the RTC, and only at a second boundary, because the
// write restarts the RTC's second.
static void ICACHE_FLASH_ATTR rtc_sync(uint32_t utc, uint32_t frac_us) {
    if (timesync_age_s() > RTC_FRESH_S || frac_us > RTC_PHASE_US) return;
    if (rtc_written_utc != 0 && utc - rtc_written_utc < RTC_RESYNC_S) return;
    uint32_t before = 0;
    const rtc_status st = rtc_read(&before);
    const bool ok = rtc_write(utc);
    rtc_written_utc = utc;
    if (st == RTC_OK) {
        os_printf("rtc: set to sntp time, rtc was off by %d s, write %s\n", (int)(before - utc),
                  ok ? "ok" : "FAILED");
    } else {
        os_printf("rtc: set to sntp time (rtc was %s), write %s\n",
                  st == RTC_INVALID ? "invalid" : "not answering", ok ? "ok" : "FAILED");
    }
    if (ok) {
        rtc_probe_start_us = system_get_time() | 1;
        rtc_probe_value = utc;
    }
}

// After a write: how long until the RTC's seconds advance? ~1000 ms means the write restarted
// its sub-second divider; anything else is the phase error left in the RTC.
static void ICACHE_FLASH_ATTR rtc_probe(void) {
    uint32_t now;
    if (rtc_read(&now) != RTC_OK) return;
    const uint32_t ms = (system_get_time() - rtc_probe_start_us) / 1000;
    if (now != rtc_probe_value || ms > 3000) {
        os_printf("rtc: next second after the write came after %u ms (+%u s)\n", ms,
                  now - rtc_probe_value);
        rtc_probe_start_us = 0;
    }
}

// SNTP while the last answer is recent, else the RTC, else SNTP time of any age.
static time_source ICACHE_FLASH_ATTR current_time(uint32_t *utc, uint32_t *frac_us) {
    uint64_t now = 0;
    const bool synced = timesync_utc_us(&now);
    if (!synced || timesync_age_s() >= SNTP_STALE_S) {
        *frac_us = 0;   // not known
        if (rtc_read(utc) == RTC_OK && *utc >= UTC_FLOOR) return SRC_RTC;
        if (!synced) return SRC_NONE;
    }
    *utc = (uint32_t)(now / 1000000u);
    *frac_us = (uint32_t)(now % 1000000u);
    return SRC_SNTP;
}

// Redraw when the second changes.
static void ICACHE_FLASH_ATTR render(void) {
    if (rtc_probe_start_us) rtc_probe();

    uint32_t utc, frac_us;
    const time_source src = current_time(&utc, &frac_us);
    if (src == SRC_NONE) {   // no time yet: numerals, dot blinking at 1 Hz
        face_clear(frame);
        face_numerals(frame);
        face_dot(frame, (system_get_time() / 500000) & 1);
        pt6315_write(frame);
        return;
    }
    if (utc == shown_utc && src == shown_src && !redraw) return;
    if (utc + 1 == shown_utc) return;   // corrected back a little: hold, do not step back
    redraw = false;
    const bool first = shown_src != src;
    shown_utc = utc;
    shown_src = src;
    if (src == SRC_SNTP) rtc_sync(utc, frac_us);

    local_time lt;
    tz_local(utc, &settings_tz, &lt);
    face_clock(frame, lt.hour, lt.minute, lt.second, settings.show_seconds);
    pt6315_write(frame);

    const bool night = night_window(lt.hour, settings.night_off_hour, settings.night_on_hour);
    if (night != policy.night) {
        os_printf("night %s\n", night ? "starts: tube off" : "ends: tube on");
        tube_policy_update(&policy, night, now_ms());
    }

    if (first) {
        os_printf("time source %s: ", SRC_NAME[src]);
        report(&lt);
    } else if (lt.second == 0) {
        report(&lt);
    }
}

// After an OTA update: confirm once healthy, restart if it does not get there (rollback.h).
static void ICACHE_FLASH_ATTR check_trial(void) {
    if (!rollback_trial_active()) return;
#ifndef TEST_FAULT_NOCONFIRM
    if (net_has_ip() && uptime_s() >= ROLLBACK_HEALTHY_MS / 1000) {
        rollback_confirm();
        return;
    }
#endif
    if (uptime_s() >= ROLLBACK_GIVE_UP_MS / 1000) {
        os_printf("rollback: not healthy after %u s, restarting\n", uptime_s());
        system_restart();
    }
}

// Every 50 ms. The tube decision follows the time evaluation, so a start at night never
// switches the tube on, not even briefly.
static void ICACHE_FLASH_ATTR frame_tick(void *arg) {
    (void)arg;
    static uint32_t tick;   // counts by 1, so the checks below survive its wrap
    tick++;
    if (tick % (1000 / FRAME_MS) == 0) check_trial();
    if (tick % (200 / FRAME_MS) == 0) update_brightness();
    render();
    apply_policy();
}

static void ICACHE_FLASH_ATTR on_key1(void) {
    tube_policy_key(&policy, now_ms(), settings.night_wake_s * 1000u);
    if (policy.night) os_printf("key1: %s\n", policy.waking ? "show time" : "back to night");
    apply_policy();
}

static void ICACHE_FLASH_ATTR on_key2(void) {
    settings.show_seconds = !settings.show_seconds;
    const bool ok = settings_save();
    os_printf("key2: seconds hand %s%s\n", settings.show_seconds ? "on" : "off",
              ok ? "" : " (not saved: flash write failed)");
    redraw = true;
}

void ICACHE_FLASH_ATTR app_get_status(app_status *st) {
    st->utc = shown_src == SRC_NONE ? 0 : shown_utc;
    st->source = SRC_NAME[shown_src];
    st->tube_on = tube_on;
    st->night = policy.night;
    st->waking = policy.waking;
    st->brightness = brightness;
    st->light = adc_avg16 / 16;
    st->uptime_s = uptime_s();
    uint64_t now;
    st->synced = timesync_utc_us(&now);
    st->sync_age_s = timesync_age_s();
}

void ICACHE_FLASH_ATTR app_settings_changed(void) {
    redraw = true;          // seconds hand, night window: next frame
    update_brightness();    // fixed level or new step: now
}

// Every 10 ms. A press counts after 4 samples pressed following 4 released (debounce).
static void ICACHE_FLASH_ATTR poll_keys(void *arg) {
    (void)arg;
    static uint8_t hist1, hist2;   // last 8 samples, 1 = pressed
    hist1 = (uint8_t)((hist1 << 1) | !gpio_read(PIN_KEY1));
    hist2 = (uint8_t)((hist2 << 1) | !gpio_read(PIN_KEY2));
    if (hist1 == 0x0F) on_key1();
    if (hist2 == 0x0F) on_key2();
}

static void ICACHE_FLASH_ATTR system_ready(void) {
    os_printf("\nopenVFD NONOS, SDK %s, chip %08x, reset reason %u, cpu %u MHz\n",
              system_get_sdk_version(), system_get_chip_id(), system_get_rst_info()->reason,
              system_get_cpu_freq());

    gpio_input(PIN_KEY1, true);
    gpio_input(PIN_KEY2, true);
    gpio_output(PIN_SUPPLY_EN, false);
    gpio_output(PIN_SUPPLY_PWM, false);
    gpio_output(PIN_VFD_EN, true);        // stock order: GPIO15 high, then PT6315 init
    pt6315_init(7);

    rtc_init();
    uint32_t rtc_utc = 0;
    const rtc_status rs = rtc_read(&rtc_utc);
    if (rs == RTC_OK) {
        os_printf("rtc: %u s since 1970 UTC%s\n", rtc_utc,
                  rtc_utc < UTC_FLOOR ? " (before 2026, ignored)" : "");
    } else {
        os_printf("rtc: %s\n", rs == RTC_INVALID ? "time invalid (VLF or bad registers)" : "no answer");
    }
    settings_load();
    os_printf("settings: night %02u-%02u, wake %u s, brightness %s, step %u, seconds hand %s, "
              "zone %s (%s)\n",
              settings.night_off_hour, settings.night_on_hour, settings.night_wake_s,
              settings.brightness_fixed == BRIGHTNESS_AUTO ? "auto" : "fixed",
              settings.brightness_step, settings.show_seconds ? "on" : "off", settings.tz_name,
              settings.tz_posix);

    update_brightness();   // first light reading before the first frame
    os_timer_disarm(&frame_timer);
    os_timer_setfn(&frame_timer, frame_tick, NULL);
    os_timer_arm(&frame_timer, FRAME_MS, 1);
    os_timer_disarm(&key_timer);
    os_timer_setfn(&key_timer, poll_keys, NULL);
    os_timer_arm(&key_timer, 10, 1);

    ota_init();   // the tube comes on with the first frame tick, unless it is night
    httpd_init();
}

void ICACHE_FLASH_ATTR user_init(void) {
    uart_div_modify(0, 80000000 / 115200);
    rollback_boot_check();   // first: an update that keeps failing is undone before it runs
#if defined(TEST_FAULT_CRASH)
    os_printf("TEST FAULT: null pointer write\n");
    *(volatile uint32_t *)0 = 1;
#elif defined(TEST_FAULT_HANG)
    os_printf("TEST FAULT: endless loop with interrupts off\n");
    ets_intr_lock();
    while (1) {
    }
#endif
    net_init();
    system_init_done_cb(system_ready);
}
