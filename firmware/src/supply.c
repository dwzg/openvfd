// 25 kHz PWM on GPIO9 from timer FRC1, one NMI per period.
//
// FRC1 runs from the fixed 80 MHz APB clock in autoload mode, so the period (3200 ticks = 40 us)
// comes from hardware. The NMI handler sets GPIO9 high, waits (HIGH_TICKS minus its measured
// overhead) on the timer's own
// counter (independent of the CPU clock, which the SDK may switch between 80 and 160 MHz), sets
// GPIO9 low and only then returns. The pin therefore never stays high outside the handler: if
// the rest of the firmware hangs, the pulses stay correct; after a reset all pins are inputs.
//
// Cost: NMI entry (~2 us) + 3.1 us high phase per 40 us, about 13 % CPU at 80 MHz.
// The statistics measure start -> after the low store, which matched the pin on a meter.
#include "supply.h"
#include "board.h"
#include "gpio.h"
#include "regs.h"
#include "ets_sys.h"
#include "osapi.h"

#define FRC1_LOAD           REG32(0x60000600)
#define FRC1_COUNT          REG32(0x60000604)   // counts down, reloads from FRC1_LOAD at 0
#define FRC1_CTRL           REG32(0x60000608)
#define FRC1_CTRL_ENABLE    (1u << 7)
#define FRC1_CTRL_AUTOLOAD  (1u << 6)
#define FRC1_CTRL_DIV1      (0u << 2)           // 12.5 ns per tick
#define FRC1_CTRL_EDGE_INT  (0u << 0)
#define DPORT_EDGE_INT_EN   REG32(0x3FF00004)
#define EDGE_INT_TIMER1     (1u << 1)

#define APB_HZ        80000000u
#define PERIOD_TICKS  (APB_HZ / SUPPLY_PWM_FREQ)                          // 3200
#define HIGH_TICKS    (PERIOD_TICKS * SUPPLY_PWM_DUTY / SUPPLY_PWM_RANGE) // 250 = 3.125 us

// Fixed overhead of the handler on top of the wait loop: slow peripheral-bus reads of FRC1_COUNT
// (loop overshoot) and the GPIO stores. Measured 2026-12-12: with a 250-tick wait the pin was high
// 296 ticks (self-measurement, constant over 29 s) and the meter read 0.30 V DC = 3.3 V * 296 / 3200.
// With 46 subtracted: 242 ticks, meter 0.2527 V (= 245 ticks). With 38: 260 ticks. The loop runs in
// steps of ~18 ticks (one peripheral-bus read), so 250 is not reachable; 242 (-3 %) is the cooler
// of the two neighbours and is used.
#define NMI_OVERHEAD_TICKS 46
#define WAIT_TICKS    (HIGH_TICKS - NMI_OVERHEAD_TICKS)

_Static_assert(HIGH_TICKS > 0 && HIGH_TICKS < PERIOD_TICKS / 4, "implausible PWM duty");
_Static_assert(WAIT_TICKS > 0, "duty too small for the handler overhead");

extern void NmiTimSetFunc(void (*func)(void));   // SDK: ETS_FRC_TIMER1_NMI_INTR_ATTACH

static volatile uint32_t pulses;
static volatile uint32_t high_min = 0xFFFFFFFFu;
static volatile uint32_t high_max;
static bool running;

// IRAM (no ICACHE_FLASH_ATTR): an NMI can arrive while the flash cache is disabled.
static void pwm_nmi(void) {
    GPIO_OUT_W1TS = 1u << PIN_SUPPLY_PWM;
    const uint32_t start = FRC1_COUNT;
    uint32_t elapsed;
    do {
        elapsed = start - FRC1_COUNT;   // a reload would make this huge: ends early, never late
    } while (elapsed < WAIT_TICKS);
    GPIO_OUT_W1TC = 1u << PIN_SUPPLY_PWM;

    elapsed = start - FRC1_COUNT;
    if (elapsed < high_min) high_min = elapsed;
    if (elapsed > high_max) high_max = elapsed;
    pulses++;
}

void ICACHE_FLASH_ATTR supply_pwm_start(void) {
    if (running) return;
    gpio_output(PIN_SUPPLY_PWM, false);
    FRC1_CTRL = 0;
    pulses = 0;
    high_min = 0xFFFFFFFFu;
    high_max = 0;
    NmiTimSetFunc(pwm_nmi);
    FRC1_LOAD = PERIOD_TICKS;
    DPORT_EDGE_INT_EN |= EDGE_INT_TIMER1;
    ETS_FRC1_INTR_ENABLE();
    FRC1_CTRL = FRC1_CTRL_ENABLE | FRC1_CTRL_AUTOLOAD | FRC1_CTRL_DIV1 | FRC1_CTRL_EDGE_INT;
    running = true;
}

void ICACHE_FLASH_ATTR supply_pwm_stop(void) {
    FRC1_CTRL = 0;
    DPORT_EDGE_INT_EN &= ~EDGE_INT_TIMER1;
    ETS_FRC1_INTR_DISABLE();
    gpio_clear(PIN_SUPPLY_PWM);
    running = false;
}

bool ICACHE_FLASH_ATTR supply_pwm_running(void) { return running; }

// ---- stock on/off sequence ----

static os_timer_t seq_timer;

static void ICACHE_FLASH_ATTR enable_hv(void *arg) {
    (void)arg;
    if (running) gpio_set(PIN_SUPPLY_EN);
}

static void ICACHE_FLASH_ATTR stop_pwm(void *arg) {
    (void)arg;
    supply_pwm_stop();
}

void ICACHE_FLASH_ATTR supply_on(void) {
    os_timer_disarm(&seq_timer);
    supply_pwm_start();
    os_timer_setfn(&seq_timer, enable_hv, NULL);
    os_timer_arm(&seq_timer, 500, 0);
}

void ICACHE_FLASH_ATTR supply_off(void) {
    os_timer_disarm(&seq_timer);
    gpio_clear(PIN_SUPPLY_EN);
    os_timer_setfn(&seq_timer, stop_pwm, NULL);
    os_timer_arm(&seq_timer, 500, 0);
}

// ---- diagnostics ----

void ICACHE_FLASH_ATTR supply_get_stats(supply_stats *out, bool reset_minmax) {
    out->pulses = pulses;
    out->high_min = high_min;
    out->high_max = high_max;
    if (reset_minmax) {
        high_min = 0xFFFFFFFFu;
        high_max = 0;
    }
}

uint32_t ICACHE_FLASH_ATTR supply_high_ticks(void) { return HIGH_TICKS; }
uint32_t ICACHE_FLASH_ATTR supply_period_ticks(void) { return PERIOD_TICKS; }
