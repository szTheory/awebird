#include "machine_internal.h"

#undef NDEBUG
#include <assert.h>

int main(void)
{
    awb_machine *m = awb_create(NULL);
    assert(m);
    m->line = 2;
    m->ports[0x14] = 1;    /* LCD on. */
    m->ports[0x07] = 0x21; /* Screen 1 at 0x0800, Screen 2 at 0x1000. */
    m->ports[0x1c] = 0xf0; /* White and black. */
    m->ports[0x1d] = 0x08; /* Middle gray. */
    m->ports[0x28] = 0x10; /* Screen 2 palette 4, transparent color zero. */
    m->ports[0x30] = 0x20; /* Sprite palette 8, middle gray for color one. */

    m->ports[0x12] = 8;
    m->ports[0x13] = 6;
    m->ram[0x1042] = 1;
    m->ram[0x1043] = 4 << 1;
    m->ram[0x2010] = 0xa0; /* Color one at x=0 and x=2 after scrolling. */

    uint8_t *row = m->frame.pixels + 2 * AWB_WIDTH;
    m->ports[0x00] = 3;
    awb_render_line(m);
    assert(row[0] == 0 && row[1] == 255 && row[2] == 0);

    m->ports[0x08] = m->ports[0x0a] = 0;
    m->ports[0x09] = m->ports[0x0b] = 2;
    m->ports[0x00] = 0x23;
    awb_render_line(m);
    assert(row[0] == 0 && row[2] == 255);
    m->ports[0x00] = 0x33;
    awb_render_line(m);
    assert(row[0] == 255 && row[2] == 0);

    m->ports[0x00] = 7;
    m->sprite_count = 1;
    m->sprite_table[0] = 2;
    m->sprite_table[2] = 2;
    m->ram[0x2020] = 0xe0;
    awb_render_line(m);
    assert(row[0] == 0 && row[1] == 119 && row[2] == 0);
    m->sprite_table[1] = 0x20; /* In front of Screen 2. */
    awb_render_line(m);
    assert(row[0] == 119 && row[1] == 119 && row[2] == 119);

    awb_destroy(m);
    return 0;
}
