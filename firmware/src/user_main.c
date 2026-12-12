// openVFD firmware, NONOS SDK.
//
// The tube supply comes on in the stock order. Time: SNTP over WiFi (WPA2 only); until it
// answers, the RX-8025T RTC, which holds UTC and is set from SNTP (rtc.h). tz.c converts to
// Europe/Berlin. Without any valid time the face shows the numerals with the dot blinking. Key1 switches the tube supply off and on.
// Status on UART0 (115200) once a minute. Updates over WiFi: see ota.h and tools/ota.py.
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"

#include "board.h"
#include "face.h"
#include "gpio.h"
#include "net.h"
#include "ota.h"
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

static os_timer_t frame_timer, key_timer;
static face_frame frame;
static bool tube_on;
static uint32_t last_pulses;
static uint32_t shown_utc;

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
    os_printf("%04d-%02d-%02d %02d:%02d:%02d %s (%s) | wifi %s | tube %s, pwm high %u..%u ticks, "
              "+%u pulses | ldr %u | heap %u\n",
              lt->year, lt->month, lt->day, lt->hour, lt->minute, lt->second,
              lt->dst ? "CEST" : "CET", SRC_NAME[shown_src], net_has_ip() ? "up" : "down",
              tube_on ? "on" : "off", st.high_min, st.high_max, st.pulses - last_pulses,
              system_adc_read(), system_get_free_heap_size());
    last_pulses = st.pulses;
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

// Every 50 ms: redraw when the second changes. SNTP first; until it answers, the RTC.
static void ICACHE_FLASH_ATTR frame_tick(void *arg) {
    (void)arg;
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
    if (utc == shown_utc && src == shown_src) return;
    const bool first = shown_src != src;
    shown_utc = utc;
    shown_src = src;
    if (src == SRC_SNTP) rtc_sync(utc);

    local_time lt;
    tz_eu_local(utc, TZ_STD_OFFSET_S, &lt);
    face_clock(frame, lt.hour, lt.minute, lt.second, true);
    pt6315_write(frame);

    if (first) {
        os_printf("time source %s: ", SRC_NAME[src]);
        report(&lt);
    } else if (lt.second == 0) {
        report(&lt);
    }
}

static void ICACHE_FLASH_ATTR set_tube(bool on) {
    tube_on = on;
    last_pulses = 0;
    if (on) supply_on(); else supply_off();
    os_printf("tube supply %s\n", on ? "on (PWM, 500 ms, GPIO10)" : "off (GPIO10, 500 ms, PWM)");
}

static void ICACHE_FLASH_ATTR poll_keys(void *arg) {
    (void)arg;
    static uint8_t history;   // last 8 samples of Key1, 1 = pressed
    history = (uint8_t)((history << 1) | !gpio_read(PIN_KEY1));
    if (history == 0x0F) set_tube(!tube_on);   // 4 x pressed after 4 x released, 10 ms each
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

    os_timer_disarm(&frame_timer);
    os_timer_setfn(&frame_timer, frame_tick, NULL);
    os_timer_arm(&frame_timer, 50, 1);
    os_timer_disarm(&key_timer);
    os_timer_setfn(&key_timer, poll_keys, NULL);
    os_timer_arm(&key_timer, 10, 1);

    set_tube(true);
    ota_init();
}

void ICACHE_FLASH_ATTR user_init(void) {
    uart_div_modify(0, 80000000 / 115200);
    net_init();
    system_init_done_cb(system_ready);
}
