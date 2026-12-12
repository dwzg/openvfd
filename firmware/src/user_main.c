// openVFD firmware, NONOS SDK.
//
// Time: SNTP over WiFi (WPA2 only); until it answers, the RX-8025T RTC, which holds UTC and is
// set from SNTP (rtc.h). tz.c converts to Europe/Berlin. Without any valid time the face shows
// the numerals with the dot blinking.
// Display: brightness follows the light sensor; the tube supply is off at night (config.h).
// Key1: tube on/off by day, show the time for a while at night. Key2: seconds hand on/off.
// Status on UART0 (115200) once a minute. Updates over WiFi: see ota.h and tools/ota.py.
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"

#include "board.h"
#include "config.h"
#include "face.h"
#include "gpio.h"
#include "net.h"
#include "ota.h"
#include "policy.h"
#include "pt6315.h"
#include "rtc.h"
#include "supply.h"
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

#define TZ_STD_OFFSET_S 3600   // Europe/Berlin: CET = UTC+1, CEST = UTC+2

#define FRAME_MS        50
#define SETTINGS_MAGIC  0xA0    // RTC RAM: upper nibble marks our settings byte
#define SETTING_NO_SECONDS 0x01

static os_timer_t frame_timer, key_timer;
static face_frame frame;
static bool tube_on;
static uint32_t last_pulses;
static uint32_t shown_utc;
static uint32_t uptime_ms;              // advanced by the frame timer
static tube_policy policy;
static bool show_seconds = true;
static uint8_t brightness = 7;
static uint32_t adc_avg16;              // light sensor, exponential average, x16
static bool redraw;

#define UTC_FLOOR      1767225600u   // 2026-01-01: anything earlier is not a valid time
#define RTC_RESYNC_S   (6 * 3600)    // write SNTP time to the RTC at most this often

typedef enum { SRC_NONE, SRC_RTC, SRC_SNTP } time_source;
static const char *const SRC_NAME[] = {"none", "rtc", "sntp"};

static time_source shown_src;
static uint32_t rtc_written_utc;       // 0 = not written since boot
static uint32_t rtc_probe_start_us;    // != 0: measuring when the RTC's next second starts
static uint32_t rtc_probe_value;

static void ICACHE_FLASH_ATTR report(const local_time *lt) {
    supply_stats st;
    supply_get_stats(&st, true);
    if (st.pulses == last_pulses) st.high_min = st.high_max = 0;   // no pulses: no range
    os_printf("%04d-%02d-%02d %02d:%02d:%02d %s (%s) | wifi %s | tube %s, pwm high %u..%u ticks, "
              "+%u pulses | ldr %u, level %u%s | heap %u\n",
              lt->year, lt->month, lt->day, lt->hour, lt->minute, lt->second,
              lt->dst ? "CEST" : "CET", SRC_NAME[shown_src], net_has_ip() ? "up" : "down",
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
    const uint8_t level = brightness_level(brightness, adc_avg16 / 16, BRIGHTNESS_STEP,
                                           BRIGHTNESS_HYST);
    if (level != brightness) {
        brightness = level;
        pt6315_display(true, brightness);
    }
}

static void ICACHE_FLASH_ATTR apply_policy(void) {
    tube_policy_update(&policy, policy.night, uptime_ms);
    const bool on = tube_policy_on(&policy);
    if (on != tube_on) set_tube(on);
}

// Called on each new SNTP second, i.e. within one frame tick (50 ms) of the second boundary.
static void ICACHE_FLASH_ATTR rtc_sync(uint32_t utc) {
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

// Redraw when the second changes. SNTP first; until it answers, the RTC.
static void ICACHE_FLASH_ATTR render(void) {
    if (rtc_probe_start_us) rtc_probe();

    time_source src = SRC_SNTP;
    uint32_t utc = net_utc();
    if (utc < UTC_FLOOR) {
        src = SRC_RTC;
        if (rtc_read(&utc) != RTC_OK || utc < UTC_FLOOR) src = SRC_NONE;
    }
    if (src == SRC_NONE) {   // no time yet: numerals, dot blinking at 1 Hz
        face_clear(frame);
        face_numerals(frame);
        face_dot(frame, (system_get_time() / 500000) & 1);
        pt6315_write(frame);
        return;
    }
    if (utc == shown_utc && src == shown_src && !redraw) return;
    redraw = false;
    const bool first = shown_src != src;
    shown_utc = utc;
    shown_src = src;
    if (src == SRC_SNTP) rtc_sync(utc);

    local_time lt;
    tz_eu_local(utc, TZ_STD_OFFSET_S, &lt);
    face_clock(frame, lt.hour, lt.minute, lt.second, show_seconds);
    pt6315_write(frame);

    const bool night = night_window(lt.hour, NIGHT_OFF_HOUR, NIGHT_ON_HOUR);
    if (night != policy.night) {
        os_printf("night %s\n", night ? "starts: tube off" : "ends: tube on");
        tube_policy_update(&policy, night, uptime_ms);
    }

    if (first) {
        os_printf("time source %s: ", SRC_NAME[src]);
        report(&lt);
    } else if (lt.second == 0) {
        report(&lt);
    }
}

// Every 50 ms. The tube decision follows the time evaluation, so a start at night never
// switches the tube on, not even briefly.
static void ICACHE_FLASH_ATTR frame_tick(void *arg) {
    (void)arg;
    uptime_ms += FRAME_MS;
    if (uptime_ms % 200 == 0) update_brightness();
    render();
    apply_policy();
}

static void ICACHE_FLASH_ATTR on_key1(void) {
    tube_policy_key(&policy, uptime_ms, NIGHT_WAKE_S * 1000u);
    if (policy.night) os_printf("key1: %s\n", policy.waking ? "show time" : "back to night");
    apply_policy();
}

static void ICACHE_FLASH_ATTR on_key2(void) {
    show_seconds = !show_seconds;
    const bool ok = rtc_ram_write(SETTINGS_MAGIC | (show_seconds ? 0 : SETTING_NO_SECONDS));
    os_printf("key2: seconds hand %s%s\n", show_seconds ? "on" : "off",
              ok ? "" : " (not saved: rtc not answering)");
    redraw = true;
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
    uint8_t settings;
    if (rtc_ram_read(&settings) && (settings & 0xF0) == SETTINGS_MAGIC) {
        show_seconds = !(settings & SETTING_NO_SECONDS);
    }
    os_printf("settings: seconds hand %s; night %02d:00-%02d:00\n", show_seconds ? "on" : "off",
              NIGHT_OFF_HOUR, NIGHT_ON_HOUR);

    update_brightness();   // first light reading before the first frame
    os_timer_disarm(&frame_timer);
    os_timer_setfn(&frame_timer, frame_tick, NULL);
    os_timer_arm(&frame_timer, FRAME_MS, 1);
    os_timer_disarm(&key_timer);
    os_timer_setfn(&key_timer, poll_keys, NULL);
    os_timer_arm(&key_timer, 10, 1);

    ota_init();   // the tube comes on with the first frame tick, unless it is night
}

void ICACHE_FLASH_ATTR user_init(void) {
    uart_div_modify(0, 80000000 / 115200);
    net_init();
    system_init_done_cb(system_ready);
}
