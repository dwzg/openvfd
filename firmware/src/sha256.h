// SHA-256 (FIPS 180-4) and HMAC-SHA256 (RFC 2104), incremental, no dependencies.
// Own implementation instead of the SDK's libcrypto: that one has no header and an
// undocumented ABI, and this one is tested on the host against Python's hashlib/hmac.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define SHA256_DIGEST_SIZE 32
#define SHA256_BLOCK_SIZE  64

typedef struct {
    uint32_t state[8];
    uint64_t length;            // bytes processed
    uint8_t buf[SHA256_BLOCK_SIZE];
    uint32_t buflen;
} sha256_ctx;

void sha256_init(sha256_ctx *c);
void sha256_update(sha256_ctx *c, const void *data, size_t len);
void sha256_final(sha256_ctx *c, uint8_t out[SHA256_DIGEST_SIZE]);

typedef struct {
    sha256_ctx inner;
    uint8_t opad_key[SHA256_BLOCK_SIZE];
} hmac_sha256_ctx;

// key_len <= 64 (longer keys are not needed here and are rejected by returning early).
void hmac_sha256_init(hmac_sha256_ctx *h, const uint8_t *key, size_t key_len);
void hmac_sha256_update(hmac_sha256_ctx *h, const void *data, size_t len);
void hmac_sha256_final(hmac_sha256_ctx *h, uint8_t out[SHA256_DIGEST_SIZE]);

// Constant-time comparison; returns 1 if equal.
int ct_equal(const uint8_t *a, const uint8_t *b, size_t len);
