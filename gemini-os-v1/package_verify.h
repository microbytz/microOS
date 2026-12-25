#ifndef GEMINI_PACKAGE_VERIFY_H
#define GEMINI_PACKAGE_VERIFY_H
#include <stdint.h>
#include <string.h>
#include "bearssl.h"

struct package_key {
    unsigned char id[8];
    const unsigned char *modulus;
    size_t modulus_len;
};
#ifndef PACKAGE_KEYS_HEADER
#define PACKAGE_KEYS_HEADER "package_keys.h"
#endif
#include PACKAGE_KEYS_HEADER

// GPK1: magic, 8-byte key ID, big-endian payload length and signature
// length, RSA PKCS#1 v1.5 SHA-256 signature, then a USTAR payload.
// The signature covers the 18-byte header and the entire payload.
static inline int package_verify(const uint8_t *data, uint32_t length,
                                 const uint8_t **payload, uint32_t *size) {
    if (!data || length < 18 || memcmp(data, "GPK1", 4)) return 0;
    uint32_t n = ((uint32_t)data[12] << 24) | ((uint32_t)data[13] << 16) |
                 ((uint32_t)data[14] << 8) | data[15];
    unsigned sig_len = ((unsigned)data[16] << 8) | data[17];
    if (sig_len > length - 18 || n != length - 18 - sig_len) return 0;
    const uint8_t *body = data + 18 + sig_len;
    static const unsigned char exponent[] = {1, 0, 1};
    unsigned char digest[32], recovered[32];
    br_sha256_context hash;
    br_sha256_init(&hash);
    br_sha256_update(&hash, data, 18);
    br_sha256_update(&hash, body, n);
    br_sha256_out(&hash, digest);
    for (unsigned i = 0; i < PACKAGE_KEY_COUNT; ++i) {
        const struct package_key *key = &package_keys[i];
        if (memcmp(key->id, data + 4, 8) || sig_len != key->modulus_len) continue;
        br_rsa_public_key pk = {(unsigned char *)key->modulus, key->modulus_len,
                                (unsigned char *)exponent, sizeof(exponent)};
        if (!br_rsa_i31_pkcs1_vrfy(data + 18, sig_len, BR_HASH_OID_SHA256, 32, &pk, recovered))
            return 0;
        unsigned diff = 0;
        for (unsigned j = 0; j < 32; ++j) diff |= digest[j] ^ recovered[j];
        if (diff) return 0;
        *payload = body; *size = n; return 1;
    }
    return 0;
}
#endif
