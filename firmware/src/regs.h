// ESP8266 peripheral registers used directly by this firmware.
// Addresses match the SDK's eagle_soc.h; defined here so the drivers do not depend on SDK macros.
#pragma once
#include <stdint.h>

#define REG32(addr) (*(volatile uint32_t *)(addr))

// GPIO block (0x60000300)
#define GPIO_OUT_W1TS      REG32(0x60000304)   // write 1 = set output high
#define GPIO_OUT_W1TC      REG32(0x60000308)   // write 1 = set output low
#define GPIO_ENABLE_W1TS   REG32(0x60000310)   // write 1 = output enable
#define GPIO_ENABLE_W1TC   REG32(0x60000314)   // write 1 = output disable
#define GPIO_IN            REG32(0x60000318)
#define GPIO_PIN_CFG(n)    REG32(0x60000328 + 4 * (n))
#define GPIO_PIN_PAD_DRIVER (1u << 2)          // 1 = open drain

// IO MUX block (0x60000800): one register per pad, function select in bits 4, 5 and 8
#define IOMUX_REG(off)     REG32(0x60000800 + (off))
#define IOMUX_FUNC_MASK    ((3u << 4) | (1u << 8))
#define IOMUX_FUNC(f)      ((((f) & 3u) << 4) | (((f) & 4u) << 6))
#define IOMUX_PULLUP       (1u << 7)
