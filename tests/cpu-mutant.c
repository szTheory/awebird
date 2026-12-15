/* Test-only mutants of the CPU. src/cpu.c and src/cpu_trap.c are built with
 * awb_cpu_step renamed to awb_cpu_step_real, and this shim takes its place.
 * Each build carries exactly one mutant, chosen by a macro. Opcode mutants
 * read the first opcode byte at CS:IP:
 *   AWB_MUTANT_DROP=<op>          drop the opcode (report it unsupported)
 *   AWB_MUTANT_NOP=<op>           turn it into a one-byte no-op
 *   AWB_MUTANT_SKIP_OUT=<op>      skip the port write of a one-byte OUT, keep its clocks
 *   AWB_MUTANT_DROP_LO=<op> with AWB_MUTANT_DROP_HI=<op>   drop every opcode in the range
 *   AWB_MUTANT_NOP_LO=<op> with AWB_MUTANT_NOP_HI=<op>     turn every opcode in the range into
 *                                 a no-op that skips the opcode byte and its ModRM byte
 * Group forms are picked by the ModRM reg field of the byte after the opcode, and the
 * opcode is looked for after any segment override, LOCK or REP prefix bytes:
 *   AWB_MUTANT_DROP_SUB=<op> with AWB_MUTANT_SUB=<n>   drop the form <op> /<n>
 *   AWB_MUTANT_NOP_SUB=<op> with AWB_MUTANT_SUB=<n>    turn it into a no-op that skips
 *                                 its prefixes and its opcode byte
 * Behavior mutants:
 *   AWB_MUTANT_WAIT_SKIPS_BYTE    WAIT (9B) also skips the byte after it
 *   AWB_MUTANT_FPO1_MODRM_ONLY    D8 to DF with a displacement consume only the ModRM byte
 *   AWB_MUTANT_NO_TRAP            the single-step trap is never taken
 *   AWB_MUTANT_NO_WINDOW=<op>     the IRQ inhibit window after <op> is closed
 *   AWB_MUTANT_ALWAYS_WINDOW=<op> <op> always opens the window, whatever IF was
 *   AWB_MUTANT_TRAP_AFTER=<op>    <op> leaves a trap pending when TF was set, which
 *                                 ignores the trap inhibit after an SS load
 *   AWB_MUTANT_PREFIX_CLOSES_WINDOW  an IRQ is taken between a prefix byte and its
 *                                 instruction when the previous one opened the window
 *   AWB_MUTANT_TF_AFTER           TF is sampled after the instruction, so an
 *                                 instruction that sets TF is trapped at once
 *   AWB_MUTANT_REP_RESTART_SKIPS  a repeated string instruction restarts one byte
 *                                 past its first prefix instead of at it
 *   AWB_MUTANT_TRAP_FIRST         a pending trap is taken ahead of an acceptable IRQ
 *   AWB_MUTANT_HLT_WAKE           an IRQ line wakes HLT even with IF clear
 *   AWB_MUTANT_POPF_WHOLE         POPF stores the whole popped word
 *   AWB_MUTANT_IRET_WHOLE         IRET stores the whole popped flags word
 * Arithmetic behavior mutants, applied after the real step to the instruction that ran
 * (found after its prefixes, with its ModRM reg field and the state taken before it):
 *   AWB_MUTANT_DIV_ERROR_IP_EARLY a divide error (DIV, IDIV, AAM) stacks IP one byte early
 *   AWB_MUTANT_DAA_OF_CLEARED     DAA clears OF
 *   AWB_MUTANT_SHIFT_AF_COUNT0    a shift by one of D0 to D3 with a masked count of zero
 *                                 restores the AF it had before
 *   AWB_MUTANT_SHIFT_OF_COUNT1_ONLY  OF is set only for a count of one: any other count
 *                                 of D0 to D3 restores the OF it had before
 *   AWB_MUTANT_MULU_ZF_FIXED      MUL (F6 /4, F7 /4) leaves ZF clear on both models
 *   AWB_MUTANT_PUSH_SP_OLD        PUSH SP (54, or FF /6 with mod 3 and rm 4) rewrites the pushed
 *                                 word to the SP from before the step
 *   AWB_MUTANT_POP_SP_INC_WINS    POP SP (8F /0 with mod 3 and rm 4) ends with the incremented SP
 *                                 (the SP from before the step plus 2) instead of the popped word
 * Function-level mutants replace one function of src/cpu_arith.c (built under a _real
 * name in a private object library) with a wrapper defined below:
 *   AWB_MUTANT_FN_BOUND_UNSIGNED  BOUND compares value and bounds as unsigned numbers
 *   AWB_MUTANT_FN_BOUND_EQUAL_OUT BOUND reports a fault on equality with a bound
 *   AWB_MUTANT_FN_IDIV_B_M128_OK  IDIV byte accepts the quotient -128
 *   AWB_MUTANT_FN_IDIV_W_M32768_OK IDIV word accepts the quotient -32768
 *   AWB_MUTANT_FN_ENTER_LEVEL_MASK4     ENTER masks its level to four bits
 *   AWB_MUTANT_FN_ENTER_LEVEL_UNMASKED  ENTER uses its level operand unmasked */

#include "cpu_internal.h"

unsigned awb_cpu_step_real(awb_machine *machine);

#if defined(AWB_MUTANT_FN_BOUND_UNSIGNED) || defined(AWB_MUTANT_FN_BOUND_EQUAL_OUT) || \
    defined(AWB_MUTANT_FN_IDIV_B_M128_OK) || defined(AWB_MUTANT_FN_IDIV_W_M32768_OK) || \
    defined(AWB_MUTANT_FN_ENTER_LEVEL_MASK4) || defined(AWB_MUTANT_FN_ENTER_LEVEL_UNMASKED)
/* The four wrapped functions, each defined under its original name; all but the
 * mutated one pass straight through to the renamed real function. */
bool awb_cpu_bound_fault_real(int16_t value, int16_t lower, int16_t upper);
bool awb_cpu_idiv8_real(awb_cpu *cpu, uint8_t divisor);
bool awb_cpu_idiv16_real(awb_cpu *cpu, uint16_t divisor);
unsigned awb_cpu_enter_level_real(uint8_t operand);

unsigned awb_cpu_enter_level(uint8_t operand)
{
#if defined(AWB_MUTANT_FN_ENTER_LEVEL_MASK4)
    return operand & 15u;
#elif defined(AWB_MUTANT_FN_ENTER_LEVEL_UNMASKED)
    return operand;
#else
    return awb_cpu_enter_level_real(operand);
#endif
}

bool awb_cpu_bound_fault(int16_t value, int16_t lower, int16_t upper)
{
#if defined(AWB_MUTANT_FN_BOUND_UNSIGNED)
    return (uint16_t)value < (uint16_t)lower || (uint16_t)value > (uint16_t)upper;
#elif defined(AWB_MUTANT_FN_BOUND_EQUAL_OUT)
    return awb_cpu_bound_fault_real(value, lower, upper) || value == lower || value == upper;
#else
    return awb_cpu_bound_fault_real(value, lower, upper);
#endif
}

bool awb_cpu_idiv8(awb_cpu *cpu, uint8_t divisor)
{
#ifdef AWB_MUTANT_FN_IDIV_B_M128_OK
    if (divisor != 0 && (int16_t)cpu->r[AX] / (int8_t)divisor == -128) {
        int64_t remainder = (int16_t)cpu->r[AX] % (int8_t)divisor;
        uint16_t cf_of = cpu->flags & (FLAG_CF | FLAG_OF);
        awb_cpu_logic_flags(cpu, 0x80, 0x80);
        cpu->flags |= cf_of;
        cpu->r[AX] = (uint16_t)(((uint8_t)remainder << 8) | 0x80);
        return false;
    }
#endif
    return awb_cpu_idiv8_real(cpu, divisor);
}

bool awb_cpu_idiv16(awb_cpu *cpu, uint16_t divisor)
{
#ifdef AWB_MUTANT_FN_IDIV_W_M32768_OK
    int64_t dividend = (int32_t)(((uint32_t)cpu->r[DX] << 16) | cpu->r[AX]);
    if (divisor != 0 && dividend / (int16_t)divisor == -32768) {
        cpu->r[AX] = 0x8000;
        cpu->r[DX] = (uint16_t)(dividend % (int16_t)divisor);
        cpu->flags &= (uint16_t)~(FLAG_AF | FLAG_PF | FLAG_SF | FLAG_ZF);
        return false;
    }
#endif
    return awb_cpu_idiv16_real(cpu, divisor);
}
#endif

unsigned awb_cpu_step(awb_machine *machine)
{
    awb_cpu *cpu = &machine->cpu;
    uint8_t opcode = awb_read(machine, ((uint32_t)cpu->cs << 4) + cpu->ip);
    (void)opcode;
    unsigned prefixes = 0;
    uint8_t group_opcode = opcode;
    while (prefixes < 4 && (group_opcode == 0x26 || group_opcode == 0x2e || group_opcode == 0x36 ||
                            group_opcode == 0x3e || group_opcode == 0xf0 || group_opcode == 0xf2 ||
                            group_opcode == 0xf3)) {
        ++prefixes;
        group_opcode = awb_read(machine, ((uint32_t)cpu->cs << 4) + (uint16_t)(cpu->ip + prefixes));
    }
    uint8_t group_modrm = awb_read(machine, ((uint32_t)cpu->cs << 4) +
                                                (uint16_t)(cpu->ip + prefixes + 1));
    unsigned group_sub = (group_modrm >> 3) & 7;
    (void)group_opcode; (void)group_sub; (void)group_modrm;
#ifdef AWB_MUTANT_DROP_SUB
    if (group_opcode == AWB_MUTANT_DROP_SUB && group_sub == AWB_MUTANT_SUB) return 0;
#endif
#ifdef AWB_MUTANT_NOP_SUB
    if (group_opcode == AWB_MUTANT_NOP_SUB && group_sub == AWB_MUTANT_SUB) {
        cpu->ip = (uint16_t)(cpu->ip + prefixes + 1);
        return 1;
    }
#endif
#ifdef AWB_MUTANT_DROP
    if (opcode == AWB_MUTANT_DROP) return 0;
#endif
#ifdef AWB_MUTANT_NOP
    if (opcode == AWB_MUTANT_NOP) {
        ++cpu->ip;
        return 1;
    }
#endif
#ifdef AWB_MUTANT_DROP_LO
    if (opcode >= AWB_MUTANT_DROP_LO && opcode <= AWB_MUTANT_DROP_HI) return 0;
#endif
#ifdef AWB_MUTANT_NOP_LO
    /* A one-byte no-op of an escape would leave its ModRM byte to run as an instruction and
     * make the failure depend on that byte; the range no-op skips both bytes instead. */
    if (opcode >= AWB_MUTANT_NOP_LO && opcode <= AWB_MUTANT_NOP_HI) {
        cpu->ip = (uint16_t)(cpu->ip + 2);
        return 1;
    }
#endif
#ifdef AWB_MUTANT_SKIP_OUT
    if (opcode == AWB_MUTANT_SKIP_OUT) {
        ++cpu->ip;
        return 6;
    }
#endif
    unsigned irq_lines = machine->ports[0xb2] & machine->ports[0xb4];
    bool irq_acceptable = irq_lines && (cpu->flags & FLAG_IF) && !cpu->irq_inhibit;
#ifdef AWB_MUTANT_HLT_WAKE
    if (cpu->halted && irq_lines && !(cpu->flags & FLAG_IF)) cpu->halted = false;
#endif
#ifdef AWB_MUTANT_TRAP_FIRST
    if (cpu->trap_pending && irq_acceptable) {
        awb_cpu_enter_vector(machine, 1);
        return 25;
    }
#endif
    /* An instruction runs only when no entry is taken and the CPU is not halted. */
#ifdef AWB_MUTANT_PREFIX_CLOSES_WINDOW
    if (cpu->irq_inhibit && (opcode == 0x26 || opcode == 0x2e || opcode == 0x36 || opcode == 0x3e ||
                             opcode == 0xf0 || opcode == 0xf2 || opcode == 0xf3)) {
        cpu->irq_inhibit = false;
        irq_acceptable = irq_lines && (cpu->flags & FLAG_IF);
    }
#endif
    bool executes = !irq_acceptable && !cpu->trap_pending && !cpu->halted;
    bool tf_before = (cpu->flags & FLAG_TF) != 0;
    uint16_t sp_before = cpu->r[SP];
    uint16_t ip_before = cpu->ip;
    uint16_t popped = 0;
    uint16_t flags_before = cpu->flags;
    uint8_t cl_before = (uint8_t)cpu->r[CX];
#if defined(AWB_MUTANT_POPF_WHOLE)
    popped = read_word(machine, cpu->ss, cpu->r[SP]);
#elif defined(AWB_MUTANT_IRET_WHOLE)
    popped = read_word(machine, cpu->ss, (uint16_t)(cpu->r[SP] + 4));
#endif
    (void)executes; (void)tf_before; (void)sp_before; (void)ip_before; (void)popped;
    (void)flags_before; (void)cl_before;

    unsigned clocks = awb_cpu_step_real(machine);

#ifdef AWB_MUTANT_NO_TRAP
    cpu->trap_pending = false;
#endif
#ifdef AWB_MUTANT_NO_WINDOW
    if (executes && opcode == AWB_MUTANT_NO_WINDOW) cpu->irq_inhibit = false;
#endif
#ifdef AWB_MUTANT_ALWAYS_WINDOW
    if (executes && opcode == AWB_MUTANT_ALWAYS_WINDOW) cpu->irq_inhibit = true;
#endif
#ifdef AWB_MUTANT_TRAP_AFTER
    if (executes && opcode == AWB_MUTANT_TRAP_AFTER && tf_before && (cpu->flags & FLAG_TF))
        cpu->trap_pending = true;
#endif
#ifdef AWB_MUTANT_TF_AFTER
    if (executes && !tf_before && (cpu->flags & FLAG_TF)) cpu->trap_pending = true;
#endif
#ifdef AWB_MUTANT_REP_RESTART_SKIPS
    if (executes && (opcode == 0xf2 || opcode == 0xf3) && cpu->ip == ip_before)
        cpu->ip = (uint16_t)(ip_before + 1);
#endif
#ifdef AWB_MUTANT_POPF_WHOLE
    if (executes && opcode == 0x9d && cpu->r[SP] == (uint16_t)(sp_before + 2)) cpu->flags = popped;
#endif
#ifdef AWB_MUTANT_IRET_WHOLE
    if (executes && opcode == 0xcf && cpu->r[SP] == (uint16_t)(sp_before + 6)) cpu->flags = popped;
#endif
#ifdef AWB_MUTANT_DIV_ERROR_IP_EARLY
    if (executes && (((group_opcode == 0xf6 || group_opcode == 0xf7) && (group_sub == 6 || group_sub == 7)) ||
                     group_opcode == 0xd4) &&
        cpu->r[SP] == (uint16_t)(sp_before - 6) &&
        cpu->cs == read_word(machine, 0, 2) && cpu->ip == read_word(machine, 0, 0))
        write_word(machine, cpu->ss, cpu->r[SP], (uint16_t)(read_word(machine, cpu->ss, cpu->r[SP]) - 1));
#endif
#ifdef AWB_MUTANT_DAA_OF_CLEARED
    if (executes && group_opcode == 0x27) cpu->flags = (uint16_t)(cpu->flags & ~FLAG_OF);
#endif
#ifdef AWB_MUTANT_SHIFT_AF_COUNT0
    if (executes && group_opcode >= 0xd0 && group_opcode <= 0xd3 &&
        ((group_opcode < 0xd2 ? 1 : (cl_before & 31)) == 0))
        cpu->flags = (uint16_t)((cpu->flags & ~FLAG_AF) | (flags_before & FLAG_AF));
#endif
#ifdef AWB_MUTANT_SHIFT_OF_COUNT1_ONLY
    if (executes && group_opcode >= 0xd0 && group_opcode <= 0xd3 &&
        ((group_opcode < 0xd2 ? 1 : (cl_before & 31)) != 1))
        cpu->flags = (uint16_t)((cpu->flags & ~FLAG_OF) | (flags_before & FLAG_OF));
#endif
#ifdef AWB_MUTANT_MULU_ZF_FIXED
    if (executes && (group_opcode == 0xf6 || group_opcode == 0xf7) && group_sub == 4)
        cpu->flags = (uint16_t)(cpu->flags & ~FLAG_ZF);
#endif
#ifdef AWB_MUTANT_PUSH_SP_OLD
    if (executes && (group_opcode == 0x54 || (group_opcode == 0xff && group_sub == 6 &&
                                              (group_modrm & 0xc7) == 0xc4)))
        write_word(machine, cpu->ss, cpu->r[SP], sp_before);
#endif
#ifdef AWB_MUTANT_WAIT_SKIPS_BYTE
    if (executes && group_opcode == 0x9b) cpu->ip = (uint16_t)(cpu->ip + 1);
#endif
#ifdef AWB_MUTANT_FPO1_MODRM_ONLY
    if (executes && group_opcode >= 0xd8 && group_opcode <= 0xdf &&
        ((group_modrm >> 6) == 1 || (group_modrm >> 6) == 2 || (group_modrm & 0xc7) == 0x06))
        cpu->ip = (uint16_t)(ip_before + prefixes + 2);
#endif
#ifdef AWB_MUTANT_POP_SP_INC_WINS
    if (executes && group_opcode == 0x8f && group_sub == 0 && (group_modrm & 0xc7) == 0xc4)
        cpu->r[SP] = (uint16_t)(sp_before + 2);
#endif
    return clocks;
}
