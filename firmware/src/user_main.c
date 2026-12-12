// openVFD firmware, NONOS SDK.
//
// Current stage: first light. Boot switches the tube supply on in the stock order (PWM on GPIO9,
// 500 ms, GPIO10 high) and shows a running clock from uptime, starting at 10:08:30 (no RTC or
// network time yet). Key1 switches the tube supply off and on. Every 10 s the PWM statistics
// are reported on UART0 (115200).
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"

#include "board.h"
#include "face.h"
#include "gpio.h"
#include "pt6315.h"
#include "supply.h"

// 1 MB flash, no OTA. App: 0x00000 (IRAM/DRAM image) + 0x10000 (irom0 code).
// The SDK requires RF_CAL, PHY_DATA and SYSTEM_PARAMETER to be registered in user_pre_init().
static const partition_item_t partitions[] = {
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

static os_timer_t tick_timer, key_timer;
static face_frame frame;
static uint32_t seconds = 10 * 3600 + 8 * 60 + 30;   // demo start time
static bool tube_on;
static uint32_t last_pulses;

static void ICACHE_FLASH_ATTR draw(void) {
    face_clock(frame, seconds / 3600 % 24, seconds / 60 % 60, seconds % 60, true);
    face_dot(frame, true);
    pt6315_write(frame);
}

static void ICACHE_FLASH_ATTR report(void) {
    supply_stats st;
    supply_get_stats(&st, true);
    os_printf("tube %s, pulses=%u (+%u), high=%u..%u ticks, ldr=%u, heap=%u\n",
              tube_on ? "on" : "off", st.pulses, st.pulses - last_pulses, st.high_min,
              st.high_max, system_adc_read(), system_get_free_heap_size());
    last_pulses = st.pulses;
}

static void ICACHE_FLASH_ATTR tick(void *arg) {
    (void)arg;
    seconds++;
    draw();
    if (seconds % 10 == 0) report();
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
    os_printf("PWM: period %u ticks, target high %u ticks\n", supply_period_ticks(),
              supply_high_ticks());

    gpio_input(PIN_KEY1, true);
    gpio_input(PIN_KEY2, true);
    gpio_output(PIN_SUPPLY_EN, false);
    gpio_output(PIN_SUPPLY_PWM, false);
    gpio_output(PIN_VFD_EN, true);        // stock order: GPIO15 high, then PT6315 init
    pt6315_init(7);
    draw();

    os_timer_disarm(&tick_timer);
    os_timer_setfn(&tick_timer, tick, NULL);
    os_timer_arm(&tick_timer, 1000, 1);
    os_timer_disarm(&key_timer);
    os_timer_setfn(&key_timer, poll_keys, NULL);
    os_timer_arm(&key_timer, 10, 1);

    set_tube(true);
}

void ICACHE_FLASH_ATTR user_init(void) {
    uart_div_modify(0, 80000000 / 115200);
    wifi_set_opmode_current(NULL_MODE);   // radio off until WiFi is implemented
    system_init_done_cb(system_ready);
}
