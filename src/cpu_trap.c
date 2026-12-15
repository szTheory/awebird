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
}

/* Takes the highest-numbered pending hardware interrupt when IF is set and no
 * interrupt-inhibiting instruction has just run. Returns its 32 clocks, or 0
 * when nothing is taken. */
unsigned awb_cpu_take_pending(awb_machine *m)
{
    unsigned pending = m->ports[0xb2] & m->ports[0xb4];
    if (!pending || !(m->cpu.flags & FLAG_IF) || m->cpu.irq_inhibit) return 0;
    unsigned index = 7;
    while ((pending & (1u << index)) == 0) --index;
    awb_cpu_enter_vector(m, m->ports[0xb0] | index);
    return 32;
}
