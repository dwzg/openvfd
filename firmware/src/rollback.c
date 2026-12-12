#include "rollback.h"
#include "settings.h"   // crc32

#include <stddef.h>

#ifdef HOST_TEST
#define ICACHE_FLASH_ATTR
#else
#include "osapi.h"
#include "spi_flash.h"
#include "upgrade.h"
#include "user_interface.h"
#endif

_Static_assert(sizeof(rollback_record) == 16, "rollback_record layout");

bool ICACHE_FLASH_ATTR rollback_record_ok(const rollback_record *r) {
    return r->magic == ROLLBACK_MAGIC && r->crc == crc32(r, offsetof(rollback_record, crc)) &&
           (r->prev_slot == 1 || r->prev_slot == 2) &&
           (r->trial_slot == 1 || r->trial_slot == 2) && r->prev_slot != r->trial_slot;
}

void ICACHE_FLASH_ATTR rollback_record_seal(rollback_record *r, uint8_t prev, uint8_t trial) {
    r->magic = ROLLBACK_MAGIC;
    r->prev_slot = prev;
    r->trial_slot = trial;
    r->pad[0] = r->pad[1] = 0;
    r->crc = crc32(r, offsetof(rollback_record, crc));
    r->attempts = 0xFFFFFFFFu;
}

uint32_t ICACHE_FLASH_ATTR rollback_attempts(uint32_t word) {
    uint32_t n = 0;
    for (int i = 0; i < 32; i++) n += !((word >> i) & 1u);
    return n;
}

uint32_t ICACHE_FLASH_ATTR rollback_next_word(uint32_t word) { return word & (word - 1u); }

rollback_action ICACHE_FLASH_ATTR rollback_decide(const rollback_record *r, uint8_t running) {
    if (!rollback_record_ok(r)) return RB_NONE;
    if (running != r->trial_slot) return RB_STALE;
    const uint32_t n = rollback_attempts(r->attempts);
    if (n > ROLLBACK_MAX_ATTEMPTS) return RB_GIVE_UP;
    return n == ROLLBACK_MAX_ATTEMPTS ? RB_ROLLBACK : RB_COUNT;
}

#ifndef HOST_TEST
static bool trial_active;

static uint8_t ICACHE_FLASH_ATTR running_slot(void) {
    return system_upgrade_userbin_check() == UPGRADE_FW_BIN1 ? 1 : 2;
}

static bool ICACHE_FLASH_ATTR read_record(rollback_record *r) {
    return spi_flash_read(ROLLBACK_SECTOR, (uint32 *)r, sizeof(*r)) == SPI_FLASH_RESULT_OK;
}

static void ICACHE_FLASH_ATTR erase_record(void) {
    spi_flash_erase_sector((uint16)(ROLLBACK_SECTOR / 4096));
}

void ICACHE_FLASH_ATTR rollback_boot_check(void) {
    rollback_record r;
    if (!read_record(&r)) return;
    const uint8_t running = running_slot();
    switch (rollback_decide(&r, running)) {
        case RB_NONE:
            return;
        case RB_STALE:
            os_printf("rollback: running slot %u, stale trial record for slot %u removed\n",
                      running, r.trial_slot);
            erase_record();
            return;
        case RB_GIVE_UP:
            // Never loop on a switch that does not work: keep running this slot.
            os_printf("rollback: switch back to slot %u did not happen, keeping slot %u\n",
                      r.prev_slot, running);
            erase_record();
            return;
        case RB_COUNT: {
            uint32 next = rollback_next_word(r.attempts);
            spi_flash_write(ROLLBACK_SECTOR + offsetof(rollback_record, attempts), &next, 4);
            trial_active = true;
            os_printf("rollback: trial of slot %u, start %u of %u\n", running,
                      rollback_attempts(next), ROLLBACK_MAX_ATTEMPTS);
            return;
        }
        case RB_ROLLBACK:
            os_printf("rollback: slot %u failed %u starts, back to slot %u\n", running,
                      rollback_attempts(r.attempts), r.prev_slot);
            {
                // Mark the switch as tried: if this slot starts again anyway, RB_GIVE_UP.
                // Otherwise the record is stale at the next start (slot prev) and removed.
                uint32 next = rollback_next_word(r.attempts);
                spi_flash_write(ROLLBACK_SECTOR + offsetof(rollback_record, attempts), &next, 4);
            }
            system_upgrade_flag_set(UPGRADE_FLAG_FINISH);
            system_upgrade_reboot();
            while (1) {
            }
    }
}

bool ICACHE_FLASH_ATTR rollback_trial_active(void) { return trial_active; }

bool ICACHE_FLASH_ATTR rollback_begin(uint8_t prev_slot, uint8_t trial_slot) {
    rollback_record r;
    rollback_record_seal(&r, prev_slot, trial_slot);
    if (spi_flash_erase_sector((uint16)(ROLLBACK_SECTOR / 4096)) != SPI_FLASH_RESULT_OK ||
        spi_flash_write(ROLLBACK_SECTOR, (uint32 *)&r, sizeof(r)) != SPI_FLASH_RESULT_OK) {
        return false;
    }
    rollback_record check;
    return read_record(&check) && rollback_record_ok(&check) && check.attempts == 0xFFFFFFFFu;
}

void ICACHE_FLASH_ATTR rollback_confirm(void) {
    if (!trial_active) return;
    erase_record();
    trial_active = false;
    os_printf("rollback: update confirmed, slot %u is now the good one\n", running_slot());
}
#endif
