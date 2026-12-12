// WiFi station (WPA2 only) and SNTP via the NONOS SDK.
#pragma once
#include "c_types.h"
#include <stdint.h>

void net_init(void);            // call from user_init()
bool net_has_ip(void);
uint32_t net_utc(void);         // seconds since 1970 UTC, 0 until the first SNTP answer
