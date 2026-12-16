#include "machine_internal.h"

#include <stdio.h>

static unsigned counter(const awb_machine *machine)
{
    return awb_in(machine, HBLANK_COUNTER_LO) | (unsigned)awb_in(machine, HBLANK_COUNTER_HI) << 8;
}

static bool frame_has_timer_state(awb_machine *machine, unsigned count, unsigned irq)
{
    const awb_frame *frame;
    if (awb_run_frame(machine, 0, &frame) != AWB_OK) return false;
    unsigned actual_irq = awb_in(machine, 0xb4) & IRQ_HBLANK_TIMER;
    unsigned actual = counter(machine);
    if (actual == count && actual_irq == irq) return true;
    fprintf(stderr, "HBlank count/IRQ: expected %u/%02x, observed %u/%02x\n",
            count, irq, actual, actual_irq);
    return false;
}

int main(void)
{
    awb_machine *machine = awb_create(NULL);
    if (!machine) return 1;
    machine->loaded = true;
    machine->cpu.halted = true;

    awb_out(machine, 0xb2, IRQ_HBLANK_TIMER);
    awb_out(machine, TIMER_CONTROL, HBLANK_COUNTDOWN);
    awb_out(machine, HBLANK_RELOAD_LO, FRAME_LINES + 1);
    awb_out(machine, HBLANK_COUNTER_LO, 0); /* Counter is read-only. */
    bool ok = frame_has_timer_state(machine, 1, 0) &&
              frame_has_timer_state(machine, 0, IRQ_HBLANK_TIMER);
    awb_out(machine, 0xb6, IRQ_HBLANK_TIMER);
    ok = ok && frame_has_timer_state(machine, 0, 0);

    awb_out(machine, HBLANK_RELOAD_HI, 1);
    ok = ok && counter(machine) == 256 + FRAME_LINES + 1;
    awb_out(machine, HBLANK_RELOAD_HI, 0);
    awb_out(machine, TIMER_CONTROL, HBLANK_COUNTDOWN | HBLANK_REPEAT);
    ok = ok && frame_has_timer_state(machine, 1, 0) &&
              frame_has_timer_state(machine, 2, IRQ_HBLANK_TIMER);
    awb_out(machine, 0xb6, IRQ_HBLANK_TIMER);

    awb_out(machine, TIMER_CONTROL, 0);
    awb_out(machine, HBLANK_RELOAD_LO, 1);
    ok = ok && frame_has_timer_state(machine, 1, IRQ_HBLANK_TIMER);
    awb_out(machine, 0xb6, IRQ_HBLANK_TIMER);
    awb_out(machine, 0xb2, 0);
    ok = ok && frame_has_timer_state(machine, 1, 0);

    awb_destroy(machine);
    return ok ? 0 : 1;
}
