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
    awb_destroy(machine);
    return 0;
}
