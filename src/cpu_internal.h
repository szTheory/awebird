#ifndef AWEBIRD_CPU_INTERNAL_H
#define AWEBIRD_CPU_INTERNAL_H

#include "machine_internal.h"

enum {
    FLAG_CF = 1, FLAG_PF = 4, FLAG_AF = 0x10, FLAG_ZF = 0x40, FLAG_SF = 0x80,
    FLAG_TF = 0x100, FLAG_IF = 0x200, FLAG_DF = 0x400, FLAG_OF = 0x800
};

/* V30MZ flag word (manual Figure 3-1): nine writable bits, the rest fixed. */
enum { FLAG_WRITABLE = 0x0FD5, FLAG_FIXED_IMAGE = 0xF002 };

static inline uint32_t physical(uint16_t segment, uint16_t offset)
{
    return ((uint32_t)segment << 4) + offset;
}

static inline uint16_t read_word(const awb_machine *m, uint16_t segment, uint16_t offset)
{
    return (uint16_t)(awb_read(m, physical(segment, offset)) |
        (awb_read(m, physical(segment, (uint16_t)(offset + 1))) << 8));
}

static inline void write_word(awb_machine *m, uint16_t segment, uint16_t offset, uint16_t value)
{
    awb_write(m, physical(segment, offset), (uint8_t)value);
    awb_write(m, physical(segment, (uint16_t)(offset + 1)), (uint8_t)(value >> 8));
}

static inline void push(awb_machine *m, uint16_t value)
{
    m->cpu.r[SP] -= 2;
    write_word(m, m->cpu.ss, m->cpu.r[SP], value);
}

static inline uint16_t pop(awb_machine *m)
{
    uint16_t value = read_word(m, m->cpu.ss, m->cpu.r[SP]);
    m->cpu.r[SP] += 2;
    return value;
}

/* The word PUSHF and every interrupt entry store. */
static inline uint16_t awb_cpu_flags_image(const awb_cpu *cpu)
{
    return (uint16_t)((cpu->flags & FLAG_WRITABLE) | FLAG_FIXED_IMAGE);
}

/* POPF and IRET store only the writable bits; the rest of the word is dropped.
 * An IF that goes from clear to set delays an IRQ by one instruction. */
static inline void awb_cpu_restore_flags(awb_cpu *cpu, uint16_t word)
{
    if (!(cpu->flags & FLAG_IF) && (word & FLAG_IF)) cpu->irq_inhibit = true;
    cpu->flags = (uint16_t)((word & FLAG_WRITABLE) | 0x0002);
}

/* Pushes the flag image, clears IF and TF, pushes CS and IP, then loads IP and
 * CS from the table at 0000:(vector * 4). The caller has already set cpu->ip to
 * the return address. */
void awb_cpu_enter_vector(awb_machine *machine, unsigned vector);

/* Single-step trap bookkeeping after an instruction has executed. armed is TF
 * as it was before the instruction, so the instruction that sets TF is not
 * trapped. The trap is pending when TF is still set afterwards and the
 * instruction did not suppress it (POP SS and MOV SS). */
void awb_cpu_finish_step(awb_cpu *cpu, bool armed);

/* Interrupt acceptance before an instruction: a hardware interrupt first
 * (highest set bit of ports B2 and B4 together, vector port B0 | bit, 32
 * clocks), else a pending single-step trap (vector 1, 25 clocks). Returns the
 * clocks when one is taken, 0 when not. */
unsigned awb_cpu_take_pending(awb_machine *machine);

/* Value and flag arithmetic (src/cpu_arith.c). None of it reads or writes the
 * bus; the instruction decoder in src/cpu.c supplies the operands. */
void awb_cpu_logic_flags(awb_cpu *cpu, unsigned value, unsigned sign);
void awb_cpu_daa(awb_cpu *cpu);
void awb_cpu_das(awb_cpu *cpu);
/* AAA (subtract false) and AAS (subtract true). */
void awb_cpu_ascii_adjust(awb_cpu *cpu, bool subtract);
/* AAM with the immediate base: returns true, touching nothing, when the base
 * is zero, and the caller takes the divide error. */
bool awb_cpu_aam(awb_cpu *cpu, uint8_t base);
/* DIV byte: AX / divisor to AL (quotient) and AH (remainder). Returns true,
 * touching nothing, when the divisor is zero or the quotient exceeds FFh; the
 * caller takes the divide error. CF and OF are left alone. */
bool awb_cpu_div8(awb_cpu *cpu, uint8_t divisor);
/* DIV word: DX:AX / divisor to AX (quotient) and DX (remainder); true, touching
 * nothing, for a zero divisor or a quotient above FFFFh. */
bool awb_cpu_div16(awb_cpu *cpu, uint16_t divisor);
/* IDIV byte and word: signed, truncating toward zero. The quotient is range
 * checked in 64 bits, -128 and -32768 fault, and a fault writes nothing (true).
 * AX=8000h by zero (byte) and DX:AX=80000000h by zero (word) give the stated
 * values and do not fault. CF and OF are left alone. */
bool awb_cpu_idiv8(awb_cpu *cpu, uint8_t divisor);
bool awb_cpu_idiv16(awb_cpu *cpu, uint16_t divisor);
/* BOUND: true when the signed value lies outside [lower, upper]; no other effect. */
bool awb_cpu_bound_fault(int16_t value, int16_t lower, int16_t upper);
/* ENTER level: the second operand AND 31. */
unsigned awb_cpu_enter_level(uint8_t operand);
/* AAD: AL = AL + AH * base through the 8-bit add (its flags), AH = 0. */
void awb_cpu_aad(awb_cpu *cpu, uint8_t base);
uint16_t awb_cpu_add_sub(awb_cpu *cpu, uint16_t a, uint16_t b, uint16_t sign,
                         bool subtract, unsigned carry);
uint16_t awb_cpu_alu(awb_cpu *cpu, unsigned operation, uint16_t lhs, uint16_t rhs,
                     uint16_t sign);
int32_t awb_cpu_signed_value(uint16_t value, unsigned sign);
void awb_cpu_multiply_flags(awb_cpu *cpu, bool overflow, bool zero);
/* operation is the ModRM reg field (not 6); returns the shifted value. */
uint16_t awb_cpu_shift(awb_cpu *cpu, unsigned operation, bool word, uint16_t value,
                       unsigned count);

#endif
