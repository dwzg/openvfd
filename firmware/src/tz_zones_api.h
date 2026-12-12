// Lookup in the generated time zone list (tz_zones.h, kept in flash).
#pragma once
#ifdef HOST_TEST
#include <stdbool.h>
#else
#include "c_types.h"
#endif
#include <stdint.h>

#define TZ_NAME_MAX  32   // incl. NUL
#define TZ_POSIX_MAX 48   // incl. NUL

// Zone number `index` (0-based); false past the end or if a buffer is too small.
bool tz_zone_at(uint32_t index, char *name, uint32_t name_len, char *posix, uint32_t posix_len);
// POSIX rule of the zone called `name`; false if it is not in the list.
bool tz_zone_find(const char *name, char *posix, uint32_t posix_len);
