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

int main(void)
{
    test_model_gates();
    test_dma_cpu_stall();
    return 0;
}
