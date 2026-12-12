// Authenticated over-the-air update, TCP port OTA_PORT. Protocol (all integers little endian):
//
//   clock -> host  hello:  "OVFD" | u8 version=1 | u8 running slot (1|2) | u32 max image size
//                          | 16-byte random nonce                                    (26 bytes)
//   host -> clock  header: "OVFD" | u8 target slot | u32 image length | 32-byte MAC   (41 bytes)
//                  then the image (esptool V2 image linked for the target slot)
//   clock -> host  one text line "OK ..." or "ERR ...", then the clock closes the connection
//
//   MAC = HMAC-SHA256(OTA key, nonce | target slot | image length | image)
//
// The nonce makes every session's MAC unique (no replay). The image goes to the slot that is
// not running; the boot flag is switched only after the MAC matched and a read-back of the
// flash reproduced the same hash. Anything else leaves the running firmware untouched.
#pragma once

#define OTA_PORT 8266

void ota_init(void);
