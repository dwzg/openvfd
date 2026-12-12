#include "gpio.h"
#include "c_types.h"

// IO MUX register offset per GPIO number (0xFF = no pad / not supported here).
static const uint8_t IOMUX_OFFSET[16] = {
    0x34, 0x18, 0x38, 0x14, 0x3C, 0x40, 0xFF, 0xFF,
    0xFF, 0x28, 0x2C, 0xFF, 0x04, 0x08, 0x0C, 0x10,
};

// GPIO is function 0 on pads 0, 2, 4, 5 and function 3 on all others.
static uint32_t gpio_function(uint8_t pin) {
    return (pin == 0 || pin == 2 || pin == 4 || pin == 5) ? 0 : 3;
}

static void ICACHE_FLASH_ATTR pad_to_gpio(uint8_t pin, bool pullup) {
    const uint8_t off = IOMUX_OFFSET[pin];
    uint32_t v = IOMUX_REG(off) & ~(IOMUX_FUNC_MASK | IOMUX_PULLUP);
    v |= IOMUX_FUNC(gpio_function(pin));
    if (pullup) v |= IOMUX_PULLUP;
    IOMUX_REG(off) = v;
    GPIO_PIN_CFG(pin) &= ~GPIO_PIN_PAD_DRIVER;   // push-pull
}

void ICACHE_FLASH_ATTR gpio_output(uint8_t pin, bool level) {
    if (pin > 15 || IOMUX_OFFSET[pin] == 0xFF) return;
    gpio_write(pin, level);                      // set level before enabling the driver
    pad_to_gpio(pin, false);
    GPIO_ENABLE_W1TS = 1u << pin;
}

void ICACHE_FLASH_ATTR gpio_input(uint8_t pin, bool pullup) {
    if (pin > 15 || IOMUX_OFFSET[pin] == 0xFF) return;
    GPIO_ENABLE_W1TC = 1u << pin;
    pad_to_gpio(pin, pullup);
}
