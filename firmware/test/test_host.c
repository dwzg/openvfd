// Host-side tests for the pure-logic modules. Built and run by `make test` with the host compiler.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/tz_zones.h"   // TZ_ZONE_COUNT (the table itself is in tz_zones.c)

#include "../src/http_util.h"
#include "../src/policy.h"
#include "../src/rollback.h"
#include "../src/settings.h"
#include "../src/rtc.h"
#include "../src/sha256.h"
#include "../src/tz.h"
#include "rtc_vectors.h"
#include "sha_vectors.h"
#include "tz_vectors.h"
#include "tz_zone_vectors.h"
#include "../src/tz_zones_api.h"

static int failures;

#define CHECK(cond, ...)                         \
    do {                                         \
        if (!(cond)) {                           \
            if (failures++ < 20) {               \
                printf("FAIL: " __VA_ARGS__);    \
                printf("\n");                    \
            }                                    \
        }                                        \
    } while (0)

static void test_tz(void) {
    tz_rule berlin;
    CHECK(tz_parse("CET-1CEST,M3.5.0,M10.5.0/3", &berlin), "parse Berlin");
    const size_t n = sizeof(VEC) / sizeof(VEC[0]);
    for (size_t i = 0; i < n; i++) {
        local_time lt;
        tz_local(VEC[i].utc, &berlin, &lt);
        CHECK(lt.year == VEC[i].y && lt.month == VEC[i].mo && lt.day == VEC[i].d &&
                  lt.hour == VEC[i].h && lt.minute == VEC[i].mi && lt.second == VEC[i].s &&
                  lt.wday == VEC[i].wd && lt.dst == VEC[i].dst,
              "utc %u: got %04d-%02d-%02d %02d:%02d:%02d wd%d dst%d, want %04d-%02d-%02d "
              "%02d:%02d:%02d wd%d dst%d",
              VEC[i].utc, lt.year, lt.month, lt.day, lt.hour, lt.minute, lt.second, lt.wday,
              lt.dst, VEC[i].y, VEC[i].mo, VEC[i].d, VEC[i].h, VEC[i].mi, VEC[i].s, VEC[i].wd,
              VEC[i].dst);
    }
    printf("tz: %zu Europe/Berlin vectors 1996-2099\n", n);

    // Every zone of the page's list against Python's zoneinfo, 2027-2037.
    const size_t m = sizeof(ZVEC) / sizeof(ZVEC[0]);
    uint32_t zone_idx = 0xFFFFFFFF;
    tz_rule rule;
    char name[TZ_NAME_MAX], posix[TZ_POSIX_MAX];
    for (size_t i = 0; i < m; i++) {
        if (ZVEC[i].zone != zone_idx) {
            zone_idx = ZVEC[i].zone;
            CHECK(tz_zone_at(zone_idx, name, sizeof(name), posix, sizeof(posix)), "zone %u", zone_idx);
            CHECK(tz_parse(posix, &rule), "parse %s: %s", name, posix);
        }
        local_time lt;
        tz_local(ZVEC[i].utc, &rule, &lt);
        CHECK(lt.year == ZVEC[i].y && lt.month == ZVEC[i].mo && lt.day == ZVEC[i].d &&
                  lt.hour == ZVEC[i].h && lt.minute == ZVEC[i].mi && lt.second == ZVEC[i].s &&
                  lt.wday == ZVEC[i].wd && strcmp(lt.abbr, ZVEC[i].abbr) == 0,
              "%s utc %u: got %04d-%02d-%02d %02d:%02d:%02d %s, want %04d-%02d-%02d %02d:%02d:%02d %s",
              name, ZVEC[i].utc, lt.year, lt.month, lt.day, lt.hour, lt.minute, lt.second, lt.abbr,
              ZVEC[i].y, ZVEC[i].mo, ZVEC[i].d, ZVEC[i].h, ZVEC[i].mi, ZVEC[i].s, ZVEC[i].abbr);
    }
    printf("tz: %zu vectors in %u zones 2027-2037\n", m, zone_idx + 1);

    CHECK(tz_zone_find("Europe/Berlin", posix, sizeof(posix)) &&
              strcmp(posix, "CET-1CEST,M3.5.0,M10.5.0/3") == 0, "find Berlin");
    CHECK(!tz_zone_find("Europe/Berli", posix, sizeof(posix)), "prefix is not a zone");
    CHECK(!tz_zone_find("Europe/Berlin2", posix, sizeof(posix)), "longer name is not a zone");
    CHECK(!tz_zone_find("Europe/Berlin", posix, 8), "too small buffer");
    CHECK(!tz_zone_at(TZ_ZONE_COUNT, name, sizeof(name), posix, sizeof(posix)), "past end");

    static const char *const good[] = {
        "UTC0", "<+0545>-5:45", "EST5EDT,M3.2.0,M11.1.0", "IST-1GMT0,M10.5.0,M3.5.0/1",
        "<-02>2<-01>,M3.5.0/-1,M10.5.0/0", "AAA3BBB,J60/2,J300/2", "AAA3BBB,59,300",
        "AAA-10BBB-11:30,M10.1.0,M4.1.0/3", "XXX+3:30:15", "<-04>4<-03>,M9.1.6/24,M4.1.6/24",
        "AAA0BBB,M3.5.0/167,M10.5.0/-167",
    };
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        CHECK(tz_parse(good[i], &rule), "should parse: %s", good[i]);
    }
    static const char *const bad[] = {
        "", "CE-1", "CET", "CET-25", "CET-1CEST", "CET-1CEST,M3.5.0", "CET-1CEST,M13.5.0,M10.5.0",
        "CET-1CEST,M3.6.0,M10.5.0", "CET-1CEST,M3.5.7,M10.5.0", "CET-1CEST,M3.0.0,M10.5.0",
        "CET-1CEST,J0,J300", "CET-1CEST,366,300", "CET-1CEST,M3.5.0/168,M10.5.0",
        "CET-1:60", "<+05", "<+0>-5", "CET-1 ", "CET-1CEST,M3.5.0,M10.5.0,", "CETTTTTT-1",
        "CET-1CEST,M3.5.0,M10.5.0/3x",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(!tz_parse(bad[i], &rule), "should not parse: \"%s\"", bad[i]);
    }
    // Julian forms: J60 is March 1 in every year, 59 is March 1 only in a leap year.
    tz_rule j;
    local_time lt;
    tz_parse("AAA0BBB,J60/0,J61/0", &j);
    tz_local(1709251200u, &j, &lt);   // 2024-03-01 00:00 UTC (leap year)
    CHECK(lt.dst && lt.hour == 1, "J60 in a leap year is March 1");
    tz_parse("AAA0BBB,59/0,60/0", &j);   // zero-based, leap day counted: 59 = February 29
    tz_local(1709164800u, &j, &lt);       // 2024-02-29 00:00 UTC
    CHECK(lt.dst, "day 59 in a leap year is February 29");
    tz_local(1709251200u, &j, &lt);       // 2024-03-01 00:00 UTC
    CHECK(!lt.dst, "day 60 in a leap year is March 1");
}

static void test_civil_roundtrip(void) {
    for (int32_t days = -1000; days < 60000; days++) {
        int y, m, d;
        tz_civil_from_days(days, &y, &m, &d);
        CHECK(tz_days_from_civil(y, m, d) == days, "civil roundtrip failed at day %d", days);
    }
}

static uint8_t pattern(size_t i) { return (uint8_t)((i * 131 + 7) & 0xFF); }

// Feed the message in pseudo-random chunk sizes to exercise the block buffering.
static void feed(void (*upd)(void *, const void *, size_t), void *ctx, size_t n) {
    static uint8_t buf[100003];
    for (size_t i = 0; i < n; i++) buf[i] = pattern(i);
    uint32_t seed = (uint32_t)n * 2654435761u + 1;
    size_t off = 0;
    while (off < n) {
        seed = seed * 1103515245u + 12345u;
        size_t chunk = 1 + (seed >> 16) % 130;
        if (chunk > n - off) chunk = n - off;
        upd(ctx, buf + off, chunk);
        off += chunk;
    }
}
static void sha_upd(void *c, const void *d, size_t n) { sha256_update(c, d, n); }
static void hmac_upd(void *c, const void *d, size_t n) { hmac_sha256_update(c, d, n); }

static void test_sha256(void) {
    const size_t n = sizeof(SHA_LENGTHS) / sizeof(SHA_LENGTHS[0]);
    for (size_t i = 0; i < n; i++) {
        sha256_ctx c;
        uint8_t out[32];
        sha256_init(&c);
        feed(sha_upd, &c, SHA_LENGTHS[i]);
        sha256_final(&c, out);
        CHECK(ct_equal(out, SHA_DIGESTS[i], 32), "sha256 length %u", SHA_LENGTHS[i]);
    }
    const size_t m = sizeof(HMAC_VEC) / sizeof(HMAC_VEC[0]);
    for (size_t i = 0; i < m; i++) {
        hmac_sha256_ctx h;
        uint8_t out[32];
        hmac_sha256_init(&h, HMAC_VEC[i].key, HMAC_VEC[i].key_len);
        feed(hmac_upd, &h, HMAC_VEC[i].msg_len);
        hmac_sha256_final(&h, out);
        CHECK(ct_equal(out, HMAC_VEC[i].mac, 32), "hmac key %u msg %u", HMAC_VEC[i].key_len,
              HMAC_VEC[i].msg_len);
    }
    uint8_t a[4] = {1, 2, 3, 4}, b[4] = {1, 2, 3, 5};
    CHECK(ct_equal(a, a, 4) && !ct_equal(a, b, 4), "ct_equal");
    printf("sha256: %zu digests, %zu hmacs\n", n, m);
}

static void test_rtc(void) {
    const size_t n = sizeof(RTC_VEC) / sizeof(RTC_VEC[0]);
    for (size_t i = 0; i < n; i++) {
        uint8_t r[7];
        rtc_encode(RTC_VEC[i].utc, r);
        CHECK(memcmp(r, RTC_VEC[i].r, 7) == 0, "rtc_encode %u", RTC_VEC[i].utc);
        uint32_t back = 0;
        CHECK(rtc_decode(RTC_VEC[i].r, &back) && back == RTC_VEC[i].utc, "rtc_decode %u -> %u",
              RTC_VEC[i].utc, back);
    }
    // Invalid register images must be rejected: non-BCD, out of range, impossible dates.
    static const uint8_t bad[][7] = {
        {0x60, 0x00, 0x00, 1, 0x01, 0x01, 0x26},   // second 60
        {0x00, 0x5A, 0x00, 1, 0x01, 0x01, 0x26},   // non-BCD minute
        {0x00, 0x00, 0x24, 1, 0x01, 0x01, 0x26},   // hour 24
        {0x00, 0x00, 0x00, 1, 0x00, 0x01, 0x26},   // day 0
        {0x00, 0x00, 0x00, 1, 0x01, 0x13, 0x26},   // month 13
        {0x00, 0x00, 0x00, 1, 0x01, 0x00, 0x26},   // month 0
        {0x00, 0x00, 0x00, 1, 0x30, 0x02, 0x24},   // Feb 30
        {0x00, 0x00, 0x00, 1, 0x29, 0x02, 0x26},   // Feb 29 in a non-leap year
        {0x00, 0x00, 0x00, 1, 0x31, 0x04, 0x26},   // Apr 31
        {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF},
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        uint32_t t;
        CHECK(!rtc_decode(bad[i], &t), "rtc_decode accepted bad image %zu", i);
    }
    uint32_t t;
    static const uint8_t leap[7] = {0x00, 0x00, 0x00, 1, 0x29, 0x02, 0x24};
    CHECK(rtc_decode(leap, &t), "rtc_decode rejected 2024-02-29");
    printf("rtc: %zu vectors, %zu invalid images\n", n, sizeof(bad) / sizeof(bad[0]));
}

static void test_policy(void) {
    // night window 0..6, 22..6 (wrapping), disabled
    for (int h = 0; h < 24; h++) {
        CHECK(night_window(h, 0, 6) == (h < 6), "night 0-6 hour %d", h);
        CHECK(night_window(h, 22, 6) == (h >= 22 || h < 6), "night 22-6 hour %d", h);
        CHECK(!night_window(h, 5, 5), "night disabled hour %d", h);
    }
    // brightness: stock mapping without hysteresis, monotonic, no flapping at a boundary
    for (uint32_t a = 0; a < 1024; a++) {
        const uint8_t want = a / 50 > 7 ? 7 : (uint8_t)(a / 50);
        CHECK(brightness_level(0, a, 50, 0) == want, "brightness from 0 at %u", a);
        CHECK(brightness_level(7, a, 50, 0) == want, "brightness from 7 at %u", a);
    }
    CHECK(brightness_level(2, 155, 50, 8) == 2, "hyst: 155 stays at 2");
    CHECK(brightness_level(2, 158, 50, 8) == 3, "hyst: 158 goes to 3");
    CHECK(brightness_level(3, 143, 50, 8) == 3, "hyst: 143 stays at 3");
    CHECK(brightness_level(3, 141, 50, 8) == 2, "hyst: 141 goes to 2");
    CHECK(brightness_level(0, 1023, 50, 8) == 7 && brightness_level(7, 0, 50, 8) == 0, "range");
    uint8_t lvl = 0;
    for (uint32_t a = 145; a < 156; a++) {   // wobble around the 2/3 boundary at 150
        lvl = brightness_level(lvl, a, 50, 8);
        if (a == 145) lvl = 2;
        CHECK(lvl == 2, "hyst wobble at %u", a);
    }

    tube_policy p = {0};
    tube_policy_update(&p, false, 0);
    CHECK(tube_policy_on(&p), "day: on");
    tube_policy_key(&p, 0, 30000);
    CHECK(!tube_policy_on(&p), "day: key -> off");
    tube_policy_update(&p, true, 1000);
    CHECK(!tube_policy_on(&p), "night: off");
    tube_policy_key(&p, 2000, 30000);
    CHECK(tube_policy_on(&p), "night: key -> wake");
    tube_policy_update(&p, true, 31999);
    CHECK(tube_policy_on(&p), "night: still awake at 29.999 s");
    tube_policy_update(&p, true, 32000);
    CHECK(!tube_policy_on(&p), "night: wake over at 30 s");
    tube_policy_key(&p, 40000, 30000);
    tube_policy_key(&p, 41000, 30000);
    CHECK(!tube_policy_on(&p), "night: second key ends wake");
    tube_policy_key(&p, 50000, 30000);
    tube_policy_update(&p, false, 51000);
    CHECK(tube_policy_on(&p), "morning: on, wake state cleared");
    tube_policy_key(&p, 0xFFFFF000u, 30000);   // wake across the 32-bit wrap: not used by day
    tube_policy_update(&p, true, 0xFFFFF100u);
    tube_policy_key(&p, 0xFFFFF100u, 30000);
    tube_policy_update(&p, true, 0x00001000u);
    CHECK(tube_policy_on(&p), "wake across ms wrap still on");
    tube_policy_update(&p, true, 0x00007000u);
    CHECK(!tube_policy_on(&p), "wake across ms wrap ends");
    printf("policy: ok\n");
}

static void test_http(void) {
    static const char req[] =
        "POST /settings HTTP/1.1\r\nHost: openvfd\r\ncontent-length: 27\r\n"
        "X-Empty:\r\n\r\n"
        "night_off=23&token=ab%2Bc&x";
    const uint32_t len = sizeof(req) - 1;
    const uint32_t hdr = http_header_end(req, len);
    CHECK(hdr > 0 && memcmp(req + hdr, "night_off", 9) == 0, "header end");
    CHECK(http_header_end(req, hdr - 1) == 0, "incomplete header");
    char v[64];
    CHECK(http_header(req, hdr, "Host", v, sizeof(v)) && strcmp(v, "openvfd") == 0, "Host");
    CHECK(http_header(req, hdr, "CONTENT-LENGTH", v, sizeof(v)) && strcmp(v, "27") == 0, "case");
    CHECK(http_header(req, hdr, "X-Empty", v, sizeof(v)) && v[0] == 0, "empty header");
    CHECK(!http_header(req, hdr, "Cookie", v, sizeof(v)), "missing header");
    CHECK(!http_header(req, hdr, "Hos", v, sizeof(v)), "prefix is not a match");
    CHECK(http_header(req, hdr, "Host", v, 4) && strcmp(v, "ope") == 0, "truncated value");
    CHECK(http_content_length(req, hdr) == 27, "content length");

    const char *body = req + hdr;
    const uint32_t blen = len - hdr;
    int32_t n;
    CHECK(http_form_int(body, blen, "night_off", 0, 23, &n) && n == 23, "form int");
    CHECK(!http_form_int(body, blen, "night_off", 0, 22, &n), "form int range");
    CHECK(!http_form_int(body, blen, "night", 0, 99, &n), "form key prefix");
    CHECK(http_form_str(body, blen, "token", v, sizeof(v)) && strcmp(v, "ab+c") == 0, "urldecode");
    CHECK(http_form_str(body, blen, "x", v, sizeof(v)) && v[0] == 0, "key without value");
    CHECK(!http_form_str(body, blen, "token", v, 4), "too long is rejected");
    static const char bad1[] = "a=%4", bad2[] = "a=%zz", bad3[] = "a=12x", ok1[] = "a=%41+b";
    CHECK(!http_form_str(bad1, 4, "a", v, sizeof(v)), "truncated escape");
    CHECK(!http_form_str(bad2, 5, "a", v, sizeof(v)), "bad escape");
    CHECK(!http_form_int(bad3, 5, "a", 0, 99, &n), "non-digit int");
    CHECK(http_form_str(ok1, 7, "a", v, sizeof(v)) && strcmp(v, "A b") == 0, "escape and plus");

    printf("http: ok\n");
}

static void test_settings(void) {
    settings_t s;
    settings_defaults(&s);
    CHECK(settings_valid(&s), "defaults valid");
    settings_t t = s;
    t.night_off_hour = 24;
    CHECK(!settings_valid(&t), "hour 24 invalid");
    t = s;
    t.brightness_fixed = 8;
    CHECK(!settings_valid(&t), "level 8 invalid");
    t = s;
    t.brightness_step = 5;
    CHECK(!settings_valid(&t), "step 5 invalid");
    CHECK(crc32("123456789", 9) == 0xCBF43926u, "crc32 check value");
    settings_record r;
    memset(&r, 0, sizeof(r));
    r.seq = 7;
    r.s = s;
    settings_record_seal(&r);
    CHECK(settings_record_ok(&r), "sealed record ok");
    r.s.night_wake_s ^= 1;
    CHECK(!settings_record_ok(&r), "bit flip detected");
    r.s.night_wake_s ^= 1;
    r.magic ^= 1;
    CHECK(!settings_record_ok(&r), "bad magic");
    memset(&r, 0xFF, sizeof(r));
    CHECK(!settings_record_ok(&r), "erased flash is not a record");
    t = s;
    strcpy(t.tz_posix, "CET-1CEST");
    CHECK(!settings_valid(&t), "invalid POSIX rule rejected");
    t = s;
    memset(t.tz_name, 'A', sizeof(t.tz_name));
    CHECK(!settings_valid(&t), "unterminated zone name rejected");

    settings_record_v1 v1;
    memset(&v1, 0, sizeof(v1));
    v1.magic = SETTINGS_MAGIC_V1;
    v1.seq = 3;
    const uint8_t old_s[8] = {22, 7, 45, 0, 5, 60, 0, 0};   // night 22-07, wake 45, level 5
    memcpy(v1.s, old_s, 8);
    v1.crc = crc32(&v1, 28);
    settings_t mig;
    CHECK(settings_migrate_v1(&v1, &mig) && mig.night_off_hour == 22 && mig.night_on_hour == 7 &&
              mig.night_wake_s == 45 && mig.brightness_fixed == 5 && mig.brightness_step == 60 &&
              mig.show_seconds == 0 && strcmp(mig.tz_name, "Europe/Berlin") == 0,
          "v1 migration keeps settings, adds default zone");
    v1.crc ^= 1;
    CHECK(!settings_migrate_v1(&v1, &mig), "v1 with bad CRC not migrated");
    printf("settings: ok\n");
}

static void test_rollback(void) {
    rollback_record r;
    rollback_record_seal(&r, 1, 2);
    CHECK(rollback_record_ok(&r), "sealed record ok");
    CHECK(rollback_decide(&r, 1) == RB_STALE, "running prev slot: stale");
    // Attempts: 0 -> COUNT, 1 -> COUNT, 2 -> COUNT, 3 -> ROLLBACK, 4 -> GIVE_UP
    const rollback_action want[] = {RB_COUNT, RB_COUNT, RB_COUNT, RB_ROLLBACK, RB_GIVE_UP,
                                    RB_GIVE_UP};
    for (int i = 0; i < 6; i++) {
        CHECK(rollback_attempts(r.attempts) == (uint32_t)i, "attempts %d", i);
        CHECK(rollback_decide(&r, 2) == want[i], "decide after %d starts", i);
        const uint32_t next = rollback_next_word(r.attempts);
        CHECK((next & ~r.attempts) == 0, "only clears bits (no erase needed)");
        r.attempts = next;
    }
    CHECK(rollback_record_ok(&r), "attempt word is outside the CRC");
    rollback_record_seal(&r, 2, 1);
    CHECK(rollback_decide(&r, 1) == RB_COUNT && rollback_decide(&r, 2) == RB_STALE, "2 -> 1");
    r.trial_slot = 2;
    CHECK(!rollback_record_ok(&r), "tampered slot fails CRC");
    rollback_record_seal(&r, 1, 1);
    CHECK(!rollback_record_ok(&r), "same slot twice is invalid");
    memset(&r, 0xFF, sizeof(r));
    CHECK(rollback_decide(&r, 1) == RB_NONE, "erased sector: no trial");
    CHECK(rollback_attempts(0) == 32 && rollback_next_word(0) == 0, "exhausted word stays 0");
    printf("rollback: ok\n");
}

int main(void) {
    test_rollback();
    test_http();
    test_settings();
    test_policy();
    test_rtc();
    test_sha256();
    test_tz();
    test_civil_roundtrip();
    if (failures) {
        printf("%d failure(s)\n", failures);
        return EXIT_FAILURE;
    }
    printf("all host tests passed\n");
    return EXIT_SUCCESS;
}
