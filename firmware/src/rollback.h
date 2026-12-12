// Trial boot after an OTA update (concept: docs/ota-rollback.md).
//
// Before switching slots, the OTA code writes a trial record {previous slot, trial slot} to
// flash. Every start of the trial slot clears one bit of the record's attempt word (flash
// bits go 1 -> 0 without an erase, so this is a single power-safe word write). The firmware
// confirms the update once it is healthy, which deletes the record. A trial slot that started
// ROLLBACK_MAX_ATTEMPTS times without confirming switches back to the previous slot.
#pragma once
#ifdef HOST_TEST
#include <stdbool.h>
#else
#include "c_types.h"
#endif
#include <stdint.h>

#define ROLLBACK_SECTOR        0xF8000u
#define ROLLBACK_MAX_ATTEMPTS  3
#define ROLLBACK_HEALTHY_MS    (2 * 60 * 1000u)    // up this long with WiFi: confirmed
#ifndef ROLLBACK_GIVE_UP_MS                        // fault-test builds shorten it
#define ROLLBACK_GIVE_UP_MS    (10 * 60 * 1000u)   // not healthy by then: restart (one attempt)
#endif

typedef struct {
    uint32_t magic;
    uint8_t prev_slot;     // 1 or 2
    uint8_t trial_slot;    // 1 or 2
    uint8_t pad[2];
    uint32_t crc;          // CRC-32 over magic, slots, pad
    uint32_t attempts;     // starts as 0xFFFFFFFF, one bit cleared per start
} rollback_record;

#define ROLLBACK_MAGIC 0x5446564Fu   // "OVFT"

typedef enum {
    RB_NONE,        // no trial: normal start
    RB_COUNT,       // trial slot starting: count this attempt and run
    RB_ROLLBACK,    // trial slot used up its attempts: switch back
    RB_STALE,       // record does not concern the running slot (rolled back): delete it
    RB_GIVE_UP,     // a switch back was tried but this slot still runs: delete, run normally
} rollback_action;

bool rollback_record_ok(const rollback_record *r);
void rollback_record_seal(rollback_record *r, uint8_t prev_slot, uint8_t trial_slot);
uint32_t rollback_attempts(uint32_t word);     // number of cleared bits
uint32_t rollback_next_word(uint32_t word);    // clears the lowest set bit
rollback_action rollback_decide(const rollback_record *r, uint8_t running_slot);

#ifndef HOST_TEST
// Called first in user_init(). Counts the attempt or switches back (does not return then).
void rollback_boot_check(void);
bool rollback_trial_active(void);              // running an unconfirmed update
bool rollback_begin(uint8_t prev_slot, uint8_t trial_slot);   // OTA: before the switch
void rollback_confirm(void);
#endif
