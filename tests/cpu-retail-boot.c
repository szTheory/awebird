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
        0x36, 0x60,                   /* Fault identifies the opcode past the prefix. */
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
    assert(m->execution.opcode == 0x60);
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
    awb_destroy(machine);
    return 0;
}
