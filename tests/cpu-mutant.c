/* Test-only mutants of the CPU. src/cpu.c is built with awb_cpu_step renamed
 * to awb_cpu_step_real, and this shim takes its place. It drops one opcode
 * (AWB_MUTANT_DROP) or turns it into a no-op (AWB_MUTANT_NOP). */

#include "machine_internal.h"

unsigned awb_cpu_step_real(awb_machine *machine);

unsigned awb_cpu_step(awb_machine *machine)
{
    uint8_t opcode = awb_read(machine, ((uint32_t)machine->cpu.cs << 4) + machine->cpu.ip);
#ifdef AWB_MUTANT_DROP
    if (opcode == AWB_MUTANT_DROP) return 0;
#endif
#ifdef AWB_MUTANT_NOP
    if (opcode == AWB_MUTANT_NOP) {
        ++machine->cpu.ip;
        return 1;
    }
#endif
    return awb_cpu_step_real(machine);
}
