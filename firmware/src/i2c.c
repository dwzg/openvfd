#include "i2c.h"
#include "board.h"
#include "gpio.h"
#include "osapi.h"

#define HALF_US 5   // half clock period: ~100 kHz (plus call overhead, so somewhat slower)

static inline void scl_low(void) { GPIO_ENABLE_W1TS = 1u << PIN_SCL; }
static inline void scl_release(void) { GPIO_ENABLE_W1TC = 1u << PIN_SCL; }
static inline void sda_low(void) { GPIO_ENABLE_W1TS = 1u << PIN_SDA; }
static inline void sda_release(void) { GPIO_ENABLE_W1TC = 1u << PIN_SDA; }
static inline bool sda_read(void) { return gpio_read(PIN_SDA); }

// Release SCL and wait for it to go high (clock stretching), at most ~1 ms.
static bool ICACHE_FLASH_ATTR scl_high(void) {
    scl_release();
    for (int i = 0; i < 1000; i++) {
        if (gpio_read(PIN_SCL)) return true;
        os_delay_us(1);
    }
    return false;
}

static bool ICACHE_FLASH_ATTR start(void) {   // also repeated start
    sda_release();
    os_delay_us(HALF_US);
    if (!scl_high()) return false;
    os_delay_us(HALF_US);
    if (!sda_read()) return false;   // bus held by someone else
    sda_low();
    os_delay_us(HALF_US);
    scl_low();
    os_delay_us(HALF_US);
    return true;
}

static void ICACHE_FLASH_ATTR stop(void) {
    sda_low();
    os_delay_us(HALF_US);
    scl_high();
    os_delay_us(HALF_US);
    sda_release();
    os_delay_us(HALF_US);
}

// Returns true if the byte was acknowledged.
static bool ICACHE_FLASH_ATTR write_byte(uint8_t b) {
    for (int i = 7; i >= 0; i--) {
        if (b & (1u << i)) sda_release(); else sda_low();
        os_delay_us(HALF_US);
        if (!scl_high()) return false;
        os_delay_us(HALF_US);
        scl_low();
    }
    sda_release();
    os_delay_us(HALF_US);
    if (!scl_high()) return false;
    const bool ack = !sda_read();
    os_delay_us(HALF_US);
    scl_low();
    return ack;
}

static uint8_t ICACHE_FLASH_ATTR read_byte(bool ack) {
    uint8_t b = 0;
    sda_release();
    for (int i = 0; i < 8; i++) {
        os_delay_us(HALF_US);
        scl_high();
        b = (uint8_t)(b << 1 | sda_read());
        os_delay_us(HALF_US);
        scl_low();
    }
    if (ack) sda_low();
    os_delay_us(HALF_US);
    scl_high();
    os_delay_us(HALF_US);
    scl_low();
    sda_release();
    return b;
}

void ICACHE_FLASH_ATTR i2c_init(void) {
    gpio_input(PIN_SCL, true);
    gpio_input(PIN_SDA, true);
    GPIO_OUT_W1TC = (1u << PIN_SCL) | (1u << PIN_SDA);   // latch low: enabling pulls low
    // A slave interrupted mid-byte (reset during a transfer) may hold SDA low: clock it out.
    for (int i = 0; i < 9 && !sda_read(); i++) {
        scl_low();
        os_delay_us(HALF_US);
        scl_high();
        os_delay_us(HALF_US);
    }
    stop();
}

bool ICACHE_FLASH_ATTR i2c_write_reg(uint8_t addr, uint8_t reg, const uint8_t *data, uint8_t len) {
    bool ok = start() && write_byte((uint8_t)(addr << 1)) && write_byte(reg);
    for (uint8_t i = 0; ok && i < len; i++) ok = write_byte(data[i]);
    stop();
    return ok;
}

bool ICACHE_FLASH_ATTR i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *data, uint8_t len) {
    bool ok = start() && write_byte((uint8_t)(addr << 1)) && write_byte(reg) && start() &&
              write_byte((uint8_t)(addr << 1 | 1));
    for (uint8_t i = 0; ok && i < len; i++) data[i] = read_byte(i + 1 < len);
    stop();
    return ok;
}
