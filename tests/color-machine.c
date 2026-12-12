#undef NDEBUG

#include "machine_internal.h"

#include <assert.h>

static void test_model_gates(void)
{
    awb_machine *m = awb_create(NULL);
    assert(m);
    awb_out(m, 0x60, 0x80);
    awb_out(m, 0xa0, 2);
    awb_write(m, 0x4000, 0x42);
    assert(awb_in(m, 0x60) == 0xff && (awb_in(m, 0xa0) & 2) == 0);
    assert(awb_read(m, 0x4000) == 0xff && m->ram[0x4000] == 0);
    assert(awb_in(m, 0x48) == 0xff && awb_color_pixels(m) == NULL);
    awb_destroy(m);
}

static void test_dma_cpu_stall(void)
{
    awb_machine *m = awb_create(NULL);
    assert(m);
    m->loaded = true;
    m->sphinx = true;
    awb_out(m, 0x60, 0x80);
    m->cpu.ip = 0x0100;
    m->cpu.r[AX] = 0x80;
    m->ram[0x100] = 0xe6; /* out 0x48, al */
    m->ram[0x101] = 0x48;
    m->ram[0x102] = 0xf4; /* hlt */
    m->ram[0x00] = 0x12;
    m->ram[0x01] = 0x34;
    m->ram[0x02] = 0x56;
    m->ram[0x03] = 0x78;
    awb_out(m, 0x45, 0x40);
    awb_out(m, 0x46, 4);

    /* Stop immediately before the next CPU instruction. OUT costs 6,
     * then GDMA costs 5 startup clocks and 2 per word. */
    m->line = FRAME_LINES - 1;
    m->dot = LINE_CLOCKS - 15;
    const awb_frame *frame;
    assert(awb_run_frame(m, 0, &frame) == AWB_OK);
    assert(m->cpu.ip == 0x102 && !m->cpu.halted);
    assert(awb_in(m, 0x46) == 0 && awb_in(m, 0x48) == 0);
    assert(awb_read(m, 0x4000) == 0x12 && awb_read(m, 0x4001) == 0x34);
    assert(awb_read(m, 0x4002) == 0x56 && awb_read(m, 0x4003) == 0x78);
    assert(awb_run_frame(m, 0, &frame) == AWB_OK && m->cpu.halted);

    awb_out(m, 0x42, 1); /* 8-bit cartridge SRAM is an invalid source. */
    awb_out(m, 0x46, 4);
    awb_out(m, 0x48, 0x80);
    assert(!awb_tick_dma(m) && awb_in(m, 0x46) == 4);
    awb_out(m, 0x42, 0);
    awb_out(m, 0x46, 0);
    awb_out(m, 0x48, 0x80);
    assert(!awb_tick_dma(m));
    awb_destroy(m);
}

static void test_packed_tiles(void)
{
    awb_machine *m = awb_create(NULL);
    assert(m);
    m->sphinx = true;
    awb_out(m, 0x60, 0xe0);
    awb_out(m, 0x07, 1);
    awb_out(m, 0x01, 0x1e);
    awb_out(m, 0x14, 1);
    awb_out(m, 0x00, 1);

    /* Last tile in bank 1, flipped both ways. Row 0 uses the last four bytes. */
    awb_write(m, 0x800, 0xff);
    awb_write(m, 0x801, 0xe1);
    awb_write(m, 0xbffc, 0x19);
    awb_write(m, 0xbffd, 0x2a);
    awb_write(m, 0xbffe, 0x30);
    awb_write(m, 0xbfff, 0x4f);
    for (unsigned i = 0; i < 16; ++i) awb_write(m, 0xfe00 + 2 * i, (uint8_t)i);
    awb_write(m, 0xfe3d, 0x0a);
    awb_render_line(m);

    static const uint32_t expected[] = {255, 68, 0xaa0000, 51, 170, 34, 153, 17, 0xaa0000};
    const uint32_t *row = awb_color_pixels(m);
    for (unsigned x = 0; x < sizeof(expected) / sizeof(expected[0]); ++x)
        assert(row[x] == expected[x]);
    awb_destroy(m);
}

int main(void)
{
    test_model_gates();
    test_dma_cpu_stall();
    test_packed_tiles();
    return 0;
}
