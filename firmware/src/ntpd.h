// NTP server on UDP port 123, switched on the configuration page.
//
// Serves the RTC's time. The answers carry its error bound, which grows since the last sync, so
// clients can drop the clock during a long outage. Without a valid time they say so.
#pragma once

void ntpd_apply(void);   // starts or stops the server according to settings.ntp_server
