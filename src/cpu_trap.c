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
