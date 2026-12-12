#include "sha256.h"

#ifdef HOST_TEST
#include <string.h>
#define ICACHE_FLASH_ATTR
#define MEMCPY memcpy
#define MEMSET memset
#else
#include "c_types.h"
#include "osapi.h"
#define MEMCPY os_memcpy
#define MEMSET os_memset
#endif

// Round constants in DRAM is wasteful (256 bytes); they are read only as 32-bit words, which
// flash (irom) allows, so keep them there on the target.
#ifdef HOST_TEST
static const uint32_t K[64] = {
#else
static const uint32_t K[64] ICACHE_RODATA_ATTR __attribute__((aligned(4))) = {
#endif
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void ICACHE_FLASH_ATTR compress(uint32_t s[8], const uint8_t blk[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = (uint32_t)blk[4 * i] << 24 | (uint32_t)blk[4 * i + 1] << 16 |
               (uint32_t)blk[4 * i + 2] << 8 | blk[4 * i + 3];
    }
    for (int i = 16; i < 64; i++) {
        const uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = s[0], b = s[1], c = s[2], d = s[3], e = s[4], f = s[5], g = s[6], h = s[7];
    for (int i = 0; i < 64; i++) {
        const uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        const uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s[0] += a; s[1] += b; s[2] += c; s[3] += d; s[4] += e; s[5] += f; s[6] += g; s[7] += h;
}

void ICACHE_FLASH_ATTR sha256_init(sha256_ctx *c) {
    static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    MEMCPY(c->state, iv, sizeof(iv));
    c->length = 0;
    c->buflen = 0;
}

void ICACHE_FLASH_ATTR sha256_update(sha256_ctx *c, const void *data, size_t len) {
    const uint8_t *p = data;
    c->length += len;
    while (len > 0) {
        if (c->buflen == 0 && len >= SHA256_BLOCK_SIZE) {
            compress(c->state, p);
            p += SHA256_BLOCK_SIZE;
            len -= SHA256_BLOCK_SIZE;
            continue;
        }
        size_t n = SHA256_BLOCK_SIZE - c->buflen;
        if (n > len) n = len;
        MEMCPY(c->buf + c->buflen, p, n);
        c->buflen += n;
        p += n;
        len -= n;
        if (c->buflen == SHA256_BLOCK_SIZE) {
            compress(c->state, c->buf);
            c->buflen = 0;
        }
    }
}

void ICACHE_FLASH_ATTR sha256_final(sha256_ctx *c, uint8_t out[SHA256_DIGEST_SIZE]) {
    const uint64_t bits = c->length * 8;
    c->buf[c->buflen++] = 0x80;
    if (c->buflen > 56) {
        MEMSET(c->buf + c->buflen, 0, SHA256_BLOCK_SIZE - c->buflen);
        compress(c->state, c->buf);
        c->buflen = 0;
    }
    MEMSET(c->buf + c->buflen, 0, 56 - c->buflen);
    for (int i = 0; i < 8; i++) c->buf[56 + i] = (uint8_t)(bits >> (56 - 8 * i));
    compress(c->state, c->buf);
    for (int i = 0; i < 8; i++) {
        out[4 * i] = (uint8_t)(c->state[i] >> 24);
        out[4 * i + 1] = (uint8_t)(c->state[i] >> 16);
        out[4 * i + 2] = (uint8_t)(c->state[i] >> 8);
        out[4 * i + 3] = (uint8_t)c->state[i];
    }
}

void ICACHE_FLASH_ATTR hmac_sha256_init(hmac_sha256_ctx *h, const uint8_t *key, size_t key_len) {
    uint8_t ipad[SHA256_BLOCK_SIZE];
    MEMSET(ipad, 0, sizeof(ipad));
    MEMSET(h->opad_key, 0, sizeof(h->opad_key));
    if (key_len <= SHA256_BLOCK_SIZE) {
        MEMCPY(ipad, key, key_len);
        MEMCPY(h->opad_key, key, key_len);
    }
    for (int i = 0; i < SHA256_BLOCK_SIZE; i++) {
        ipad[i] ^= 0x36;
        h->opad_key[i] ^= 0x5c;
    }
    sha256_init(&h->inner);
    sha256_update(&h->inner, ipad, sizeof(ipad));
}

void ICACHE_FLASH_ATTR hmac_sha256_update(hmac_sha256_ctx *h, const void *data, size_t len) {
    sha256_update(&h->inner, data, len);
}

void ICACHE_FLASH_ATTR hmac_sha256_final(hmac_sha256_ctx *h, uint8_t out[SHA256_DIGEST_SIZE]) {
    uint8_t inner[SHA256_DIGEST_SIZE];
    sha256_final(&h->inner, inner);
    sha256_ctx outer;
    sha256_init(&outer);
    sha256_update(&outer, h->opad_key, sizeof(h->opad_key));
    sha256_update(&outer, inner, sizeof(inner));
    sha256_final(&outer, out);
}

int ICACHE_FLASH_ATTR ct_equal(const uint8_t *a, const uint8_t *b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; i++) diff |= a[i] ^ b[i];
    return diff == 0;
}
