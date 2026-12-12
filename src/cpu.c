#include "machine_internal.h"

enum {
    FLAG_CF = 1, FLAG_PF = 4, FLAG_AF = 0x10, FLAG_ZF = 0x40, FLAG_SF = 0x80,
    FLAG_TF = 0x100, FLAG_IF = 0x200, FLAG_DF = 0x400, FLAG_OF = 0x800
};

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
    m->cpu.r[SP] -= 2;
    write_word(m, m->cpu.ss, m->cpu.r[SP], value);
}

static uint16_t pop(awb_machine *m)
{
    uint16_t value = read_word(m, m->cpu.ss, m->cpu.r[SP]);
    m->cpu.r[SP] += 2;
    return value;
}

static uint8_t reg_byte(const awb_cpu *cpu, unsigned reg)
{
    return (uint8_t)(cpu->r[reg & 3] >> (reg & 4 ? 8 : 0));
}

static void set_reg_byte(awb_cpu *cpu, unsigned reg, uint8_t value)
{
    unsigned shift = reg & 4 ? 8 : 0;
    cpu->r[reg & 3] = (uint16_t)((cpu->r[reg & 3] & ~(0xffu << shift)) |
                                  ((unsigned)value << shift));
}

typedef struct {
    unsigned reg, field, mode;
    uint16_t segment, offset;
} operand;

static uint16_t select_segment(int32_t override, uint16_t fallback)
{
    return override >= 0 ? (uint16_t)override : fallback;
}

static operand decode(awb_machine *m, int32_t segment_override)
{
    uint8_t modrm = fetch_byte(m);
    operand op = {.reg = modrm & 7u, .field = (modrm >> 3) & 7u, .mode = modrm >> 6};
    if (op.mode == 3) return op;
    const uint16_t *r = m->cpu.r;
    op.segment = select_segment(segment_override, m->cpu.ds);
    switch (op.reg) {
    case 0: op.offset = (uint16_t)(r[BX] + r[SI]); break;
    case 1: op.offset = (uint16_t)(r[BX] + r[DI]); break;
    case 2: op.offset = (uint16_t)(r[BP] + r[SI]); op.segment = select_segment(segment_override, m->cpu.ss); break;
    case 3: op.offset = (uint16_t)(r[BP] + r[DI]); op.segment = select_segment(segment_override, m->cpu.ss); break;
    case 4: op.offset = r[SI]; break;
    case 5: op.offset = r[DI]; break;
    case 6:
        if (op.mode == 0) {
            op.offset = fetch_word(m);
            return op;
        }
        op.offset = r[BP];
        op.segment = select_segment(segment_override, m->cpu.ss);
        break;
    case 7: op.offset = r[BX]; break;
    }
    if (op.mode == 1) {
        unsigned byte = fetch_byte(m);
        op.offset = (uint16_t)(op.offset + byte - (byte & 0x80 ? 256 : 0));
    } else if (op.mode == 2) {
        op.offset += fetch_word(m);
    }
    return op;
}

static uint8_t read_byte_operand(const awb_machine *m, operand op)
{
    return op.mode == 3 ? reg_byte(&m->cpu, op.reg) : awb_read(m, physical(op.segment, op.offset));
}

static void write_byte_operand(awb_machine *m, operand op, uint8_t value)
{
    if (op.mode == 3) set_reg_byte(&m->cpu, op.reg, value);
    else awb_write(m, physical(op.segment, op.offset), value);
}

static uint16_t read_word_operand(const awb_machine *m, operand op)
{
    return op.mode == 3 ? m->cpu.r[op.reg] : read_word(m, op.segment, op.offset);
}

static void write_word_operand(awb_machine *m, operand op, uint16_t value)
{
    if (op.mode == 3) m->cpu.r[op.reg] = value;
    else write_word(m, op.segment, op.offset, value);
}

static void set_logic_flags(awb_cpu *cpu, unsigned value, unsigned sign)
{
    cpu->flags &= (uint16_t)~(FLAG_CF | FLAG_PF | FLAG_AF | FLAG_ZF | FLAG_SF | FLAG_OF);
    if (value == 0) cpu->flags |= FLAG_ZF;
    if (value & sign) cpu->flags |= FLAG_SF;
    unsigned parity = value ^ (value >> 4);
    if ((0x9669u >> (parity & 15)) & 1) cpu->flags |= FLAG_PF;
}

static uint16_t add_sub(awb_cpu *cpu, uint16_t a, uint16_t b, uint16_t sign,
                        bool subtract, unsigned carry)
{
    uint32_t mask = (uint32_t)sign * 2 - 1;
    uint32_t rhs = (uint32_t)b + carry;
    uint32_t full = subtract ? (uint32_t)a - rhs : (uint32_t)a + rhs;
    uint16_t value = (uint16_t)(full & mask);
    set_logic_flags(cpu, value, sign);
    if (subtract ? a < rhs : full > mask) cpu->flags |= FLAG_CF;
    if ((a ^ b ^ value) & 0x10) cpu->flags |= FLAG_AF;
    if (((a ^ b) & sign) == (subtract ? sign : 0) && ((a ^ value) & sign))
        cpu->flags |= FLAG_OF;
    return value;
}

static uint8_t add_sub_byte(awb_cpu *cpu, uint8_t a, uint8_t b, bool subtract)
{
    return (uint8_t)add_sub(cpu, a, b, 0x80, subtract, 0);
}

static void alu_signed_immediate(awb_machine *m, operand op)
{
    awb_cpu *cpu = &m->cpu;
    uint16_t rhs = fetch_byte(m);
    if (rhs & 0x80) rhs |= 0xff00;
    uint16_t lhs = read_word_operand(m, op);
    unsigned carry = (cpu->flags & FLAG_CF) != 0;
    uint16_t result;
    switch (op.field) {
    case 0: result = add_sub(cpu, lhs, rhs, 0x8000, false, 0); break;
    case 2: result = add_sub(cpu, lhs, rhs, 0x8000, false, carry); break;
    case 3: result = add_sub(cpu, lhs, rhs, 0x8000, true, carry); break;
    case 5: result = add_sub(cpu, lhs, rhs, 0x8000, true, 0); break;
    case 7: add_sub(cpu, lhs, rhs, 0x8000, true, 0); return;
    default:
        if (op.field == 1) result = lhs | rhs;
        else if (op.field == 4) result = lhs & rhs;
        else result = lhs ^ rhs;
        set_logic_flags(cpu, result, 0x8000);
        break;
    }
    write_word_operand(m, op, result);
}

static bool shift_word_once(awb_machine *m, operand op)
{
    if (op.field == 6) return false; /* Reserved encoding. */
    awb_cpu *cpu = &m->cpu;
    uint16_t value = read_word_operand(m, op);
    bool sign = (value & 0x8000) != 0;
    bool carry_in = (cpu->flags & FLAG_CF) != 0;
    bool carry, overflow;
    uint16_t result;
    switch (op.field) {
    case 0: case 2: case 4: /* ROL, RCL, SHL */
        carry = sign;
        result = (uint16_t)(value << 1);
        if ((op.field == 0 && carry) || (op.field == 2 && carry_in)) result |= 1;
        overflow = ((result & 0x8000) != 0) != carry;
        break;
    case 1: case 3: /* ROR, RCR */
        carry = (value & 1) != 0;
        result = value >> 1;
        if (op.field == 1 ? carry : carry_in) result |= 0x8000;
        overflow = ((result ^ (result >> 1)) & 0x4000) != 0;
        break;
    default: /* SHR, SAR */
        carry = (value & 1) != 0;
        result = value >> 1;
        if (op.field == 7 && sign) result |= 0x8000;
        overflow = op.field == 5 && sign;
        break;
    }
    if (op.field < 4) cpu->flags &= (uint16_t)~(FLAG_CF | FLAG_OF);
    else set_logic_flags(cpu, result, 0x8000);
    if (carry) cpu->flags |= FLAG_CF;
    if (overflow) cpu->flags |= FLAG_OF;
    write_word_operand(m, op, result);
    return true;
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

static void jump_relative(awb_cpu *cpu, unsigned displacement)
{
    cpu->ip = (uint16_t)(cpu->ip + displacement - (displacement & 0x80 ? 256 : 0));
}

static unsigned string_step(awb_machine *m, uint8_t opcode, uint16_t source_segment)
{
    awb_cpu *cpu = &m->cpu;
    uint16_t *r = cpu->r;
    int step = cpu->flags & FLAG_DF ? -1 : 1;
    switch (opcode) {
    case 0xa4: /* MOVSB */
        awb_write(m, physical(cpu->es, r[DI]), awb_read(m, physical(source_segment, r[SI])));
        r[SI] = (uint16_t)(r[SI] + step);
        r[DI] = (uint16_t)(r[DI] + step);
        return 5;
    case 0xab: /* STOSW */
        write_word(m, cpu->es, r[DI], r[AX]);
        r[DI] = (uint16_t)(r[DI] + 2 * step);
        return 3;
    case 0xac: /* LODSB */
        set_reg_byte(cpu, 0, awb_read(m, physical(source_segment, r[SI])));
        r[SI] = (uint16_t)(r[SI] + step);
        return 5;
    default: return 0;
    }
}

static void out_word(awb_machine *m, uint8_t port, uint16_t value)
{
    awb_out(m, port, (uint8_t)value);
    awb_out(m, (uint8_t)(port + 1), (uint8_t)(value >> 8));
}

static unsigned execute_instruction(awb_machine *m, uint8_t opcode, uint16_t ip,
                                    int32_t segment_override, bool repeat)
{
    awb_cpu *cpu = &m->cpu;
    uint16_t *r = cpu->r;
    uint16_t data_segment = select_segment(segment_override, cpu->ds);
    if (repeat) {
        if (opcode != 0xa4 && opcode != 0xab && opcode != 0xac) return 0;
        if (!r[CX]) return 2;
        unsigned cycles = string_step(m, opcode, data_segment);
        if (--r[CX]) cpu->ip = ip; /* Interrupts restart the full prefixed instruction. */
        return cycles;
    }
    if (opcode >= 0xb0 && opcode <= 0xb7) {
        set_reg_byte(cpu, opcode & 7, fetch_byte(m));
        return 1;
    }
    if (opcode >= 0xb8 && opcode <= 0xbf) {
        r[opcode & 7] = fetch_word(m);
        return 1;
    }
    if (opcode >= 0x40 && opcode <= 0x4f) { /* INC/DEC r16 */
        unsigned reg = opcode & 7;
        uint16_t carry = cpu->flags & FLAG_CF;
        r[reg] = add_sub(cpu, r[reg], 1, 0x8000, (opcode & 8) != 0, 0);
        cpu->flags = (uint16_t)((cpu->flags & ~FLAG_CF) | carry);
        return 1;
    }
    if (opcode >= 0x50 && opcode <= 0x57) {
        push(m, r[opcode & 7]);
        return 3;
    }
    if (opcode >= 0x58 && opcode <= 0x5f) {
        uint16_t value = pop(m);
        r[opcode & 7] = value;
        return 3;
    }

    uint16_t address, word;
    uint8_t byte, value;
    operand op;
    switch (opcode) {
    case 0x08: /* OR r/m8, r8 */
        op = decode(m, segment_override);
        value = (uint8_t)(read_byte_operand(m, op) | reg_byte(cpu, op.field));
        write_byte_operand(m, op, value);
        set_logic_flags(cpu, value, 0x80);
        return op.mode == 3 ? 2 : 6;
    case 0x0c: case 0x24: case 0xa8: /* OR, AND, TEST AL, imm8 */
        byte = fetch_byte(m);
        value = (uint8_t)(opcode == 0x0c ? reg_byte(cpu, 0) | byte : reg_byte(cpu, 0) & byte);
        if (opcode != 0xa8) set_reg_byte(cpu, 0, value);
        set_logic_flags(cpu, value, 0x80);
        return 2;
    case 0x0e: push(m, cpu->cs); return 3;
    case 0x1e: push(m, cpu->ds); return 2;
    case 0x1f: cpu->ds = pop(m); return 3;
    case 0x31: /* XOR r/m16, r16 */
        op = decode(m, segment_override);
        word = (uint16_t)(read_word_operand(m, op) ^ r[op.field]);
        write_word_operand(m, op, word);
        set_logic_flags(cpu, word, 0x8000);
        return op.mode == 3 ? 2 : 6;
    case 0x33: /* XOR r16, r/m16 */
        op = decode(m, segment_override);
        r[op.field] ^= read_word_operand(m, op);
        set_logic_flags(cpu, r[op.field], 0x8000);
        return op.mode == 3 ? 1 : 2;
    case 0x3c: /* CMP AL, imm8 */
        byte = fetch_byte(m);
        add_sub_byte(cpu, reg_byte(cpu, 0), byte, true);
        return 2;
    case 0x3d: /* CMP AX, imm16 */
        word = fetch_word(m);
        add_sub(cpu, r[AX], word, 0x8000, true, 0);
        return 1;
    case 0x60: /* PUSHA saves the original SP in the stack image. */
        word = r[SP];
        for (unsigned i = AX; i <= DI; ++i) push(m, i == SP ? word : r[i]);
        return 9;
    case 0x61: /* POPA skips the saved SP word. */
        for (int i = DI; i >= AX; --i) {
            word = pop(m);
            if (i != SP) r[i] = word;
        }
        return 8;
    case 0x68: word = fetch_word(m); push(m, word); return 3;
    case 0x6a: /* PUSH sign-extended immediate byte. */
        byte = fetch_byte(m);
        word = (uint16_t)(byte - (byte & 0x80 ? 256 : 0));
        push(m, word);
        return 3;
    case 0x72: case 0x73: case 0x76: case 0x77: { /* Unsigned comparisons, rel8. */
        uint16_t mask = opcode < 0x76 ? FLAG_CF : FLAG_CF | FLAG_ZF;
        bool condition = (cpu->flags & mask) != 0;
        byte = fetch_byte(m);
        if (condition != ((opcode & 1) != 0)) {
            jump_relative(cpu, byte);
            return 4;
        }
        return 1;
    }
    case 0x74: case 0x75:
        byte = fetch_byte(m);
        if (((cpu->flags & FLAG_ZF) != 0) == (opcode == 0x74)) {
            jump_relative(cpu, byte);
            return 4;
        }
        return 2;
    case 0x80:
        op = decode(m, segment_override);
        byte = fetch_byte(m);
        value = read_byte_operand(m, op);
        switch (op.field) {
        case 0: write_byte_operand(m, op, add_sub_byte(cpu, value, byte, false)); break;
        case 4:
            value &= byte;
            write_byte_operand(m, op, value);
            set_logic_flags(cpu, value, 0x80);
            break;
        case 7: add_sub_byte(cpu, value, byte, true); break;
        default: return 0;
        }
        return op.mode == 3 ? 2 : 6;
    case 0x83:
        op = decode(m, segment_override);
        alu_signed_immediate(m, op);
        if (op.mode == 3) return 1;
        return op.field == 7 ? 2 : 3;
    case 0x88:
        op = decode(m, segment_override);
        write_byte_operand(m, op, reg_byte(cpu, op.field));
        return op.mode == 3 ? 2 : 5;
    case 0x89:
        op = decode(m, segment_override);
        write_word_operand(m, op, r[op.field]);
        return op.mode == 3 ? 2 : 5;
    case 0x8a:
        op = decode(m, segment_override);
        set_reg_byte(cpu, op.field, read_byte_operand(m, op));
        return op.mode == 3 ? 2 : 5;
    case 0x8b: /* MOV r16, r/m16 */
        op = decode(m, segment_override);
        r[op.field] = read_word_operand(m, op);
        return 1;
    case 0x8d: /* LEA computes the 16-bit offset without a memory access. */
        op = decode(m, segment_override);
        if (op.mode == 3) return 0;
        r[op.field] = op.offset;
        return op.reg < 4 ? 2 : 1;
    case 0x8e:
        op = decode(m, segment_override);
        word = read_word_operand(m, op);
        switch (op.field) {
        case 0: cpu->es = word; return 2;
        case 2: cpu->ss = word; cpu->interrupt_inhibit = true; return 2;
        case 3: cpu->ds = word; return 2;
        default: return 0;
        }
    case 0x90: return 3;
    case 0xa0:
        address = fetch_word(m);
        set_reg_byte(cpu, 0, awb_read(m, physical(data_segment, address)));
        return 5;
    case 0xa1: address = fetch_word(m); r[AX] = read_word(m, data_segment, address); return 5;
    case 0xa2: address = fetch_word(m); awb_write(m, physical(data_segment, address), reg_byte(cpu, 0)); return 3;
    case 0xa3: address = fetch_word(m); write_word(m, data_segment, address, r[AX]); return 3;
    case 0xa4: case 0xab: case 0xac: return string_step(m, opcode, data_segment);
    case 0xc3: /* RET near */
        cpu->ip = pop(m);
        return 6;
    case 0xc6: case 0xc7: /* MOV r/m, immediate (/0) */
        op = decode(m, segment_override);
        if (op.field != 0) return 0;
        if (opcode == 0xc6) write_byte_operand(m, op, fetch_byte(m));
        else write_word_operand(m, op, fetch_word(m));
        return 1;
    case 0xcb: /* RET far */
        cpu->ip = pop(m);
        cpu->cs = pop(m);
        return 8;
    case 0xcf:
        cpu->ip = pop(m);
        cpu->cs = pop(m);
        cpu->flags = pop(m);
        return 10;
    case 0xd1: /* Shift or rotate a word by one. */
        op = decode(m, segment_override);
        if (!shift_word_once(m, op)) return 0;
        return op.mode == 3 ? 1 : 3;
    case 0xe2:
        byte = fetch_byte(m);
        if (--r[CX]) {
            jump_relative(cpu, byte);
            return 5;
        }
        return 2;
    case 0xe4: byte = fetch_byte(m); set_reg_byte(cpu, 0, awb_in(m, byte)); return 6;
    case 0xe5:
        byte = fetch_byte(m);
        r[AX] = (uint16_t)(awb_in(m, byte) | (awb_in(m, (uint8_t)(byte + 1)) << 8));
        return 6;
    case 0xe6: byte = fetch_byte(m); awb_out(m, byte, reg_byte(cpu, 0)); return 6;
    case 0xe7: byte = fetch_byte(m); out_word(m, byte, r[AX]); return 6;
    case 0xe8: /* CALL rel16 */
        word = fetch_word(m);
        push(m, cpu->ip);
        cpu->ip = (uint16_t)(cpu->ip + word);
        return 5;
    case 0x9a: case 0xea: /* Far CALL and JMP with an immediate pointer. */
        address = fetch_word(m);
        word = fetch_word(m);
        if (opcode == 0x9a) {
            push(m, cpu->cs);
            push(m, cpu->ip);
        }
        cpu->cs = word;
        cpu->ip = address;
        return opcode == 0x9a ? 10 : 7;
    case 0xeb: byte = fetch_byte(m); jump_relative(cpu, byte); return 4;
    case 0xee: awb_out(m, (uint8_t)r[DX], reg_byte(cpu, 0)); return 6;
    case 0xef: out_word(m, (uint8_t)r[DX], r[AX]); return 6;
    case 0xf4: cpu->halted = true; return 1;
    case 0xf6:
        op = decode(m, segment_override);
        if (op.field != 0) return 0;
        byte = fetch_byte(m);
        set_logic_flags(cpu, read_byte_operand(m, op) & byte, 0x80);
        return op.mode == 3 ? 2 : 5;
    case 0xf8: cpu->flags &= (uint16_t)~FLAG_CF; return 4;
    case 0xfa: cpu->flags &= (uint16_t)~FLAG_IF; return 4;
    case 0xfb: cpu->flags |= FLAG_IF; cpu->interrupt_inhibit = true; return 4;
    case 0xfc: cpu->flags &= (uint16_t)~FLAG_DF; return 2;
    case 0xfd: cpu->flags |= FLAG_DF; return 2;
    default: return 0;
    }
}

unsigned awb_cpu_step(awb_machine *m)
{
    awb_cpu *cpu = &m->cpu;
    unsigned pending = m->ports[0xb2] & m->ports[0xb4];
    if (pending && (cpu->flags & FLAG_IF) && !cpu->interrupt_inhibit)
        return interrupt(m, pending);
    cpu->interrupt_inhibit = false;
    if (cpu->halted) return 1;

    uint16_t ip = cpu->ip;
    m->execution.instruction_address = physical(cpu->cs, ip) & 0xfffff;
    if (m->execution.instruction_address == RESET_ADDRESS &&
        (!m->boot.firmware_supplied || m->boot.firmware_locked) && !m->boot.cartridge_entered) {
        m->boot.cartridge_entered = true;
        m->boot.entry_clock = m->execution.clocks;
    }
    int32_t segment_override = -1;
    unsigned override_clocks = 0;
    bool repeat = false;
    do {
        m->execution.instruction_address = physical(cpu->cs, cpu->ip) & 0xfffff;
        uint8_t opcode = fetch_byte(m);
        m->execution.opcode = opcode;
        switch (opcode) {
        case 0x26: segment_override = cpu->es; break;
        case 0x2e: segment_override = cpu->cs; break;
        case 0x36: segment_override = cpu->ss; break;
        case 0x3e: segment_override = cpu->ds; break;
        case 0xf3: repeat = true; continue;
        default: {
            unsigned cycles = execute_instruction(m, opcode, ip, segment_override, repeat);
            return cycles ? cycles + override_clocks : 0;
        }
        }
        ++override_clocks;
    } while (cpu->ip != ip);
    /* A whole code segment of prefixes has no instruction to execute. */
    return 0;
}
