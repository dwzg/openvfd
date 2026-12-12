// HTTP request parsing helpers without hardware access (host-tested). Requests are plain byte
// buffers, not necessarily NUL-terminated; all lookups are bounded by the given length.
#pragma once
#ifdef HOST_TEST
#include <stdbool.h>
#else
#include "c_types.h"
#endif
#include <stddef.h>
#include <stdint.h>

// Length of the header block including the blank line, or 0 if it is not complete yet.
uint32_t http_header_end(const char *req, uint32_t len);

// Copies the value of header `name` (case-insensitive) into out (NUL-terminated, truncated).
bool http_header(const char *req, uint32_t hdr_len, const char *name, char *out, uint32_t out_len);

// Content-Length, or 0 if absent or invalid.
uint32_t http_content_length(const char *req, uint32_t hdr_len);

// Form field `key` from an application/x-www-form-urlencoded body.
bool http_form_str(const char *body, uint32_t len, const char *key, char *out, uint32_t out_len);
bool http_form_int(const char *body, uint32_t len, const char *key, int32_t min, int32_t max,
                   int32_t *out);
