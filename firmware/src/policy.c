#include "policy.h"

#ifdef HOST_TEST
#define ICACHE_FLASH_ATTR
#endif

bool ICACHE_FLASH_ATTR night_window(int hour, int off_hour, int on_hour) {
    if (off_hour == on_hour) return false;
    if (off_hour < on_hour) return hour >= off_hour && hour < on_hour;
    return hour >= off_hour || hour < on_hour;
}

uint8_t ICACHE_FLASH_ATTR brightness_level(uint8_t cur, uint32_t adc, uint32_t step,
                                           uint32_t hyst) {
    if (cur > 7) cur = 7;
    while (cur < 7 && adc >= (cur + 1u) * step + hyst) cur++;
    while (cur > 0 && adc + hyst < cur * step) cur--;
    return cur;
}

void ICACHE_FLASH_ATTR tube_policy_update(tube_policy *p, bool night, uint32_t now_ms) {
    if (night != p->night) {
        p->night = night;
        p->user_off = false;
        p->waking = false;
    }
    if (p->waking && (int32_t)(now_ms - p->wake_until_ms) >= 0) p->waking = false;
}

void ICACHE_FLASH_ATTR tube_policy_key(tube_policy *p, uint32_t now_ms, uint32_t wake_ms) {
    if (!p->night) {
        p->user_off = !p->user_off;
    } else if (p->waking) {
        p->waking = false;
    } else {
        p->waking = true;
        p->wake_until_ms = now_ms + wake_ms;
    }
}

bool ICACHE_FLASH_ATTR tube_policy_on(const tube_policy *p) {
    return p->night ? p->waking : !p->user_off;
}
