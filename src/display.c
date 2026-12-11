#include "machine_internal.h"

#include <string.h>

static unsigned tile_pixel(const awb_machine *m, unsigned tile, unsigned x, unsigned y)
{
    if (tile & 0x4000) x ^= 7;
    if (tile & 0x8000) y ^= 7;
    unsigned address = 0x2000 + (tile & 511) * 16 + y * 2;
    unsigned bit = 7 - x;
    return ((m->ram[address] >> bit) & 1u) |
           (((m->ram[address + 1] >> bit) & 1u) << 1);
}

static uint8_t shade(const awb_machine *m, unsigned index)
{
    unsigned table = m->ports[0x1c + index / 2];
    return (uint8_t)(255 - 17 * ((table >> ((index & 1) * 4)) & 15));
}

static uint8_t palette_pixel(const awb_machine *m, unsigned palette, unsigned color)
{
    unsigned pair = m->ports[0x20 + palette * 2 + color / 2];
    return shade(m, (pair >> ((color & 1) * 4)) & 7);
}

void awb_latch_sprites(awb_machine *m)
{
    unsigned address = (m->ports[0x04] & 31u) * 512;
    memcpy(m->sprite_table, m->ram + address, sizeof(m->sprite_table));
    m->sprite_first = m->ports[0x05] & 127u;
    m->sprite_count = m->ports[0x06] > 128 ? 128 : m->ports[0x06];
}

static void render_sprites(awb_machine *m, uint8_t *row)
{
    unsigned visible[32];
    unsigned count = 0;
    for (unsigned i = 0; i < m->sprite_count && count < 32; ++i) {
        unsigned index = ((m->sprite_first + i) & 127u) * 4;
        if (((m->line - m->sprite_table[index + 2]) & 255u) < 8)
            visible[count++] = index;
    }
    while (count) {
        const uint8_t *entry = &m->sprite_table[visible[--count]];
        unsigned tile = entry[0] | ((unsigned)entry[1] << 8);
        unsigned palette = 8 + ((tile >> 9) & 7);
        unsigned y = (m->line - entry[2]) & 255u;
        for (unsigned x = 0; x < 8; ++x) {
            unsigned column = (entry[3] + x) & 255u;
            unsigned color = tile_pixel(m, tile, x, y);
            if (column < AWB_WIDTH && (color || !(palette & 4)))
                row[column] = palette_pixel(m, palette, color);
        }
    }
}

void awb_render_line(awb_machine *m)
{
    uint8_t *row = m->frame.pixels + m->line * AWB_WIDTH;
    uint8_t background = shade(m, m->ports[0x01] & 7);
    memset(row, background, AWB_WIDTH);
    if (!(m->ports[0x14] & 1)) return;
    if (m->ports[0x00] & 1) {
        unsigned y = (m->line + m->ports[0x11]) & 255u;
        unsigned map_row = (m->ports[0x07] & 7u) * 0x800 + (y / 8) * 64;
        for (unsigned x = 0; x < AWB_WIDTH; ++x) {
            unsigned sx = (x + m->ports[0x10]) & 255u;
            unsigned address = map_row + (sx / 8) * 2;
            unsigned tile = m->ram[address] | ((unsigned)m->ram[address + 1] << 8);
            unsigned palette = (tile >> 9) & 15;
            unsigned color = tile_pixel(m, tile, sx & 7, y & 7);
            if (color || !(palette & 4)) row[x] = palette_pixel(m, palette, color);
        }
    }
    if (m->ports[0x00] & 4) render_sprites(m, row);
}
