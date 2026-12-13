// WiFi station (WPA2 only).
#pragma once
#include "c_types.h"

void net_init(void);            // call from user_init()
bool net_has_ip(void);
