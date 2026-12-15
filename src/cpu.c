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

static uint16_t alu(awb_cpu *cpu, unsigned operation, uint16_t lhs, uint16_t rhs,
                    uint16_t sign)
{
    unsigned carry = (cpu->flags & FLAG_CF) != 0;
    uint16_t result;
    switch (operation) {
    case 0: return add_sub(cpu, lhs, rhs, sign, false, 0);
    case 2: return add_sub(cpu, lhs, rhs, sign, false, carry);
    case 3: return add_sub(cpu, lhs, rhs, sign, true, carry);
    case 5: case 7: return add_sub(cpu, lhs, rhs, sign, true, 0);
    case 1: result = lhs | rhs; break;
    case 4: result = lhs & rhs; break;
    default: result = lhs ^ rhs; break;
    }
    set_logic_flags(cpu, result, sign);
    return result;
}

static int32_t signed_value(uint16_t value, unsigned sign)
{
    return (int32_t)value - (value & sign ? (int32_t)sign * 2 : 0);
}

static void multiply_flags(awb_cpu *cpu, bool overflow)
{
    cpu->flags &= (uint16_t)~(FLAG_CF | FLAG_OF);
    if (overflow) cpu->flags |= FLAG_CF | FLAG_OF;
}

static unsigned alu_instruction(awb_machine *m, unsigned opcode, int32_t segment_override)
{
    awb_cpu *cpu = &m->cpu;
    unsigned operation = opcode >> 3;
    unsigned form = opcode & 7;
    bool word = (form & 1u) != 0;
    uint16_t sign = word ? 0x8000 : 0x80;
    if (form >= 4) {
        uint16_t lhs = word ? cpu->r[AX] : reg_byte(cpu, 0);
        uint16_t rhs = word ? fetch_word(m) : fetch_byte(m);
        uint16_t result = alu(cpu, operation, lhs, rhs, sign);
        if (operation != 7) {
            if (word) cpu->r[AX] = result;
            else set_reg_byte(cpu, 0, (uint8_t)result);
        }
        return word ? 1 : 2;
    }

    operand op = decode(m, segment_override);
    uint16_t reg = word ? cpu->r[op.field] : reg_byte(cpu, op.field);
    uint16_t rm = word ? read_word_operand(m, op) : read_byte_operand(m, op);
    bool to_reg = (form & 2u) != 0;
    uint16_t result = alu(cpu, operation, to_reg ? reg : rm, to_reg ? rm : reg, sign);
    if (operation != 7) {
        if (to_reg) {
            if (word) cpu->r[op.field] = result;
            else set_reg_byte(cpu, op.field, (uint8_t)result);
        } else if (word) {
            write_word_operand(m, op, result);
        } else {
            write_byte_operand(m, op, (uint8_t)result);
        }
    }
    if (to_reg) return op.mode == 3 ? 1 : 2;
    return op.mode == 3 ? 2 : 6;
}

static bool shift(awb_machine *m, operand op, bool word, unsigned count)
{
    if (op.field == 6) return false;
    awb_cpu *cpu = &m->cpu;
    unsigned top = word ? 0x8000 : 0x80;
    unsigned mask = top * 2 - 1;
    unsigned result = word ? read_word_operand(m, op) : read_byte_operand(m, op);
    bool carry = (cpu->flags & FLAG_CF) != 0;
    unsigned shifts = count & 31;
    bool left = op.field == 0 || op.field == 2 || op.field == 4;

    for (unsigned i = 0; i < shifts; ++i) {
        bool carry_in = carry;
        if (left) {
            carry = (result & top) != 0;
            result = (result << 1) & mask;
            if ((op.field == 0 && carry) || (op.field == 2 && carry_in)) result |= 1;
        } else {
            bool sign = (result & top) != 0;
            carry = (result & 1) != 0;
            result >>= 1;
            if ((op.field == 1 && carry) || (op.field == 3 && carry_in) ||
                (op.field == 7 && sign)) result |= top;
        }
    }

    uint16_t flags = cpu->flags;
    if (op.field >= 4) {
        /* V30MZ updates SZP and writes back even when the count masks to zero. */
        set_logic_flags(cpu, result, top);
        if (!shifts) cpu->flags |= flags & FLAG_AF;
    }
    if (shifts) {
        cpu->flags = (uint16_t)((cpu->flags & ~FLAG_CF) | (carry ? FLAG_CF : 0));
    } else {
        cpu->flags |= flags & FLAG_CF;
    }
    if (shifts == 1) {
        bool overflow = ((result & top) != 0) !=
                        (left ? carry : (result & (top >> 1)) != 0);
        cpu->flags = (uint16_t)((cpu->flags & ~FLAG_OF) | (overflow ? FLAG_OF : 0));
    } else {
        cpu->flags |= flags & FLAG_OF;
    }

    if (word) write_word_operand(m, op, (uint16_t)result);
    else write_byte_operand(m, op, (uint8_t)result);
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

static bool branch_taken(const awb_cpu *cpu, unsigned opcode)
{
    bool signed_less = ((cpu->flags & FLAG_SF) != 0) != ((cpu->flags & FLAG_OF) != 0);
    bool condition;
    switch ((opcode >> 1) & 7) {
    case 0: condition = (cpu->flags & FLAG_OF) != 0; break;
    case 1: condition = (cpu->flags & FLAG_CF) != 0; break;
    case 2: condition = (cpu->flags & FLAG_ZF) != 0; break;
    case 3: condition = (cpu->flags & (FLAG_CF | FLAG_ZF)) != 0; break;
    case 4: condition = (cpu->flags & FLAG_SF) != 0; break;
    case 5: condition = (cpu->flags & FLAG_PF) != 0; break;
    case 6: condition = signed_less; break;
    default: condition = signed_less || (cpu->flags & FLAG_ZF) != 0; break;
    }
    return condition != ((opcode & 1u) != 0);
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
    case 0xa5: /* MOVSW */
        write_word(m, cpu->es, r[DI], read_word(m, source_segment, r[SI]));
        r[SI] = (uint16_t)(r[SI] + 2 * step);
        r[DI] = (uint16_t)(r[DI] + 2 * step);
        return 5;
    case 0xa6: /* CMPSB */
        add_sub(cpu, awb_read(m, physical(source_segment, r[SI])),
                awb_read(m, physical(cpu->es, r[DI])), 0x80, true, 0);
        r[SI] = (uint16_t)(r[SI] + step);
        r[DI] = (uint16_t)(r[DI] + step);
        return 6;
    case 0xa7: /* CMPSW */
        add_sub(cpu, read_word(m, source_segment, r[SI]),
                read_word(m, cpu->es, r[DI]), 0x8000, true, 0);
        r[SI] = (uint16_t)(r[SI] + 2 * step);
        r[DI] = (uint16_t)(r[DI] + 2 * step);
        return 6;
    case 0xaa: /* STOSB */
        awb_write(m, physical(cpu->es, r[DI]), reg_byte(cpu, 0));
        r[DI] = (uint16_t)(r[DI] + step);
        return 3;
    case 0xab: /* STOSW */
        write_word(m, cpu->es, r[DI], r[AX]);
        r[DI] = (uint16_t)(r[DI] + 2 * step);
        return 3;
    case 0xac: /* LODSB */
        set_reg_byte(cpu, 0, awb_read(m, physical(source_segment, r[SI])));
        r[SI] = (uint16_t)(r[SI] + step);
        return 5;
    case 0xad: /* LODSW */
        r[AX] = read_word(m, source_segment, r[SI]);
        r[SI] = (uint16_t)(r[SI] + 2 * step);
        return 5;
    case 0xae: /* SCASB */
        add_sub(cpu, reg_byte(cpu, 0), awb_read(m, physical(cpu->es, r[DI])), 0x80, true, 0);
        r[DI] = (uint16_t)(r[DI] + step);
        return 4;
    case 0xaf: /* SCASW */
        add_sub(cpu, r[AX], read_word(m, cpu->es, r[DI]), 0x8000, true, 0);
        r[DI] = (uint16_t)(r[DI] + 2 * step);
        return 4;
    default: return 0;
    }
}

static void out_word(awb_machine *m, uint8_t port, uint16_t value)
{
    awb_out(m, port, (uint8_t)value);
    awb_out(m, (uint8_t)(port + 1), (uint8_t)(value >> 8));
}

static unsigned execute_instruction(awb_machine *m, uint8_t opcode, uint16_t ip,
                                    int32_t segment_override, uint8_t repeat)
{
    awb_cpu *cpu = &m->cpu;
    uint16_t *r = cpu->r;
    uint16_t data_segment = select_segment(segment_override, cpu->ds);
    if (repeat) {
        if (!((opcode >= 0xa4 && opcode <= 0xa7) || (opcode >= 0xaa && opcode <= 0xaf)))
            return 0;
        if (!r[CX]) return 2;
        unsigned cycles = string_step(m, opcode, data_segment);
        bool compare = opcode == 0xa6 || opcode == 0xa7 || opcode == 0xae || opcode == 0xaf;
        bool equal = (cpu->flags & FLAG_ZF) != 0;
        if (--r[CX] && (!compare || equal == (repeat == 0xf3)))
            cpu->ip = ip; /* Interrupts restart the full prefixed instruction. */
        return cycles;
    }
    if (opcode <= 0x3d && (opcode & 7) < 6)
        return alu_instruction(m, opcode, segment_override);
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
    case 0x06: push(m, cpu->es); return 3;
    case 0x07: cpu->es = pop(m); return 3;
    case 0x0e: push(m, cpu->cs); return 3;
    case 0x16: push(m, cpu->ss); return 3;
    case 0x17: cpu->ss = pop(m); cpu->interrupt_inhibit = true; return 3;
    case 0x1e: push(m, cpu->ds); return 2;
    case 0x1f: cpu->ds = pop(m); return 3;
    case 0x27: { /* DAA */
        byte = reg_byte(cpu, 0);
        bool adjust_low = (byte & 0x0f) > 9 || (cpu->flags & FLAG_AF) != 0;
        bool adjust_high = byte > 0x99 || (cpu->flags & FLAG_CF) != 0;
        value = (uint8_t)(byte + (adjust_low ? 6 : 0) + (adjust_high ? 0x60 : 0));
        set_logic_flags(cpu, value, 0x80);
        if (adjust_low) cpu->flags |= FLAG_AF;
        if (adjust_high) cpu->flags |= FLAG_CF;
        set_reg_byte(cpu, 0, value);
        return 3;
    }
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
    case 0x69: case 0x6b: { /* IMUL r16, r/m16, immediate */
        op = decode(m, segment_override);
        int32_t immediate = opcode == 0x69 ? signed_value(fetch_word(m), 0x8000) :
                                             signed_value(fetch_byte(m), 0x80);
        int32_t product = signed_value(read_word_operand(m, op), 0x8000) * immediate;
        r[op.field] = (uint16_t)product;
        multiply_flags(cpu, product < -32768 || product > 32767);
        return op.mode == 3 ? 3 : 5;
    }
    case 0x6a: /* PUSH sign-extended immediate byte. */
        byte = fetch_byte(m);
        word = (uint16_t)(byte - (byte & 0x80 ? 256 : 0));
        push(m, word);
        return 3;
    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
    case 0x78: case 0x79: case 0x7a: case 0x7b: case 0x7c: case 0x7d: case 0x7e: case 0x7f:
        byte = fetch_byte(m);
        if (branch_taken(cpu, opcode)) {
            jump_relative(cpu, byte);
            return 4;
        }
        return (opcode == 0x74 || opcode == 0x75) ? 2 : 1;
    case 0x80:
        op = decode(m, segment_override);
        byte = fetch_byte(m);
        value = (uint8_t)alu(cpu, op.field, read_byte_operand(m, op), byte, 0x80);
        if (op.field != 7) write_byte_operand(m, op, value);
        return op.mode == 3 ? 2 : 6;
    case 0x81: case 0x83:
        op = decode(m, segment_override);
        word = opcode == 0x81 ? fetch_word(m) : fetch_byte(m);
        if (opcode == 0x83 && (word & 0x80)) word |= 0xff00;
        word = alu(cpu, op.field, read_word_operand(m, op), word, 0x8000);
        if (op.field != 7) write_word_operand(m, op, word);
        if (op.mode == 3) return 1;
        return op.field == 7 ? 2 : 3;
    case 0x84: case 0x85: /* TEST r/m, r */
        op = decode(m, segment_override);
        if (opcode == 0x84)
            set_logic_flags(cpu, read_byte_operand(m, op) & reg_byte(cpu, op.field), 0x80);
        else
            set_logic_flags(cpu, read_word_operand(m, op) & r[op.field], 0x8000);
        return op.mode == 3 ? 1 : 2;
    case 0x86: case 0x87: /* XCHG r/m, r */
        op = decode(m, segment_override);
        if (opcode == 0x86) {
            byte = read_byte_operand(m, op);
            write_byte_operand(m, op, reg_byte(cpu, op.field));
            set_reg_byte(cpu, op.field, byte);
        } else {
            word = read_word_operand(m, op);
            write_word_operand(m, op, r[op.field]);
            r[op.field] = word;
        }
        return op.mode == 3 ? 3 : 5;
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
    case 0x8c:
        op = decode(m, segment_override);
        switch (op.field) {
        case 0: word = cpu->es; break;
        case 1: word = cpu->cs; break;
        case 2: word = cpu->ss; break;
        case 3: word = cpu->ds; break;
        default: return 0;
        }
        write_word_operand(m, op, word);
        return op.mode == 3 ? 2 : 3;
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
    case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
        word = r[AX];
        r[AX] = r[opcode & 7u];
        r[opcode & 7u] = word;
        return 3;
    case 0x98: /* CBW */
        r[AX] = (uint16_t)((r[AX] & 0xffu) | (r[AX] & 0x80u ? 0xff00u : 0u));
        return 1;
    case 0x99: /* CWD */
        r[DX] = r[AX] & 0x8000u ? 0xffffu : 0u;
        return 1;
    case 0x9e: /* SAHF: only SF, ZF, AF, PF and CF come from AH. */
        cpu->flags = (uint16_t)((cpu->flags & ~0x00d5u) | (reg_byte(cpu, 4) & 0xd5u));
        return 4;
    case 0x9f: /* LAHF: bit 1 reads as one, bits 3 and 5 as zero. */
        set_reg_byte(cpu, 4, (uint8_t)((cpu->flags & 0xd5u) | 0x02u));
        return 2;
    case 0xa0:
        address = fetch_word(m);
        set_reg_byte(cpu, 0, awb_read(m, physical(data_segment, address)));
        return 5;
    case 0xa1: address = fetch_word(m); r[AX] = read_word(m, data_segment, address); return 5;
    case 0xa2: address = fetch_word(m); awb_write(m, physical(data_segment, address), reg_byte(cpu, 0)); return 3;
    case 0xa3: address = fetch_word(m); write_word(m, data_segment, address, r[AX]); return 3;
    case 0xa4: case 0xa5: case 0xa6: case 0xa7: case 0xaa: case 0xab:
    case 0xac: case 0xad: case 0xae: case 0xaf:
        return string_step(m, opcode, data_segment);
    case 0xa8:
        set_logic_flags(cpu, reg_byte(cpu, 0) & fetch_byte(m), 0x80);
        return 2;
    case 0xa9:
        set_logic_flags(cpu, r[AX] & fetch_word(m), 0x8000);
        return 1;
    case 0xc2: case 0xc3: /* RET near */
        word = opcode == 0xc2 ? fetch_word(m) : 0;
        cpu->ip = pop(m);
        r[SP] = (uint16_t)(r[SP] + word);
        return 6;
    case 0xc4: case 0xc5: /* LES/LDS r, m16:16 */
        op = decode(m, segment_override);
        if (op.mode == 3) return 0;
        r[op.field] = read_word_operand(m, op);
        word = read_word(m, op.segment, (uint16_t)(op.offset + 2));
        if (opcode == 0xc4) cpu->es = word;
        else cpu->ds = word;
        return 6;
    case 0xc6: case 0xc7: /* MOV r/m, immediate (/0) */
        op = decode(m, segment_override);
        if (op.field != 0) return 0;
        if (opcode == 0xc6) write_byte_operand(m, op, fetch_byte(m));
        else write_word_operand(m, op, fetch_word(m));
        return 1;
    case 0xc9: /* LEAVE */
        r[SP] = r[BP];
        r[BP] = pop(m);
        return 4;
    case 0xca: case 0xcb: /* RET far */
        word = opcode == 0xca ? fetch_word(m) : 0;
        cpu->ip = pop(m);
        cpu->cs = pop(m);
        r[SP] = (uint16_t)(r[SP] + word);
        return 8;
    case 0xcf:
        cpu->ip = pop(m);
        cpu->cs = pop(m);
        cpu->flags = pop(m);
        return 10;
    case 0xc0: case 0xc1: case 0xd0: case 0xd1: case 0xd2: case 0xd3:
        op = decode(m, segment_override);
        byte = opcode < 0xd0 ? fetch_byte(m) : opcode < 0xd2 ? 1 : reg_byte(cpu, CX);
        if (!shift(m, op, (opcode & 1) != 0, byte)) return 0;
        if (opcode == 0xd0 || opcode == 0xd1) return op.mode == 3 ? 1 : 3;
        return op.mode == 3 ? 3 : 5;
    case 0xd7: /* XLAT */
        set_reg_byte(cpu, 0, awb_read(m, physical(data_segment,
                     (uint16_t)(r[BX] + reg_byte(cpu, 0)))));
        return 5;
    case 0xe0: case 0xe1: case 0xe2: case 0xe3: { /* LOOPcc, LOOP, JCXZ */
        byte = fetch_byte(m);
        bool take = opcode == 0xe3 ? r[CX] == 0 : --r[CX] != 0;
        if (opcode < 0xe2) take = take && ((cpu->flags & FLAG_ZF) != 0) == (opcode == 0xe1);
        if (take) {
            jump_relative(cpu, byte);
            return 5;
        }
        return 2;
    }
    case 0xe4: byte = fetch_byte(m); set_reg_byte(cpu, 0, awb_in(m, byte)); return 6;
    case 0xe5:
        byte = fetch_byte(m);
        value = awb_in(m, byte); /* The low port first: operands of | are unsequenced. */
        r[AX] = (uint16_t)(value | (awb_in(m, (uint8_t)(byte + 1)) << 8));
        return 6;
    case 0xe6: byte = fetch_byte(m); awb_out(m, byte, reg_byte(cpu, 0)); return 6;
    case 0xe7: byte = fetch_byte(m); out_word(m, byte, r[AX]); return 6;
    case 0xe8: /* CALL rel16 */
        word = fetch_word(m);
        push(m, cpu->ip);
        cpu->ip = (uint16_t)(cpu->ip + word);
        return 5;
    case 0xe9: /* JMP rel16 */
        word = fetch_word(m);
        cpu->ip = (uint16_t)(cpu->ip + word);
        return 4;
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
    case 0xec: set_reg_byte(cpu, 0, awb_in(m, (uint8_t)r[DX])); return 6;
    case 0xed: /* IN AX,DX reads the port in DL, then the next port. */
        byte = (uint8_t)r[DX];
        value = awb_in(m, byte);
        word = awb_in(m, (uint8_t)(byte + 1));
        r[AX] = (uint16_t)(value | (word << 8));
        return 6;
    case 0xee: awb_out(m, (uint8_t)r[DX], reg_byte(cpu, 0)); return 6;
    case 0xef: out_word(m, (uint8_t)r[DX], r[AX]); return 6;
    case 0xf4: cpu->halted = true; return 1;
    case 0xf5: cpu->flags ^= FLAG_CF; return 4;
    case 0xf6: case 0xf7: { /* TEST, NOT, NEG, MUL, IMUL */
        op = decode(m, segment_override);
        bool wide = opcode == 0xf7;
        uint16_t sign = wide ? 0x8000 : 0x80;
        if (op.field == 0) {
            uint16_t immediate = wide ? fetch_word(m) : fetch_byte(m);
            uint16_t current = wide ? read_word_operand(m, op) : read_byte_operand(m, op);
            set_logic_flags(cpu, current & immediate, sign);
        } else if (op.field == 2 || op.field == 3) {
            uint16_t current = wide ? read_word_operand(m, op) : read_byte_operand(m, op);
            word = op.field == 2 ? (uint16_t)~current :
                   add_sub(cpu, 0, current, sign, true, 0);
            if (wide) write_word_operand(m, op, word);
            else write_byte_operand(m, op, (uint8_t)word);
        } else if (op.field == 4 || op.field == 5) {
            uint16_t lhs = wide ? r[AX] : reg_byte(cpu, 0);
            uint16_t rhs = wide ? read_word_operand(m, op) : read_byte_operand(m, op);
            bool overflow;
            uint32_t product;
            if (op.field == 4) {
                product = (uint32_t)lhs * rhs;
                overflow = product >= (unsigned)sign * 2;
            } else {
                int32_t result = signed_value(lhs, sign) * signed_value(rhs, sign);
                product = (uint32_t)result;
                overflow = result < -(int32_t)sign || result >= sign;
            }
            r[AX] = (uint16_t)product;
            if (wide) r[DX] = (uint16_t)(product >> 16);
            multiply_flags(cpu, overflow);
            return op.mode == 3 ? 3 : 5;
        } else {
            return 0;
        }
        return op.mode == 3 ? 2 : 5;
    }
    case 0xf8: cpu->flags &= (uint16_t)~FLAG_CF; return 4;
    case 0xf9: cpu->flags |= FLAG_CF; return 4;
    case 0xfa: cpu->flags &= (uint16_t)~FLAG_IF; return 4;
    case 0xfb: cpu->flags |= FLAG_IF; cpu->interrupt_inhibit = true; return 4;
    case 0xfc: cpu->flags &= (uint16_t)~FLAG_DF; return 2;
    case 0xfd: cpu->flags |= FLAG_DF; return 2;
    case 0xfe: case 0xff: {
        op = decode(m, segment_override);
        if (op.field < 2) {
            bool wide = opcode == 0xff;
            word = wide ? read_word_operand(m, op) : read_byte_operand(m, op);
            uint16_t carry = cpu->flags & FLAG_CF;
            word = add_sub(cpu, word, 1, wide ? 0x8000 : 0x80, op.field == 1, 0);
            cpu->flags = (uint16_t)((cpu->flags & ~FLAG_CF) | carry);
            if (wide) write_word_operand(m, op, word);
            else write_byte_operand(m, op, (uint8_t)word);
            return op.mode == 3 ? 1 : 3;
        }
        if (opcode == 0xfe || op.field == 7) return 0;
        if (op.field == 3 || op.field == 5) {
            if (op.mode == 3) return 0;
            if (op.field == 3) {
                push(m, cpu->cs);
                push(m, cpu->ip);
            }
            cpu->ip = read_word_operand(m, op);
            cpu->cs = read_word(m, op.segment, (uint16_t)(op.offset + 2));
            return op.field == 3 ? 10 : 7;
        }
        word = read_word_operand(m, op);
        if (op.field == 6) {
            push(m, word);
            return 3;
        }
        if (op.field == 2) push(m, cpu->ip);
        cpu->ip = word;
        return op.field == 2 ? 5 : 4;
    }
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
    uint8_t repeat = 0;
    do {
        m->execution.instruction_address = physical(cpu->cs, cpu->ip) & 0xfffff;
        uint8_t opcode = fetch_byte(m);
        m->execution.opcode = opcode;
        switch (opcode) {
        case 0x26: segment_override = cpu->es; break;
        case 0x2e: segment_override = cpu->cs; break;
        case 0x36: segment_override = cpu->ss; break;
        case 0x3e: segment_override = cpu->ds; break;
        case 0xf2: case 0xf3: repeat = opcode; continue;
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
