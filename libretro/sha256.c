#include "sha256.h"

#include <string.h>

/* SHA-256, as specified in FIPS 180-4. */
static const uint32_t round_constants[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t rotr(uint32_t value, unsigned count)
{
    return (value >> count) | (value << (32 - count));
}

static void transform(uint32_t hash[8], const uint8_t block[64])
{
    uint32_t schedule[64];
    for (unsigned i = 0; i < 16; ++i) {
        const uint8_t *bytes = block + i * 4;
        schedule[i] = ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
                      ((uint32_t)bytes[2] << 8) | bytes[3];
    }
    for (unsigned i = 16; i < 64; ++i) {
        uint32_t x = schedule[i - 15], y = schedule[i - 2];
        uint32_t x_sum = rotr(x, 7) ^ rotr(x, 18) ^ (x >> 3);
        uint32_t y_sum = rotr(y, 17) ^ rotr(y, 19) ^ (y >> 10);
        schedule[i] = y_sum + schedule[i - 7] + x_sum + schedule[i - 16];
    }
    uint32_t a = hash[0], b = hash[1], c = hash[2], d = hash[3];
    uint32_t e = hash[4], f = hash[5], g = hash[6], h = hash[7];
    for (unsigned i = 0; i < 64; ++i) {
        uint32_t choose = (e & f) ^ (~e & g);
        uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        uint32_t sigma_e = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        uint32_t sigma_a = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        uint32_t t1 = h + sigma_e + choose + round_constants[i] + schedule[i];
        uint32_t t2 = sigma_a + majority;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    hash[0] += a; hash[1] += b; hash[2] += c; hash[3] += d;
    hash[4] += e; hash[5] += f; hash[6] += g; hash[7] += h;
}

void awb_sha256(const void *source, size_t size, uint8_t digest[SHA256_BYTES])
{
    uint32_t hash[8] = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
    };
    const uint8_t *bytes = source;
    uint64_t bits = (uint64_t)size * 8;
    while (size >= 64) {
        transform(hash, bytes);
        bytes += 64;
        size -= 64;
    }
    uint8_t last[128] = {0};
    if (size) memcpy(last, bytes, size);
    last[size] = 0x80;
    size_t end = size < 56 ? 64 : 128;
    for (unsigned i = 0; i < 8; ++i) last[end - i - 1] = (uint8_t)(bits >> (i * 8));
    transform(hash, last);
    if (end == 128) transform(hash, last + 64);
    for (unsigned i = 0; i < SHA256_BYTES; ++i)
        digest[i] = (uint8_t)(hash[i / 4] >> ((3 - i % 4) * 8));
}
