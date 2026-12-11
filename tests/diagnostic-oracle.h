#ifndef AWEBIRD_DIAGNOSTIC_ORACLE_H
#define AWEBIRD_DIAGNOSTIC_ORACLE_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

static void pixel(const uint8_t *raster, size_t stride, unsigned x, unsigned y,
                  uint8_t expected, const char *label)
{
    unsigned actual = raster[y * stride + x];
    if (actual != expected) {
        fprintf(stderr, "%s at (%u,%u): expected %u, got %u\n",
                label, x, y, expected, actual);
        exit(1);
    }
}

static void check_picture(const uint8_t *raster, size_t stride, unsigned frame, uint32_t buttons)
{
    /* The low and high tile planes select shades 5 and 12. The bank pair
       is 0x81/0x41, so the last pixel has both planes set (shade 15). */
    pixel(raster, stride, 0, 40, 170, "tile low plane left");
    pixel(raster, stride, 2, 40, 51, "tile high plane");
    pixel(raster, stride, 7, 40, 255, "tile right edge");
    pixel(raster, stride, 1, 41, 170, "tile second row");
    pixel(raster, stride, 8, 40, 170, "FE bank last byte");
    pixel(raster, stride, 9, 40, 51, "FF bank first byte");
    pixel(raster, stride, 15, 40, 0, "cross-bank word");
    pixel(raster, stride, 17, 40, 170, "C2 switched to FF");
    pixel(raster, stride, 18, 40, 255, "C2 old bank excluded");
    pixel(raster, stride, 26, 40, 170, "aliased segment low byte");
    pixel(raster, stride, 27, 40, 0, "aliased segment word");
    /* The ISR reads decimal 32 = 0b00100000. Check the exact bits. */
    pixel(raster, stride, 50, 40, 170, "line IRQ marker");
    pixel(raster, stride, 55, 40, 255, "line IRQ marker");
    pixel(raster, stride, 39, 40, buttons & 0x10 ? 170 : 255, "X1");
    pixel(raster, stride, 46, 40, buttons & 0x02 ? 170 : 255, "Y2");
    pixel(raster, stride, 47, 40, 255, "Y1 stays released");

    /* The sprite list is captured on line 144 for the next frame. */
    pixel(raster, stride, 30, 17, frame ? 51 : 255, "sprite left");
    pixel(raster, stride, 33, 17, frame ? 170 : 255, "sprite secondary plane");
    pixel(raster, stride, 29, 17, 255, "sprite transparent edge");
    /* The vblank ISR records decimal 144 = 0b10010000 and copies the
       earlier line IRQ marker. Its writes are first visible next frame. */
    pixel(raster, stride, 56, 40, frame ? 170 : 255, "vblank high bit");
    pixel(raster, stride, 59, 40, frame ? 170 : 255, "vblank low bit");
    pixel(raster, stride, 57, 40, 255, "vblank line edge");
    pixel(raster, stride, 66, 40, frame ? 170 : 255, "line IRQ before vblank");
}

static void check_tone(const int16_t *pcm)
{
    /* Channel 1 plays sixteen low then sixteen high steps. The divisor
       0x780 gives 128 clocks per step, with one PCM frame every 64 clocks. */
    unsigned previous_edge = 0, edges = 0;
    for (unsigned i = 50; i < 636; ++i) {
        int16_t left = pcm[2 * i], right = pcm[2 * i + 1];
        CHECK((left == 11520 && right == 4800) || (left == -11520 && right == -4800));
        if (i > 50 && left != pcm[2 * (i - 1)]) {
            if (edges) CHECK(i - previous_edge == 32);
            previous_edge = i;
            ++edges;
        }
    }
    CHECK(edges >= 17);
}

#endif
