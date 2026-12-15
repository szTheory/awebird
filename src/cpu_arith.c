#include "cpu_internal.h"

/* Value and flag arithmetic for the CPU core. Nothing here touches the bus or
 * the stack: callers read the operands and write the results. */

void awb_cpu_logic_flags(awb_cpu *cpu, unsigned value, unsigned sign)
{
    cpu->flags &= (uint16_t)~(FLAG_CF | FLAG_PF | FLAG_AF | FLAG_ZF | FLAG_SF | FLAG_OF);
    if (value == 0) cpu->flags |= FLAG_ZF;
    if (value & sign) cpu->flags |= FLAG_SF;
    unsigned parity = value ^ (value >> 4);
    if ((0x9669u >> (parity & 15)) & 1) cpu->flags |= FLAG_PF;
}

void awb_cpu_daa(awb_cpu *cpu)
{
    uint8_t byte = (uint8_t)cpu->r[AX];
    bool adjust_low = (byte & 0x0f) > 9 || (cpu->flags & FLAG_AF) != 0;
    bool adjust_high = byte > 0x99 || (cpu->flags & FLAG_CF) != 0;
    uint8_t value = (uint8_t)(byte + (adjust_low ? 6 : 0) + (adjust_high ? 0x60 : 0));
    awb_cpu_logic_flags(cpu, value, 0x80);
    if (adjust_low) cpu->flags |= FLAG_AF;
    if (adjust_high) cpu->flags |= FLAG_CF;
    cpu->r[AX] = (uint16_t)((cpu->r[AX] & 0xff00u) | value);
}
