#include "http_util.h"

#ifdef HOST_TEST
#define ICACHE_FLASH_ATTR
#endif

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static uint32_t str_len(const char *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

uint32_t ICACHE_FLASH_ATTR http_header_end(const char *req, uint32_t len) {
    for (uint32_t i = 0; i + 3 < len; i++) {
        if (req[i] == '\r' && req[i + 1] == '\n' && req[i + 2] == '\r' && req[i + 3] == '\n') {
            return i + 4;
        }
    }
    return 0;
}

bool ICACHE_FLASH_ATTR http_header(const char *req, uint32_t hdr_len, const char *name, char *out,
                                   uint32_t out_len) {
    const uint32_t name_len = str_len(name);
    uint32_t i = 0;
    while (i < hdr_len && req[i] != '\n') i++;   // skip the request line
    while (++i < hdr_len) {
        // i is at the start of a header line
        uint32_t j = 0;
        while (j < name_len && i + j < hdr_len && lower(req[i + j]) == lower(name[j])) j++;
        if (j == name_len && i + j < hdr_len && req[i + j] == ':') {
            uint32_t v = i + j + 1;
            while (v < hdr_len && (req[v] == ' ' || req[v] == '\t')) v++;
            uint32_t n = 0;
            while (v < hdr_len && req[v] != '\r' && req[v] != '\n' && n + 1 < out_len) {
                out[n++] = req[v++];
            }
            if (out_len) out[n] = '\0';
            return true;
        }
        while (i < hdr_len && req[i] != '\n') i++;
    }
    return false;
}

uint32_t ICACHE_FLASH_ATTR http_content_length(const char *req, uint32_t hdr_len) {
    char v[12];
    if (!http_header(req, hdr_len, "Content-Length", v, sizeof(v))) return 0;
    uint32_t n = 0;
    for (const char *p = v; *p; p++) {
        if (*p < '0' || *p > '9' || n > 100000) return 0;
        n = n * 10 + (uint32_t)(*p - '0');
    }
    return n;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = lower(c);
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool ICACHE_FLASH_ATTR http_form_str(const char *body, uint32_t len, const char *key, char *out,
                                     uint32_t out_len) {
    const uint32_t key_len = str_len(key);
    uint32_t i = 0;
    while (i < len) {
        uint32_t end = i;
        while (end < len && body[end] != '&') end++;
        if (end - i > key_len && body[i + key_len] == '=') {
            uint32_t k = 0;
            while (k < key_len && body[i + k] == key[k]) k++;
            if (k == key_len) {
                uint32_t n = 0;
                for (uint32_t p = i + key_len + 1; p < end; p++) {
                    char c = body[p];
                    if (c == '+') {
                        c = ' ';
                    } else if (c == '%') {
                        if (p + 2 >= end) return false;   // needs two hex digits before `end`
                        const int hi = hexval(body[p + 1]);
                        const int lo = hexval(body[p + 2]);
                        if (hi < 0 || lo < 0) return false;
                        c = (char)(hi << 4 | lo);
                        p += 2;
                    }
                    if (n + 1 >= out_len) return false;   // too long: reject, do not truncate
                    out[n++] = c;
                }
                out[n] = '\0';
                return true;
            }
        } else if (end - i == key_len) {
            uint32_t k = 0;
            while (k < key_len && body[i + k] == key[k]) k++;
            if (k == key_len && out_len) {   // "key" without "=": empty value
                out[0] = '\0';
                return true;
            }
        }
        i = end + 1;
    }
    return false;
}

bool ICACHE_FLASH_ATTR http_form_int(const char *body, uint32_t len, const char *key, int32_t min,
                                     int32_t max, int32_t *out) {
    char v[12];
    if (!http_form_str(body, len, key, v, sizeof(v)) || !v[0]) return false;
    int32_t n = 0;
    for (const char *p = v; *p; p++) {
        if (*p < '0' || *p > '9' || n > 100000000) return false;
        n = n * 10 + (*p - '0');
    }
    if (n < min || n > max) return false;
    *out = n;
    return true;
}
