// openVFD firmware, NONOS SDK skeleton.
//
// State: boots, registers the partition table, keeps WiFi off, initialises the PT6315 and reports
// keys and light sensor once per second on UART0 (115200). The tube supply (25 kHz PWM on
// GPIO9) is not implemented yet, so the tube stays dark.
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"

#include "board.h"
#include "face.h"
#include "gpio.h"
#include "pt6315.h"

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

static os_timer_t tick_timer;
static face_frame frame;

static void ICACHE_FLASH_ATTR tick(void *arg) {
    (void)arg;
    static uint32_t n;
    os_printf("t=%us key1=%d key2=%d ldr=%u heap=%u\n", ++n, !gpio_read(PIN_KEY1),
              !gpio_read(PIN_KEY2), system_adc_read(), system_get_free_heap_size());
}

static void ICACHE_FLASH_ATTR system_ready(void) {
    os_printf("\nopenVFD NONOS skeleton, SDK %s, chip %08x, reset reason %u\n",
              system_get_sdk_version(), system_get_chip_id(), system_get_rst_info()->reason);

    gpio_input(PIN_KEY1, true);
    gpio_input(PIN_KEY2, true);
    gpio_output(PIN_SUPPLY_EN, false);    // tube supply stays off until the PWM driver exists
    gpio_output(PIN_SUPPLY_PWM, false);
    gpio_output(PIN_VFD_EN, true);        // stock order: GPIO15 high, then PT6315 init
    pt6315_init(7);

    face_clock(frame, 10, 8, 30, true);
    face_dot(frame, true);
    pt6315_write(frame);

    os_timer_disarm(&tick_timer);
    os_timer_setfn(&tick_timer, tick, NULL);
    os_timer_arm(&tick_timer, 1000, 1);
}

void ICACHE_FLASH_ATTR user_init(void) {
    uart_div_modify(0, 80000000 / 115200);
    wifi_set_opmode_current(NULL_MODE);   // radio off until WiFi is implemented
    system_init_done_cb(system_ready);
}
