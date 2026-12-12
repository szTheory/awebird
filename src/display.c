#include "machine_internal.h"

#include <string.h>

static bool packed_tiles(const awb_machine *m)
{
    return m->sphinx && (m->ports[0x60] & 0xe0) == 0xe0;
}

static unsigned tile_pixel(const awb_machine *m, unsigned tile, unsigned x, unsigned y)
{
    if (tile & 0x4000) x ^= 7;
    if (tile & 0x8000) y ^= 7;
    unsigned index = tile & 511;
    if (awb_color_mode(m) && (tile & 0x2000)) index += 512;
    if (packed_tiles(m)) {
        unsigned byte = m->ram[0x4000 + index * 32 + y * 4 + x / 2];
        return (byte >> ((x & 1u) ? 0 : 4)) & 15u;
    }
    unsigned address = 0x2000 + index * 16 + y * 2;
    unsigned bit = 7 - x;
    return ((m->ram[address] >> bit) & 1u) |
           (((m->ram[address + 1] >> bit) & 1u) << 1);
}

static bool opaque_pixel(const awb_machine *m, unsigned palette, unsigned color)
{
    return color || (!(palette & 4) && !packed_tiles(m));
}

static uint8_t shade(const awb_machine *m, unsigned index)
{
    unsigned table = m->ports[0x1c + index / 2];
    return (uint8_t)(255 - 17 * ((table >> ((index & 1) * 4)) & 15));
}

static uint16_t palette_color(const awb_machine *m, unsigned index)
{
    unsigned address = 0xfe00 + 2 * index;
    return (uint16_t)(m->ram[address] | ((m->ram[address + 1] & 15u) << 8));
}

static uint16_t palette_pixel(const awb_machine *m, unsigned palette, unsigned color)
{
    if (awb_color_mode(m)) return palette_color(m, palette * 16 + color);
    unsigned pair = m->ports[0x20 + palette * 2 + color / 2];
    return shade(m, (pair >> ((color & 1) * 4)) & 7);
}

void awb_latch_sprites(awb_machine *m)
{
    unsigned address = (m->ports[0x04] & (awb_color_mode(m) ? 127u : 31u)) * 512;
    memcpy(m->sprite_table, m->ram + address, sizeof(m->sprite_table));
    m->sprite_first = m->ports[0x05] & 127u;
    m->sprite_count = m->ports[0x06] > 128 ? 128 : m->ports[0x06];
}

static bool in_window(const awb_machine *m, unsigned port, unsigned x)
{
    return x >= m->ports[port] && x <= m->ports[port + 2] &&
           m->line >= m->ports[port + 1] && m->line <= m->ports[port + 3];
}

static void render_screen(const awb_machine *m, uint16_t *row, unsigned screen,
                          bool *foreground)
{
    unsigned scroll = 0x10 + 2 * screen;
    unsigned y = (m->line + m->ports[scroll + 1]) & 255u;
    unsigned page = (m->ports[0x07] >> (screen * 4)) & (awb_color_mode(m) ? 15u : 7u);
    unsigned map_row = page * 0x800 + (y / 8) * 64;
    unsigned window = screen ? m->ports[0x00] & 0x30 : 0;
    for (unsigned x = 0; x < AWB_WIDTH; ++x) {
        if ((window & 0x20) && in_window(m, 0x08, x) == ((window & 0x10) != 0))
            continue;
        unsigned sx = (x + m->ports[scroll]) & 255u;
        unsigned address = map_row + (sx / 8) * 2;
        unsigned tile = m->ram[address] | ((unsigned)m->ram[address + 1] << 8);
        unsigned palette = (tile >> 9) & 15;
        unsigned color = tile_pixel(m, tile, sx & 7, y & 7);
        if (opaque_pixel(m, palette, color)) {
            row[x] = palette_pixel(m, palette, color);
            if (screen) foreground[x] = true;
        }
    }
}

static void render_sprites(awb_machine *m, uint16_t *row, const bool *foreground)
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
            if (column >= AWB_WIDTH || (foreground[column] && !(tile & 0x2000)))
                continue;
            unsigned color = tile_pixel(m, tile & ~0x2000u, x, y);
            if (opaque_pixel(m, palette, color))
                row[column] = palette_pixel(m, palette, color);
        }
    }
}

void awb_render_line(awb_machine *m)
{
    bool color = awb_color_mode(m);
    uint16_t background = color ? palette_color(m, m->ports[0x01]) : shade(m, m->ports[0x01] & 7);
    uint16_t row[AWB_WIDTH];
    for (unsigned x = 0; x < AWB_WIDTH; ++x) row[x] = background;
    if (m->ports[0x14] & 1) {
        bool foreground[AWB_WIDTH] = {false};
        if (m->ports[0x00] & 1) render_screen(m, row, 0, foreground);
        if (m->ports[0x00] & 2) render_screen(m, row, 1, foreground);
        if (m->ports[0x00] & 4) render_sprites(m, row, foreground);
    }
    unsigned start = m->line * AWB_WIDTH;
    if (color) {
        for (unsigned x = 0; x < AWB_WIDTH; ++x) {
            uint32_t rgb = row[x];
            uint32_t expanded = ((rgb & 0xf00u) << 8) | ((rgb & 0xf0u) << 4) | (rgb & 15u);
            m->color_pixels[start + x] = expanded * 17;
        }
    } else {
        for (unsigned x = 0; x < AWB_WIDTH; ++x) m->frame.pixels[start + x] = (uint8_t)row[x];
        if (m->sphinx) {
            for (unsigned x = 0; x < AWB_WIDTH; ++x)
                m->color_pixels[start + x] = row[x] * UINT32_C(0x010101);
        }
    }
}
