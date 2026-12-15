#include "cpu_internal.h"

void awb_cpu_enter_vector(awb_machine *m, unsigned vector)
{
    uint16_t table = (uint16_t)((vector & 0xffu) * 4);
    push(m, awb_cpu_flags_image(&m->cpu));
    m->cpu.flags &= (uint16_t)~(FLAG_IF | FLAG_TF);
    push(m, m->cpu.cs);
    push(m, m->cpu.ip);
    m->cpu.ip = read_word(m, 0, table);
    m->cpu.cs = read_word(m, 0, (uint16_t)(table + 2));
    m->cpu.halted = false;
    m->cpu.irq_inhibit = false;
    m->cpu.trap_pending = false;
    m->cpu.trap_inhibit = false;
}

void awb_cpu_finish_step(awb_cpu *cpu, bool armed)
{
    cpu->trap_pending = armed && (cpu->flags & FLAG_TF) && !cpu->trap_inhibit;
    cpu->trap_inhibit = false;
}

/* Takes the highest-numbered pending hardware interrupt when IF is set and no
 * interrupt-inhibiting instruction has just run; failing that, takes a pending
 * single-step trap. An interrupt outranks the trap and entering it drops the
 * trap (the stacked TF brings it back after the IRET). Returns the clocks of
 * the entry, or 0 when nothing is taken. */
unsigned awb_cpu_take_pending(awb_machine *m)
{
    unsigned pending = m->ports[0xb2] & m->ports[0xb4];
    if (pending && (m->cpu.flags & FLAG_IF) && !m->cpu.irq_inhibit) {
        unsigned index = 7;
        while ((pending & (1u << index)) == 0) --index;
        awb_cpu_enter_vector(m, m->ports[0xb0] | index);
        return 32;
    }
    if (m->cpu.trap_pending) {
        awb_cpu_enter_vector(m, 1);
        return 25;
    }
    return 0;
}
