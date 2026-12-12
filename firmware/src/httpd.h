// Configuration page on port 80: status and settings, http://openvfd/
//
// No login: on a home network the worst a stranger could do here is change the night hours.
// The security boundary is the OTA update, which is signed (ota.h). A per-boot form token stops
// other websites from submitting the form through the user's browser (CSRF).
#pragma once

void httpd_init(void);
