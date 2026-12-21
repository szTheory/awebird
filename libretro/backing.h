#ifndef AWEBIRD_LIBRETRO_BACKING_H
#define AWEBIRD_LIBRETRO_BACKING_H

#include <awebird/machine.h>

#include "sha256.h"

typedef struct {
    char *path;
    int lock;
    uint8_t identity[SHA256_BYTES];
    uint8_t previous[AWB_SRAM_MAX_BYTES];
} awb_backing;

const char *awb_backing_open(awb_backing *backing, awb_machine *machine, const char *directory,
                             const void *rom, size_t size);
const char *awb_backing_save(awb_backing *backing, const awb_machine *machine);
void awb_backing_close(awb_backing *backing);

#endif
