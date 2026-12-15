#include "machine_internal.h"
#undef NDEBUG
#include <assert.h>

#include <string.h>

static void program(awb_machine *machine, const uint8_t *bytes, size_t size)
{
    machine->cpu = (awb_cpu){.cs = 0x10, .ds = 0x20, .ss = 0x30, .flags = 2};
    memcpy(machine->ram + 0x100, bytes, size);
}

static void check_xor(awb_machine *m)
{
    static const uint8_t code[] = {
        0x33, 0xc0,               /* XOR AX, AX */
        0x33, 0x46, 0xfe,         /* XOR AX, [BP-2], using SS */
        0x33, 0xc3,               /* XOR AX, BX */
    };
    program(m, code, sizeof(code));
    m->cpu.r[BP] = 4;
    m->cpu.r[AX] = 0x1234;
    m->cpu.r[BX] = 0x0102;
    m->cpu.flags = 0x0a13;
    m->ram[0x202] = 0x07;         /* Same offset in DS is a decoy. */
    m->ram[0x302] = 0x01;
    m->ram[0x303] = 0x81;
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 0 && m->cpu.flags == 0x0246);
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 0x8101 && m->cpu.flags == 0x0282);
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 0x8003 && m->cpu.flags == 0x0286);
    assert(m->cpu.r[BX] == 0x0102 && m->ram[0x302] == 0x01 && m->ram[0x303] == 0x81);
}

static void check_mov(awb_machine *m)
{
    static const uint8_t code[] = {
        0x8b, 0x16, 0x03, 0x00,   /* MOV DX, [0003], using DS */
        0x8b, 0xe2,               /* MOV SP, DX */
    };
    program(m, code, sizeof(code));
    m->cpu.flags = 0x0ad7;
    m->ram[0x203] = 0x78;
    m->ram[0x204] = 0x56;
    assert(awb_cpu_step(m) && m->cpu.r[DX] == 0x5678);
    assert(awb_cpu_step(m) && m->cpu.r[SP] == 0x5678);
    assert(m->cpu.flags == 0x0ad7 && m->cpu.ip == sizeof(code));
}

static void check_call_return(awb_machine *m)
{
    static const uint8_t code[] = {
        0xeb, 0x01,               /* JMP to offset 3 */
        0xc3,                     /* Inner subroutine */
        0xe8, 0x01, 0x00,         /* CALL +1 from offset 6 to offset 7 */
        0xf4,
        0xe8, 0xf8, 0xff,         /* CALL -8 from offset 10 to offset 2 */
        0xc3,
    };
    program(m, code, sizeof(code));
    m->cpu.r[SP] = 0x40;
    assert(awb_cpu_step(m) && m->cpu.ip == 3);
    assert(awb_cpu_step(m) && m->cpu.ip == 7 && m->cpu.r[SP] == 0x3e);
    assert(m->ram[0x33e] == 6 && m->ram[0x33f] == 0);
    assert(awb_cpu_step(m) && m->cpu.ip == 2 && m->cpu.r[SP] == 0x3c);
    assert(m->ram[0x33c] == 10 && m->ram[0x33d] == 0);
    assert(awb_cpu_step(m) && m->cpu.ip == 10 && m->cpu.r[SP] == 0x3e);
    assert(awb_cpu_step(m) && m->cpu.ip == 6 && m->cpu.r[SP] == 0x40);
    assert(awb_cpu_step(m) && m->cpu.halted && m->cpu.cs == 0x10 && m->cpu.flags == 2);
}

static void check_immediate_mov(awb_machine *m)
{
    static const uint8_t code[] = {
        0x36, 0xc7, 0x06, 0x05, 0x00, 0x34, 0x12, /* MOV word [SS:0005],1234h */
        0xc6, 0x06, 0x05, 0x00, 0xa5,             /* MOV byte [DS:0005],a5h */
        0xc7, 0xc0, 0x78, 0x56,                   /* MOV AX,5678h */
        0xc6, 0xc4, 0x9a,                         /* MOV AH,9ah */
        0xc6, 0xce, 0x1a,                         /* Invalid /1 */
    };
    program(m, code, sizeof(code));
    m->cpu.flags = 0x0ad7;
    m->ram[0x205] = 0;
    m->ram[0x206] = 0x55;
    assert(awb_cpu_step(m) && m->ram[0x305] == 0x34 && m->ram[0x306] == 0x12);
    assert(m->ram[0x205] == 0 && m->ram[0x206] == 0x55);
    assert(awb_cpu_step(m) && m->ram[0x205] == 0xa5 && m->ram[0x206] == 0x55);
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 0x5678);
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 0x9a78 && m->cpu.flags == 0x0ad7);
    m->cpu.r[DX] = 0x1234;
    assert(!awb_cpu_step(m) && m->cpu.r[DX] == 0x1234);
}

static void check_far_call(awb_machine *m)
{
    static const uint8_t code[] = {
        0x26, 0x9a, 0x04, 0x00, 0x40, 0x00, /* ES override must not redirect the stack. */
        0xf4,
    };
    program(m, code, sizeof(code));
    m->cpu.es = 0x50;
    m->cpu.r[SP] = 0x40;
    m->ram[0x404] = 0xcb;
    m->ram[0x53c] = 0xee;
    assert(awb_cpu_step(m) && m->cpu.cs == 0x40 && m->cpu.ip == 4);
    assert(m->cpu.r[SP] == 0x3c && m->ram[0x53c] == 0xee);
    assert(m->ram[0x33c] == 6 && m->ram[0x33d] == 0);
    assert(m->ram[0x33e] == 0x10 && m->ram[0x33f] == 0);
    assert(awb_cpu_step(m) && m->cpu.cs == 0x10 && m->cpu.ip == 6 && m->cpu.r[SP] == 0x40);
    assert(awb_cpu_step(m) && m->cpu.halted && m->cpu.flags == 2);
}

static void check_prefixes(awb_machine *m)
{
    static const uint8_t code[] = {
        0x3e, 0x36, 0xa0, 0x20, 0x00, /* Final override wins, MOV AL,[SS:20h]. */
        0xa0, 0x20, 0x00,             /* Segment resets to DS. */
        0x36, 0xf3, 0xa4,             /* REP MOVSB, SS source, ES destination. */
        0xf3, 0x2e, 0xa4,             /* REP and segment prefixes in the other order. */
        0x36, 0x62,                   /* Fault identifies the opcode past the prefix. */
    };
    program(m, code, sizeof(code));
    m->cpu.es = 0x50;
    m->cpu.r[SI] = 0x20;
    m->cpu.r[DI] = 0x30;
    m->ram[0x220] = 0x11;
    m->ram[0x320] = 0x22;
    m->ram[0x321] = 0x33;
    m->ram[0x122] = 0x44;
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 0x22);
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 0x11);
    m->cpu.r[CX] = 2;
    assert(awb_cpu_step(m) && m->cpu.ip == 8 && m->ram[0x530] == 0x22);
    assert(awb_cpu_step(m) && m->cpu.ip == 11 && m->ram[0x531] == 0x33);
    m->cpu.r[CX] = 1;
    assert(awb_cpu_step(m) && m->cpu.ip == 14 && m->ram[0x532] == 0x44);
    assert(!awb_cpu_step(m) && m->execution.instruction_address == 0x10f);
    assert(m->execution.opcode == 0x62);
}

static void check_stack_registers(awb_machine *m)
{
    static const uint8_t code[] = {0x60, 0x61, 0x1e, 0x1f};
    static const uint16_t initial[] = {
        0xa101, 0xc202, 0xd303, 0xb404, 0x0040, 0xb505, 0x5606, 0xd707
    };
    program(m, code, sizeof(code));
    memcpy(m->cpu.r, initial, sizeof(initial));
    m->cpu.flags = 0x0ad7;
    assert(awb_cpu_step(m) && m->cpu.r[SP] == 0x30);
    for (unsigned i = 0; i < 8; ++i) {
        unsigned address = 0x33e - 2 * i;
        assert(m->ram[address] == (uint8_t)initial[i]);
        assert(m->ram[address + 1] == (uint8_t)(initial[i] >> 8));
        if (i != SP) m->cpu.r[i] = 0;
    }
    m->ram[0x336] = 0x99; /* POPA must skip the saved SP slot. */
    assert(awb_cpu_step(m) && !memcmp(m->cpu.r, initial, sizeof(initial)));
    m->cpu.ds = 0x0520;
    assert(awb_cpu_step(m) && m->cpu.r[SP] == 0x3e);
    assert(m->ram[0x33e] == 0x20 && m->ram[0x33f] == 0x05);
    m->cpu.ds = 0;
    assert(awb_cpu_step(m) && m->cpu.ds == 0x0520 && m->cpu.r[SP] == 0x40);
    assert(m->cpu.flags == 0x0ad7);
}

static void check_signed_immediate_group(awb_machine *m)
{
    static const struct {
        uint16_t input, output, flags;
        uint8_t imm;
    } cases[] = {
        {0x7fff, 0x8000, 0x0a96, 0x01}, /* ADD */
        {0x1234, 0xffff, 0x0286, 0xff}, /* OR */
        {0xffff, 0x0000, 0x0257, 0x00}, /* ADC */
        {0x0000, 0xffff, 0x0297, 0x00}, /* SBB */
        {0xf0a5, 0xf080, 0x0282, 0x80}, /* AND */
        {0x8000, 0x7fff, 0x0a16, 0x01}, /* SUB */
        {0x00ff, 0xff00, 0x0286, 0xff}, /* XOR */
        {0x0000, 0x0000, 0x0213, 0xff}, /* CMP leaves the operand intact. */
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        uint8_t code[] = {0x83, (uint8_t)(0xc0 | (i << 3)), cases[i].imm};
        program(m, code, sizeof(code));
        m->cpu.r[AX] = cases[i].input;
        m->cpu.flags = 0x0203; /* Carry in for ADC and SBB. */
        assert(awb_cpu_step(m) && m->cpu.r[AX] == cases[i].output);
        assert(m->cpu.flags == cases[i].flags && m->cpu.ip == 3);
    }
    static const uint8_t memory[] = {0xf8, 0x83, 0x46, 0xfe, 0xff};
    program(m, memory, sizeof(memory)); /* CLC, then ADD word [BP-2], -1. */
    m->cpu.r[BP] = 4;
    m->cpu.flags = 0x0ad7;
    m->ram[0x302] = 0x00;
    m->ram[0x303] = 0x01;
    assert(awb_cpu_step(m) && m->cpu.flags == 0x0ad6);
    assert(awb_cpu_step(m) && m->cpu.flags == 0x0207);
    assert(m->ram[0x302] == 0xff && m->ram[0x303] == 0 && m->cpu.ip == 5);
}

static void check_cmp_jbe(awb_machine *m)
{
    static const uint8_t code[] = {
        0x3d, 0x01, 0x00, /* CMP AX, 1. */
        0x76, 0x02,       /* JBE +2, from offset 5 to offset 7. */
        0x90, 0x90, 0xf4,
    };
    for (uint16_t lhs = 0; lhs <= 2; ++lhs) {
        program(m, code, sizeof(code));
        m->cpu.r[AX] = lhs;
        assert(awb_cpu_step(m) && m->cpu.r[AX] == lhs);
        assert((m->cpu.flags & 0x41) == (lhs == 0 ? 1 : lhs == 1 ? 0x40 : 0));
        uint16_t flags = m->cpu.flags;
        assert(awb_cpu_step(m) && m->cpu.ip == (lhs <= 1 ? 7 : 5));
        assert(m->cpu.flags == flags);
    }
    program(m, code, sizeof(code));
    m->cpu.r[AX] = 0x8000;
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 0x8000 && m->cpu.flags == 0x0816);
    assert(awb_cpu_step(m) && m->cpu.ip == 5); /* JBE is unsigned. */
}

static void check_word_shifts(awb_machine *m)
{
    static const struct {
        uint8_t extension;
        uint16_t input, output, flags;
    } cases[] = {
        {0, 0x8000, 0x0001, 0x0ad7}, /* ROL */
        {1, 0x0001, 0x8000, 0x0ad7}, /* ROR */
        {2, 0x8000, 0x0001, 0x0ad7}, /* RCL */
        {3, 0x0001, 0x8000, 0x0ad7}, /* RCR */
        {4, 0x8000, 0x0000, 0x0a47}, /* SHL */
        {5, 0x8001, 0x4000, 0x0a07}, /* SHR */
        {7, 0x8001, 0xc000, 0x0287}, /* SAR */
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        uint8_t code[] = {0xd1, (uint8_t)(0xc0 | (cases[i].extension << 3))};
        program(m, code, sizeof(code));
        m->cpu.r[AX] = cases[i].input;
        m->cpu.flags = 0x02d7; /* CF is also the carry input for RCL/RCR. */
        assert(awb_cpu_step(m) && m->cpu.r[AX] == cases[i].output);
        unsigned mask = cases[i].extension < 4 ? 0xffff : 0xffef;
        assert((m->cpu.flags & mask) == cases[i].flags && m->cpu.ip == 2);
    }

    static const uint8_t memory[] = {0xd1, 0x66, 0xfe}; /* SHL word [BP-2], 1. */
    program(m, memory, sizeof(memory));
    m->cpu.r[BP] = 4;
    m->ram[0x202] = 0x99;
    m->ram[0x302] = 0x01;
    m->ram[0x303] = 0x01;
    assert(awb_cpu_step(m) && m->ram[0x302] == 0x02 && m->ram[0x303] == 0x02);
    assert(m->ram[0x202] == 0x99 && m->cpu.ip == 3);
}

static void check_out_dx_ax(awb_machine *m)
{
    static const uint8_t code[] = {0xef};
    program(m, code, sizeof(code));
    m->cpu.r[AX] = 0x12fe;
    m->cpu.r[DX] = 0x00c2;
    m->cpu.flags = 0x0ad7;
    m->ports[0xc2] = m->ports[0xc3] = 0;
    assert(awb_cpu_step(m) && m->ports[0xc2] == 0xfe && m->ports[0xc3] == 0x12);
    assert(m->cpu.r[AX] == 0x12fe && m->cpu.r[DX] == 0x00c2 && m->cpu.flags == 0x0ad7);
}

static void check_jnc(awb_machine *m)
{
    static const uint8_t forward[] = {0x73, 0x02};
    program(m, forward, sizeof(forward));
    m->cpu.flags = 0x0242; /* ZF set, carry clear. */
    assert(awb_cpu_step(m) == 4 && m->cpu.ip == 4 && m->cpu.flags == 0x0242);
    program(m, forward, sizeof(forward));
    m->cpu.flags = 0x0203;
    assert(awb_cpu_step(m) == 1 && m->cpu.ip == 2 && m->cpu.flags == 0x0203);

    static const uint8_t backward[] = {0x73, 0xfc};
    program(m, backward, sizeof(backward));
    assert(awb_cpu_step(m) == 4 && m->cpu.ip == 0xfffe);
}

static void check_lea(awb_machine *m)
{
    static const uint8_t code[] = {
        0x36, 0x8d, 0x42, 0xfa, /* LEA AX, [BP+SI-6], with SS prefix. */
        0x8d, 0x8b, 0xf0, 0xff, /* LEA CX, [BP+DI-16], disp16. */
        0x8d, 0x16, 0x34, 0x12, /* LEA DX, [1234h], direct offset. */
        0x8d, 0xda,             /* Register-source encoding is invalid. */
    };
    program(m, code, sizeof(code));
    m->cpu.r[BP] = 0xfff8;
    m->cpu.r[SI] = 0x0010;
    m->cpu.r[DI] = 0x0028;
    m->cpu.r[BX] = 0xabcd;
    m->cpu.flags = 0x0ad7;
    m->ram[0x302] = 0x99; /* LEA yields the offset, never the bytes at that address. */
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 2);
    assert(awb_cpu_step(m) && m->cpu.r[CX] == 0x10);
    assert(awb_cpu_step(m) && m->cpu.r[DX] == 0x1234 && m->cpu.ip == 12);
    assert(!awb_cpu_step(m) && m->cpu.r[BX] == 0xabcd && m->cpu.flags == 0x0ad7);
}

static void check_dec_register(awb_machine *m)
{
    static const uint8_t code[] = {0x49, 0x4c, 0x4f}; /* DEC CX, SP, DI. */
    program(m, code, sizeof(code));
    m->cpu.r[CX] = 1;
    m->cpu.r[SP] = 0x8000;
    m->cpu.r[DI] = 0;
    m->cpu.flags = 0x0203;
    assert(awb_cpu_step(m) && m->cpu.r[CX] == 0 && m->cpu.flags == 0x0247);
    m->cpu.flags = 0x0202;
    assert(awb_cpu_step(m) && m->cpu.r[SP] == 0x7fff && m->cpu.flags == 0x0a16);
    assert(awb_cpu_step(m) && m->cpu.r[DI] == 0xffff && m->cpu.flags == 0x0296);
}

static void check_adjacent_forms(awb_machine *m)
{
    static const uint8_t code[] = {
        0x47,                   /* INC DI preserves carry on wrap. */
        0x88, 0x66, 0xfe,       /* MOV [BP-2], AH, using SS. */
        0x6a, 0x80,             /* PUSH -128 */
        0x6a, 0x7f,             /* PUSH 127 */
    };
    program(m, code, sizeof(code));
    m->cpu.flags = 0x0203;
    m->cpu.r[DI] = 0xffff;
    m->cpu.r[AX] = 0x1234;
    m->cpu.r[SP] = 0x40;
    m->cpu.r[BP] = 4;
    m->ram[0x202] = 0x56;
    m->ram[0x303] = 0x78;
    assert(awb_cpu_step(m) && m->cpu.r[DI] == 0 && m->cpu.flags == 0x0257);
    assert(awb_cpu_step(m) && m->ram[0x302] == 0x12 && m->ram[0x303] == 0x78);
    assert(m->ram[0x202] == 0x56 && m->cpu.r[AX] == 0x1234);
    assert(awb_cpu_step(m) && m->cpu.r[SP] == 0x3e);
    assert(m->ram[0x33e] == 0x80 && m->ram[0x33f] == 0xff);
    assert(awb_cpu_step(m) && m->cpu.r[SP] == 0x3c);
    assert(m->ram[0x33c] == 0x7f && m->ram[0x33d] == 0);
    assert(m->cpu.ip == sizeof(code) && m->cpu.flags == 0x0257);
}

static void check_compiled_string_paths(awb_machine *m)
{
    static const uint8_t code[] = {
        0x36, 0xad,       /* LODSW from SS:SI */
        0xf3, 0xa5,       /* REP MOVSW from DS:SI to ES:DI */
        0xf2, 0xae,       /* REPNE SCASB finds the byte at ES:DI+1 */
    };
    program(m, code, sizeof(code));
    m->cpu.es = 0x50;
    m->cpu.r[SI] = 0x30;
    m->cpu.r[DI] = 0x50;
    m->cpu.r[CX] = 2;
    m->ram[0x330] = 0x5a;
    m->ram[0x331] = 0xc3;
    memcpy(m->ram + 0x232, "\x12\x34\x56\x78", 4);
    m->ram[0x554] = 0x01;
    m->ram[0x555] = 0x5a;
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 0xc35a && m->cpu.r[SI] == 0x32);
    assert(awb_cpu_step(m) && m->cpu.ip == 2 && m->cpu.r[CX] == 1);
    assert(awb_cpu_step(m) && m->cpu.ip == 4 && m->cpu.r[CX] == 0);
    assert(memcmp(m->ram + 0x550, "\x12\x34\x56\x78", 4) == 0);
    m->cpu.r[CX] = 3;
    assert(awb_cpu_step(m) && m->cpu.ip == 4 && m->cpu.r[CX] == 2);
    assert(awb_cpu_step(m) && m->cpu.ip == 6 && m->cpu.r[CX] == 1);
    assert(m->cpu.r[DI] == 0x56 && m->cpu.r[SI] == 0x36 && (m->cpu.flags & 0x40));
}

static void check_compiled_arithmetic(awb_machine *m)
{
    static const uint8_t code[] = {
        0x81, 0xf9, 0x00, 0x00, /* CMP CX,0 */
        0x7c, 0x01,             /* JL skips HLT */
        0xf4,
        0xd0, 0xe4,             /* SHL AH,1 */
        0xc1, 0xe1, 0x20,       /* SHL CX,32, masked to zero */
        0x27,                   /* DAA */
        0x6b, 0xdb, 0xff,       /* IMUL BX,BX,-1 */
        0xf7, 0xe2,             /* MUL DX */
    };
    program(m, code, sizeof(code));
    m->cpu.r[AX] = 0x8142;
    m->cpu.r[CX] = 0xffff;
    m->cpu.r[BX] = 0x8000;
    m->cpu.r[DX] = 0x0100;
    assert(awb_cpu_step(m) && m->cpu.r[CX] == 0xffff && (m->cpu.flags & 0x80));
    assert(awb_cpu_step(m) && m->cpu.ip == 7 && !m->cpu.halted);
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 0x0242 && (m->cpu.flags & 0x801) == 0x801);
    m->cpu.flags &= (uint16_t)~0x84;
    assert(awb_cpu_step(m) && m->cpu.r[CX] == 0xffff && (m->cpu.flags & 0x85) == 0x85);
    /* SHL CX,32 above masks to zero: it clears AF and OF = CF xor top bit = 0.
     * DAA on AL=42 with CF set adds 60: A2, CF set, AF clear, OF set (66 + 96
     * overflows), SF set, ZF and PF clear. */
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 0x02a2 && (m->cpu.flags & 0x8d5) == 0x881);
    assert(awb_cpu_step(m) && m->cpu.r[BX] == 0x8000 && (m->cpu.flags & 0x801) == 0x801);
    assert(awb_cpu_step(m) && m->cpu.r[AX] == 0xa200 && m->cpu.r[DX] == 2);
    /* The retail-boot machine is the original console (sphinx false), so MUL
     * clears ZF along with AF, PF and SF; DX is nonzero so CF and OF stay set. */
    assert(!m->sphinx);
    assert((m->cpu.flags & 0x8d5) == 0x801 && m->cpu.ip == sizeof(code));
}

static void check_indirect_far_control(awb_machine *m)
{
    static const uint8_t code[] = {
        0x26, 0xc5, 0x1e, 0x30, 0x00, /* LDS BX,ES:[30h] */
        0xff, 0x1f,                   /* CALL FAR [BX] */
    };
    program(m, code, sizeof(code));
    m->cpu.es = 0x40;
    m->cpu.r[SP] = 0x80;
    memcpy(m->ram + 0x430, "\x03\x00\x50\x00", 4); /* DS:BX <- 0050:0003 */
    memcpy(m->ram + 0x503, "\x20\x00\x60\x00", 4); /* Target 0060:0020 */
    memcpy(m->ram + 0x620, "\xca\x04\x00", 3);     /* RETF 4 */
    assert(awb_cpu_step(m) && m->cpu.r[BX] == 3 && m->cpu.ds == 0x50);
    assert(awb_cpu_step(m) && m->cpu.cs == 0x60 && m->cpu.ip == 0x20);
    assert(m->cpu.r[SP] == 0x7c && m->ram[0x37c] == 7 && m->ram[0x37e] == 0x10);
    assert(awb_cpu_step(m) && m->cpu.cs == 0x10 && m->cpu.ip == 7);
    assert(m->cpu.r[SP] == 0x84 && m->cpu.flags == 2);
}

int main(void)
{
    awb_machine *machine = awb_create(NULL);
    assert(machine);
    check_xor(machine);
    check_mov(machine);
    check_call_return(machine);
    static const uint8_t wrap[] = {0xe8, 0xfc, 0xff}; /* 0003 - 4 = FFFF. */
    program(machine, wrap, sizeof(wrap));
    machine->cpu.r[SP] = 0x40;
    assert(awb_cpu_step(machine) && machine->cpu.ip == 0xffff);
    assert(machine->ram[0x33e] == 3 && machine->ram[0x33f] == 0);
    check_immediate_mov(machine);
    check_far_call(machine);
    check_prefixes(machine);
    check_stack_registers(machine);
    check_signed_immediate_group(machine);
    check_cmp_jbe(machine);
    check_word_shifts(machine);
    check_out_dx_ax(machine);
    check_jnc(machine);
    check_lea(machine);
    check_dec_register(machine);
    check_adjacent_forms(machine);
    check_compiled_string_paths(machine);
    check_compiled_arithmetic(machine);
    check_indirect_far_control(machine);
    awb_destroy(machine);
    return 0;
}
