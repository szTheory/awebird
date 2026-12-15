#include "cpu_internal.h"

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
        uint16_t result = awb_cpu_alu(cpu, operation, lhs, rhs, sign);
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
    uint16_t result = awb_cpu_alu(cpu, operation, to_reg ? reg : rm, to_reg ? rm : reg, sign);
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
    uint16_t value = word ? read_word_operand(m, op) : read_byte_operand(m, op);
    uint16_t result = awb_cpu_shift(&m->cpu, op.field, word, value, count);
    if (word) write_word_operand(m, op, result);
    else write_byte_operand(m, op, (uint8_t)result);
    return true;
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

/* Divide error: vector 0 with cpu->ip already at the instruction after the one
 * that faulted (the return address stacked is that next instruction). The entry
 * costs 25 clocks, the same as the single-step trap entry. */
static unsigned divide_error(awb_machine *m)
{
    awb_cpu_enter_vector(m, 0);
    return 25;
}

static void out_word(awb_machine *m, uint8_t port, uint16_t value)
{
    awb_out(m, port, (uint8_t)value);
    awb_out(m, (uint8_t)(port + 1), (uint8_t)(value >> 8));
}

static unsigned string_step(awb_machine *m, uint8_t opcode, uint16_t source_segment)
{
    awb_cpu *cpu = &m->cpu;
    uint16_t *r = cpu->r;
    int step = cpu->flags & FLAG_DF ? -1 : 1;
    switch (opcode) {
    case 0x6c: /* INSB: port DX to ES:DI, no segment override */
        awb_write(m, physical(cpu->es, r[DI]), awb_in(m, (uint8_t)r[DX]));
        r[DI] = (uint16_t)(r[DI] + step);
        return 6;
    case 0x6d: { /* INSW: ports DX then DX+1, low byte first, to ES:DI */
        uint8_t port = (uint8_t)r[DX];
        uint8_t low = awb_in(m, port);
        uint8_t high = awb_in(m, (uint8_t)(port + 1));
        write_word(m, cpu->es, r[DI], (uint16_t)(low | (high << 8)));
        r[DI] = (uint16_t)(r[DI] + 2 * step);
        return 6;
    }
    case 0x6e: /* OUTSB: DS:SI (override honored) to port DX */
        awb_out(m, (uint8_t)r[DX], awb_read(m, physical(source_segment, r[SI])));
        r[SI] = (uint16_t)(r[SI] + step);
        return 7;
    case 0x6f: /* OUTSW: DS:SI word to ports DX then DX+1, low byte first */
        out_word(m, (uint8_t)r[DX], read_word(m, source_segment, r[SI]));
        r[SI] = (uint16_t)(r[SI] + 2 * step);
        return 7;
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
        awb_cpu_add_sub(cpu, awb_read(m, physical(source_segment, r[SI])),
                awb_read(m, physical(cpu->es, r[DI])), 0x80, true, 0);
        r[SI] = (uint16_t)(r[SI] + step);
        r[DI] = (uint16_t)(r[DI] + step);
        return 6;
    case 0xa7: /* CMPSW */
        awb_cpu_add_sub(cpu, read_word(m, source_segment, r[SI]),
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
        awb_cpu_add_sub(cpu, reg_byte(cpu, 0), awb_read(m, physical(cpu->es, r[DI])), 0x80, true, 0);
        r[DI] = (uint16_t)(r[DI] + step);
        return 4;
    case 0xaf: /* SCASW */
        awb_cpu_add_sub(cpu, r[AX], read_word(m, cpu->es, r[DI]), 0x8000, true, 0);
        r[DI] = (uint16_t)(r[DI] + 2 * step);
        return 4;
    default: return 0;
    }
}

static unsigned execute_instruction(awb_machine *m, uint8_t opcode, uint16_t ip,
                                    int32_t segment_override, uint8_t repeat)
{
    awb_cpu *cpu = &m->cpu;
    uint16_t *r = cpu->r;
    uint16_t data_segment = select_segment(segment_override, cpu->ds);
    /* REP and REPNE before a non-string opcode are ignored (INSN-06, decision D2):
     * the opcode runs once through the normal dispatch and CX is left alone.
     * INS and OUTS (6C-6F) are string opcodes and repeat like the others. */
    if (repeat && !((opcode >= 0x6c && opcode <= 0x6f) || (opcode >= 0xa4 && opcode <= 0xa7) ||
                    (opcode >= 0xaa && opcode <= 0xaf)))
        repeat = 0;
    if (repeat) {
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
        r[reg] = awb_cpu_add_sub(cpu, r[reg], 1, 0x8000, (opcode & 8) != 0, 0);
        cpu->flags = (uint16_t)((cpu->flags & ~FLAG_CF) | carry);
        return 1;
    }
    if (opcode >= 0x50 && opcode <= 0x57) {
        /* PUSH SP stores SP - 2, the value after the decrement (V20 hardware
         * corpus HIGH for the V20; WonderSwan CPU Test facts MEDIUM; the
         * manual is silent). PUSHA keeps the original SP and is separate code. */
        push(m, (opcode & 7) == SP ? (uint16_t)(r[SP] - 2) : r[opcode & 7]);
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
    case 0x17: cpu->ss = pop(m); cpu->irq_inhibit = true; cpu->trap_inhibit = true; return 3;
    case 0x1e: push(m, cpu->ds); return 2;
    case 0x1f: cpu->ds = pop(m); return 3;
    case 0xd5: awb_cpu_aad(cpu, fetch_byte(m)); return 6; /* AAD: any base, zero included */
    case 0x27: awb_cpu_daa(cpu); return 3; /* DAA */
    case 0xd4: /* AAM: the immediate is the divisor; zero takes the divide error. */
        byte = fetch_byte(m);
        if (awb_cpu_aam(cpu, byte)) return divide_error(m);
        return 17;
    case 0x2f: awb_cpu_das(cpu); return 10; /* DAS */
    case 0x37: awb_cpu_ascii_adjust(cpu, false); return 9; /* AAA */
    case 0x3f: awb_cpu_ascii_adjust(cpu, true); return 9; /* AAS */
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
    case 0x62: { /* BOUND r16, m16:16, memory operand only (CHKIND) */
        op = decode(m, segment_override);
        if (op.mode == 3) return 0;
        int16_t lower = (int16_t)read_word_operand(m, op);
        int16_t upper = (int16_t)read_word(m, op.segment, (uint16_t)(op.offset + 2));
        if (!awb_cpu_bound_fault((int16_t)r[op.field], lower, upper)) return 13;
        awb_cpu_enter_vector(m, 5); /* ip is already past the instruction (D6) */
        return 20;
    }
    case 0x68: word = fetch_word(m); push(m, word); return 3;
    case 0x69: case 0x6b: { /* IMUL r16, r/m16, immediate */
        op = decode(m, segment_override);
        int32_t immediate = opcode == 0x69 ? awb_cpu_signed_value(fetch_word(m), 0x8000) :
                                             awb_cpu_signed_value(fetch_byte(m), 0x80);
        int32_t product = awb_cpu_signed_value(read_word_operand(m, op), 0x8000) * immediate;
        r[op.field] = (uint16_t)product;
        awb_cpu_multiply_flags(cpu, product < -32768 || product > 32767, true);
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
    case 0x80: case 0x82: /* 82 takes a byte immediate like 80; 83 is the sign-extended word form */
        op = decode(m, segment_override);
        byte = fetch_byte(m);
        value = (uint8_t)awb_cpu_alu(cpu, op.field, read_byte_operand(m, op), byte, 0x80);
        if (op.field != 7) write_byte_operand(m, op, value);
        return op.mode == 3 ? 2 : 6;
    case 0x81: case 0x83:
        op = decode(m, segment_override);
        word = opcode == 0x81 ? fetch_word(m) : fetch_byte(m);
        if (opcode == 0x83 && (word & 0x80)) word |= 0xff00;
        word = awb_cpu_alu(cpu, op.field, read_word_operand(m, op), word, 0x8000);
        if (op.field != 7) write_word_operand(m, op, word);
        if (op.mode == 3) return 1;
        return op.field == 7 ? 2 : 3;
    case 0x84: case 0x85: /* TEST r/m, r */
        op = decode(m, segment_override);
        if (opcode == 0x84)
            awb_cpu_logic_flags(cpu, read_byte_operand(m, op) & reg_byte(cpu, op.field), 0x80);
        else
            awb_cpu_logic_flags(cpu, read_word_operand(m, op) & r[op.field], 0x8000);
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
        case 2: cpu->ss = word; cpu->irq_inhibit = true; cpu->trap_inhibit = true; return 2;
        case 3: cpu->ds = word; return 2;
        default: return 0;
        }
    case 0x8f: /* POP r/m16 (/0): the pop, and its SP increment, come before the write. */
        op = decode(m, segment_override);
        if (op.field != 0) return 0;
        word = pop(m);
        write_word_operand(m, op, word);
        return op.mode == 3 ? 1 : 3;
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
    case 0x9b: return 9; /* WAIT (POLL): the manual has the CPU sample the POLLB pin, WSdev holds it low
                            and WonderSwan CPU Test sees no wait and no exception, so it is a one-byte no-op */
    case 0x9c: push(m, awb_cpu_flags_image(cpu)); return 2; /* PUSHF */
    case 0x9d: awb_cpu_restore_flags(cpu, pop(m)); return 3; /* POPF */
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
    case 0x6c: case 0x6d: case 0x6e: case 0x6f:
    case 0xa4: case 0xa5: case 0xa6: case 0xa7: case 0xaa: case 0xab:
    case 0xac: case 0xad: case 0xae: case 0xaf:
        return string_step(m, opcode, data_segment);
    case 0xa8:
        awb_cpu_logic_flags(cpu, reg_byte(cpu, 0) & fetch_byte(m), 0x80);
        return 2;
    case 0xa9:
        awb_cpu_logic_flags(cpu, r[AX] & fetch_word(m), 0x8000);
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
    case 0xc8: { /* ENTER (PREPARE): size imm16, then nesting level imm8 */
        uint16_t size = fetch_word(m);
        unsigned level = awb_cpu_enter_level(fetch_byte(m));
        push(m, r[BP]);
        uint16_t frame = r[SP];
        if (level > 0) {
            for (unsigned i = 1; i < level; ++i) {
                r[BP] = (uint16_t)(r[BP] - 2);
                push(m, read_word(m, cpu->ss, r[BP]));
            }
            push(m, frame);
        }
        r[BP] = frame;
        r[SP] = (uint16_t)(r[SP] - size);
        return level == 0 ? 8 : level == 1 ? 14 : 15 + 4 * level;
    }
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
    case 0xcc: /* INT3 */
        awb_cpu_enter_vector(m, 3);
        return 9;
    case 0xcd: /* INT n: fetch the operand first so the stacked IP follows it */
        byte = fetch_byte(m);
        awb_cpu_enter_vector(m, byte);
        return 10;
    case 0xce: /* INTO */
        if (!(cpu->flags & FLAG_OF)) return 6;
        awb_cpu_enter_vector(m, 4);
        return 13;
    case 0xcf:
        cpu->ip = pop(m);
        cpu->cs = pop(m);
        awb_cpu_restore_flags(cpu, pop(m));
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
    case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: case 0xde: case 0xdf:
        /* FPO1 coprocessor escape, handled as a no-op that takes one clock. It consumes the ModRM
         * byte and the displacement its addressing mode defines and makes no memory access.
         * Evidence in rank order: the manual's FPO1 row prints a memory operand with displacement
         * bytes, the V20 hardware corpus advances IP by the same lengths, and WonderSwan CPU Test
         * names no second byte. No V30MZ datum exists for the memory form (MEDIUM). */
        op = decode(m, segment_override);
        (void)op;
        return 1;
    case 0xf4: /* HLT; with IF clear it stays halted, see tests/fixtures/v30mz/README.md
                  "HLT with interrupts disabled (INT-06)" */
        cpu->halted = true; return 1;
    case 0xf5: cpu->flags ^= FLAG_CF; return 4;
    case 0xf6: case 0xf7: { /* TEST, NOT, NEG, MUL, IMUL */
        op = decode(m, segment_override);
        bool wide = opcode == 0xf7;
        uint16_t sign = wide ? 0x8000 : 0x80;
        if (op.field == 0) {
            uint16_t immediate = wide ? fetch_word(m) : fetch_byte(m);
            uint16_t current = wide ? read_word_operand(m, op) : read_byte_operand(m, op);
            awb_cpu_logic_flags(cpu, current & immediate, sign);
        } else if (op.field == 2 || op.field == 3) {
            uint16_t current = wide ? read_word_operand(m, op) : read_byte_operand(m, op);
            word = op.field == 2 ? (uint16_t)~current :
                   awb_cpu_add_sub(cpu, 0, current, sign, true, 0);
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
                int32_t result = awb_cpu_signed_value(lhs, sign) * awb_cpu_signed_value(rhs, sign);
                product = (uint32_t)result;
                overflow = result < -(int32_t)sign || result >= sign;
            }
            r[AX] = (uint16_t)product;
            if (wide) r[DX] = (uint16_t)(product >> 16);
            awb_cpu_multiply_flags(cpu, overflow, op.field == 5 || m->sphinx);
            return op.mode == 3 ? 3 : 5;
        } else if (op.field == 6 || op.field == 7) {
            /* DIV and IDIV: the divisor is read before AX or DX is written
             * (DIV AL, DIV AH, DIV DX overlap the dividend). */
            bool fault;
            unsigned clocks;
            if (wide && op.field == 6) {
                fault = awb_cpu_div16(cpu, read_word_operand(m, op));
                clocks = 23;
            } else if (wide) {
                fault = awb_cpu_idiv16(cpu, read_word_operand(m, op));
                clocks = 24;
            } else if (op.field == 7) {
                fault = awb_cpu_idiv8(cpu, read_byte_operand(m, op));
                clocks = 17;
            } else {
                fault = awb_cpu_div8(cpu, read_byte_operand(m, op));
                clocks = 15;
            }
            if (fault) return divide_error(m);
            return clocks + (op.mode == 3 ? 0 : 1);
        } else {
            return 0;
        }
        return op.mode == 3 ? 2 : 5;
    }
    case 0xf8: cpu->flags &= (uint16_t)~FLAG_CF; return 4;
    case 0xf9: cpu->flags |= FLAG_CF; return 4;
    case 0xfa: cpu->flags &= (uint16_t)~FLAG_IF; return 4;
    case 0xfb: /* STI delays an IRQ by one instruction only when it sets IF */
        if (!(cpu->flags & FLAG_IF)) cpu->irq_inhibit = true;
        cpu->flags |= FLAG_IF;
        return 4;
    case 0xfc: cpu->flags &= (uint16_t)~FLAG_DF; return 2;
    case 0xfd: cpu->flags |= FLAG_DF; return 2;
    case 0xfe: case 0xff: {
        op = decode(m, segment_override);
        if (op.field < 2) {
            bool wide = opcode == 0xff;
            word = wide ? read_word_operand(m, op) : read_byte_operand(m, op);
            uint16_t carry = cpu->flags & FLAG_CF;
            word = awb_cpu_add_sub(cpu, word, 1, wide ? 0x8000 : 0x80, op.field == 1, 0);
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
            /* FF /6 with the register SP stores SP - 2 like opcode 54 (same
             * sources); a memory operand and every other register push as read. */
            push(m, op.mode == 3 && op.reg == SP ? (uint16_t)(r[SP] - 2) : word);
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
    unsigned taken = awb_cpu_take_pending(m);
    if (taken) return taken;
    cpu->irq_inhibit = false;
    if (cpu->halted) return 1;

    bool armed = (cpu->flags & FLAG_TF) != 0; /* sampled before the instruction (D7) */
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
        case 0xf0: break; /* LOCK: one clock and no other effect; prefix and instruction are one step */
        case 0xf2: case 0xf3: repeat = opcode; continue;
        default: {
            unsigned cycles = execute_instruction(m, opcode, ip, segment_override, repeat);
            if (cycles) awb_cpu_finish_step(cpu, armed);
            return cycles ? cycles + override_clocks : 0;
        }
        }
        ++override_clocks;
    } while (cpu->ip != ip);
    /* A whole code segment of prefixes has no instruction to execute. */
    return 0;
}
