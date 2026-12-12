#include "pt6315.h"
#include "board.h"
#include "gpio.h"
#include "c_types.h"
#include "osapi.h"

#define CMD_MODE_12x16  0x08   // display mode: 12 grids, 16 segments
#define CMD_DATA_WRITE  0x40   // data setting: write display RAM, auto increment
#define CMD_ADDRESS     0xC0   // address setting | address
#define CMD_DISPLAY     0x80   // display control | 0x08 on | brightness
#define DISPLAY_ON      0x08

static void ICACHE_FLASH_ATTR shift_out(uint8_t value) {
    // LSB first, data latched on the rising edge of CLK
    for (uint8_t i = 0; i < 8; i++) {
        gpio_write(PIN_VFD_DIN, value & 1);
        gpio_clear(PIN_VFD_CLK);
        os_delay_us(1);
        gpio_set(PIN_VFD_CLK);
        os_delay_us(1);
        value >>= 1;
    }
}

static void ICACHE_FLASH_ATTR strobe_begin(void) {
    gpio_clear(PIN_VFD_STB);
    os_delay_us(1);
}

static void ICACHE_FLASH_ATTR strobe_end(void) {
    gpio_set(PIN_VFD_STB);
    os_delay_us(1);
}

static void ICACHE_FLASH_ATTR command(uint8_t cmd) {
    strobe_begin();
    shift_out(cmd);
    strobe_end();
}

void ICACHE_FLASH_ATTR pt6315_init(uint8_t brightness) {
    gpio_output(PIN_VFD_CLK, true);
    gpio_output(PIN_VFD_STB, true);
    gpio_output(PIN_VFD_DIN, false);

    command(CMD_MODE_12x16);
    command(CMD_DATA_WRITE);
    static const uint16_t blank[PT6315_GRIDS];
    pt6315_write(blank);
    pt6315_display(true, brightness);
}

void ICACHE_FLASH_ATTR pt6315_display(bool on, uint8_t brightness) {
    command(CMD_DISPLAY | (on ? DISPLAY_ON : 0) | (brightness & 7));
}

void ICACHE_FLASH_ATTR pt6315_write(const uint16_t grids[PT6315_GRIDS]) {
    strobe_begin();
    shift_out(CMD_ADDRESS | 0);
    for (uint8_t g = 0; g < PT6315_GRIDS; g++) {
        shift_out(grids[g] & 0xFF);
        shift_out(grids[g] >> 8);
        shift_out(0);   // segments 17..24, unused in 12x16 mode
    }
    strobe_end();
}
