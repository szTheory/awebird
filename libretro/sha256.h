#ifndef AWEBIRD_SHA256_H
#define AWEBIRD_SHA256_H

#include <stddef.h>
#include <stdint.h>

enum { SHA256_BYTES = 32 };
void awb_sha256(const void *source, size_t size, uint8_t digest[SHA256_BYTES]);

#endif
