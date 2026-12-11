#include "machine_internal.h"

enum { FLAG_TF = 0x100, FLAG_IF = 0x200 };

static uint32_t physical(uint16_t segment, uint16_t offset)
{
    return ((uint32_t)segment << 4) + offset;
}

static uint8_t fetch_byte(awb_machine *m)
{
    uint8_t value = awb_read(m, physical(m->cpu.cs, m->cpu.ip));
    ++m->cpu.ip;
    return value;
}

static uint16_t fetch_word(awb_machine *m)
{
    uint8_t lo = fetch_byte(m);
    return (uint16_t)(lo | (fetch_byte(m) << 8));
}

static uint16_t read_word(const awb_machine *m, uint16_t segment, uint16_t offset)
{
    return (uint16_t)(awb_read(m, physical(segment, offset)) |
        (awb_read(m, physical(segment, (uint16_t)(offset + 1))) << 8));
}

static void write_word(awb_machine *m, uint16_t segment, uint16_t offset, uint16_t value)
{
    awb_write(m, physical(segment, offset), (uint8_t)value);
    awb_write(m, physical(segment, (uint16_t)(offset + 1)), (uint8_t)(value >> 8));
}

static void push(awb_machine *m, uint16_t value)
{
    m->cpu.sp -= 2;
    write_word(m, m->cpu.ss, m->cpu.sp, value);
}

static uint16_t pop(awb_machine *m)
{
    uint16_t value = read_word(m, m->cpu.ss, m->cpu.sp);
    m->cpu.sp += 2;
    return value;
}

static unsigned interrupt(awb_machine *m, unsigned pending)
{
    unsigned index = 7;
    while ((pending & (1u << index)) == 0) --index;
    uint16_t vector = (uint16_t)((m->ports[0xb0] | index) * 4);
    push(m, m->cpu.flags);
    push(m, m->cpu.cs);
    push(m, m->cpu.ip);
    m->cpu.flags &= (uint16_t)~(FLAG_IF | FLAG_TF);
    m->cpu.ip = read_word(m, 0, vector);
    m->cpu.cs = read_word(m, 0, (uint16_t)(vector + 2));
    m->cpu.halted = false;
    return 32;
}

unsigned awb_cpu_step(awb_machine *m)
{
    awb_cpu *cpu = &m->cpu;
    unsigned pending = m->ports[0xb2] & m->ports[0xb4];
    if (pending && (cpu->flags & FLAG_IF) && !cpu->interrupt_inhibit)
        return interrupt(m, pending);
    cpu->interrupt_inhibit = false;
    if (cpu->halted) return 1;

    m->execution.instruction_address = physical(cpu->cs, cpu->ip) & 0xfffff;
    if (m->execution.instruction_address == RESET_ADDRESS &&
        (!m->boot.firmware_supplied || m->boot.firmware_locked) && !m->boot.cartridge_entered) {
        m->boot.cartridge_entered = true;
        m->boot.entry_clock = m->execution.clocks;
    }
    uint8_t opcode = fetch_byte(m);
    m->execution.opcode = opcode;

    uint16_t address;
    uint8_t operand;
    switch (opcode) {
    case 0x24: /* AND AL, imm8. The diagnostic has no flag consumers for AND. */
        operand = fetch_byte(m);
        cpu->ax = (uint16_t)((cpu->ax & 0xff00) | (cpu->ax & operand));
        cpu->flags &= (uint16_t)~0x08c5;
        if (!(cpu->ax & 0xff)) cpu->flags |= 0x40;
        if (cpu->ax & 0x80) cpu->flags |= 0x80;
        operand = (uint8_t)cpu->ax;
        operand ^= operand >> 4;
        if ((0x9669u >> (operand & 15)) & 1) cpu->flags |= 4;
        return 2;
    case 0x50: push(m, cpu->ax); return 3;
    case 0x58: cpu->ax = pop(m); return 3;
    case 0x8e:
        switch (fetch_byte(m)) {
        case 0xd0: cpu->ss = cpu->ax; cpu->interrupt_inhibit = true; return 2;
        case 0xd8: cpu->ds = cpu->ax; return 2;
        default: return 0;
        }
    case 0x90: return 3;
    case 0xa0:
        address = fetch_word(m);
        cpu->ax = (uint16_t)((cpu->ax & 0xff00) |
                             awb_read(m, physical(cpu->ds, address)));
        return 5;
    case 0xa1: address = fetch_word(m); cpu->ax = read_word(m, cpu->ds, address); return 5;
    case 0xa2: address = fetch_word(m); awb_write(m, physical(cpu->ds, address), (uint8_t)cpu->ax); return 3;
    case 0xa3: address = fetch_word(m); write_word(m, cpu->ds, address, cpu->ax); return 3;
    case 0xb0: cpu->ax = (uint16_t)((cpu->ax & 0xff00) | fetch_byte(m)); return 1;
    case 0xb8: cpu->ax = fetch_word(m); return 1;
    case 0xbc: cpu->sp = fetch_word(m); return 1;
    case 0xcf:
        cpu->ip = pop(m);
        cpu->cs = pop(m);
        cpu->flags = pop(m);
        return 10;
    case 0xe4:
        operand = fetch_byte(m);
        cpu->ax = (uint16_t)((cpu->ax & 0xff00) | awb_in(m, operand));
        return 6;
    case 0xe6: operand = fetch_byte(m); awb_out(m, operand, (uint8_t)cpu->ax); return 6;
    case 0xea:
        address = fetch_word(m);
        cpu->cs = fetch_word(m);
        cpu->ip = address;
        return 7;
    case 0xeb:
        operand = fetch_byte(m);
        cpu->ip = (uint16_t)(cpu->ip + operand - (operand & 0x80 ? 256 : 0));
        return 4;
    case 0xf4: cpu->halted = true; return 1;
    case 0xfa: cpu->flags &= (uint16_t)~FLAG_IF; return 4;
    case 0xfb: cpu->flags |= FLAG_IF; cpu->interrupt_inhibit = true; return 4;
    default: return 0;
    }
}
