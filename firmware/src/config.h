// Compile-time configuration. The night and brightness values are defaults: they can be
// changed on the configuration page (http://openvfd/) and are then kept in flash.
#pragma once

#define TZ_STD_OFFSET_S 3600   // Europe/Berlin: CET = UTC+1, CEST = UTC+2 (EU rule in tz.c)

// Night: tube supply off from NIGHT_OFF_HOUR:00 to NIGHT_ON_HOUR:00 local time (saves the tube).
// Equal values disable it. A Key1 press during the night shows the time for NIGHT_WAKE_S.
#define NIGHT_OFF_HOUR 0
#define NIGHT_ON_HOUR  6
#define NIGHT_WAKE_S   30

// Display brightness from the light sensor: level = adc / BRIGHTNESS_STEP, 0..7 (stock: 50),
// changed only when the reading passes a step boundary by BRIGHTNESS_HYST.
#define BRIGHTNESS_STEP 50
#define BRIGHTNESS_HYST 8
