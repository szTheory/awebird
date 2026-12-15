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

/* DAA and DAS share one rule: both nibble tests use the original AL and flags,
 * and OF is the signed overflow of the single add or subtract of the combined
 * constant. */
static void decimal_adjust(awb_cpu *cpu, bool subtract)
{
    uint8_t byte = (uint8_t)cpu->r[AX];
    bool adjust_low = (byte & 0x0f) > 9 || (cpu->flags & FLAG_AF) != 0;
    bool adjust_high = byte > 0x99 || (cpu->flags & FLAG_CF) != 0;
    uint8_t adjust = (uint8_t)((adjust_low ? 0x06 : 0) + (adjust_high ? 0x60 : 0));
    uint8_t value = (uint8_t)(subtract ? byte - adjust : byte + adjust);
    awb_cpu_logic_flags(cpu, value, 0x80);
    if (adjust_low) cpu->flags |= FLAG_AF;
    if (adjust_high) cpu->flags |= FLAG_CF;
    unsigned overflow = subtract ? (byte ^ adjust) & (byte ^ value) : (byte ^ value) & (adjust ^ value);
    if (overflow & 0x80) cpu->flags |= FLAG_OF;
    cpu->r[AX] = (uint16_t)((cpu->r[AX] & 0xff00u) | value);
}

void awb_cpu_daa(awb_cpu *cpu)
{
    decimal_adjust(cpu, false);
}

void awb_cpu_das(awb_cpu *cpu)
{
    decimal_adjust(cpu, true);
}

void awb_cpu_ascii_adjust(awb_cpu *cpu, bool subtract)
{
    uint8_t low = (uint8_t)cpu->r[AX];
    uint8_t high = (uint8_t)(cpu->r[AX] >> 8);
    bool adjust = (low & 0x0f) > 9 || (cpu->flags & FLAG_AF) != 0;
    /* OF is cleared and PF set in both outcomes; SF, ZF, AF and CF follow the
     * adjust (WSCpuTest facts). */
    cpu->flags &= (uint16_t)~(FLAG_CF | FLAG_PF | FLAG_AF | FLAG_ZF | FLAG_SF | FLAG_OF);
    cpu->flags |= FLAG_PF;
    if (adjust) {
        low = (uint8_t)((subtract ? low - 6 : low + 6) & 0x0f);
        high = (uint8_t)(subtract ? high - 1 : high + 1);
        cpu->flags |= FLAG_AF | FLAG_CF | FLAG_ZF;
    } else {
        low &= 0x0f;
        cpu->flags |= FLAG_SF;
    }
    cpu->r[AX] = (uint16_t)((high << 8) | low);
}

bool awb_cpu_aam(awb_cpu *cpu, uint8_t base)
{
    if (base == 0) return true; /* divide error; nothing is touched */
    uint8_t low = (uint8_t)cpu->r[AX];
    uint8_t quotient = (uint8_t)(low / base);
    uint8_t remainder = (uint8_t)(low % base);
    awb_cpu_logic_flags(cpu, remainder, 0x80);
    cpu->r[AX] = (uint16_t)((quotient << 8) | remainder);
    return false;
}

/* After a successful DIV or IDIV: AF, PF and SF are cleared and ZF follows the
 * rule WSCpuTest gives (remainder zero and quotient bit 0 set). CF and OF stay
 * as they were: the hidden multiply latch is deferred (CONTEXT [DIV], D4). */
static void divide_flags(awb_cpu *cpu, bool zero)
{
    cpu->flags &= (uint16_t)~(FLAG_AF | FLAG_PF | FLAG_SF | FLAG_ZF);
    if (zero) cpu->flags |= FLAG_ZF;
}

bool awb_cpu_div8(awb_cpu *cpu, uint8_t divisor)
{
    if (divisor == 0) return true; /* zero check first: no division by zero in C */
    uint32_t dividend = cpu->r[AX];
    uint32_t quotient = dividend / divisor;
    if (quotient > 0xff) return true; /* a fault writes nothing */
    uint32_t remainder = dividend % divisor;
    cpu->r[AX] = (uint16_t)((remainder << 8) | quotient);
    divide_flags(cpu, remainder == 0 && (quotient & 1u) != 0);
    return false;
}

bool awb_cpu_div16(awb_cpu *cpu, uint16_t divisor)
{
    if (divisor == 0) return true; /* zero check first: no division by zero in C */
    uint32_t dividend = ((uint32_t)cpu->r[DX] << 16) | cpu->r[AX];
    uint32_t quotient = dividend / divisor;
    if (quotient > 0xffff) return true; /* a fault writes nothing */
    uint32_t remainder = dividend % divisor;
    cpu->r[AX] = (uint16_t)quotient;
    cpu->r[DX] = (uint16_t)remainder;
    divide_flags(cpu, remainder == 0 && (quotient & 1u) != 0);
    return false;
}

bool awb_cpu_idiv8(awb_cpu *cpu, uint8_t divisor)
{
    int64_t dividend = (int16_t)cpu->r[AX];
    if (divisor == 0) {
        /* The one zero divisor that does not fault: -32768 gives AX=0081 and
         * leaves the flags alone (WSCpuTest, LOW; hand/minzero-idiv-b). */
        if (cpu->r[AX] != 0x8000) return true;
        cpu->r[AX] = 0x0081;
        return false;
    }
    int64_t quotient = dividend / (int8_t)divisor; /* 64 bits: no INT_MIN / -1 trap */
    int64_t remainder = dividend % (int8_t)divisor;
    if (quotient > 127 || quotient < -127) return true; /* -128 faults too */
    uint8_t low = (uint8_t)quotient;
    awb_cpu_logic_flags(cpu, low, 0x80); /* CF, OF, AF cleared; PF, SF, ZF from AL */
    cpu->r[AX] = (uint16_t)(((uint8_t)remainder << 8) | low);
    return false;
}

bool awb_cpu_idiv16(awb_cpu *cpu, uint16_t divisor)
{
    int64_t dividend = (int32_t)(((uint32_t)cpu->r[DX] << 16) | cpu->r[AX]);
    if (divisor == 0) {
        if (dividend != INT32_MIN) return true;
        cpu->r[DX] = 0x0000;
        cpu->r[AX] = 0x8001;
        return false;
    }
    int64_t quotient = dividend / (int16_t)divisor;
    int64_t remainder = dividend % (int16_t)divisor;
    if (quotient > 32767 || quotient < -32767) return true; /* -32768 faults too */
    cpu->r[AX] = (uint16_t)quotient;
    cpu->r[DX] = (uint16_t)remainder;
    divide_flags(cpu, remainder == 0 && (quotient & 1) != 0);
    return false;
}

void awb_cpu_aad(awb_cpu *cpu, uint8_t base)
{
    uint8_t product = (uint8_t)(((cpu->r[AX] >> 8) * base) & 0xff);
    uint8_t value = (uint8_t)awb_cpu_add_sub(cpu, (uint8_t)cpu->r[AX], product, 0x80, false, 0);
    cpu->r[AX] = value;
}

uint16_t awb_cpu_add_sub(awb_cpu *cpu, uint16_t a, uint16_t b, uint16_t sign,
                         bool subtract, unsigned carry)
{
    uint32_t mask = (uint32_t)sign * 2 - 1;
    uint32_t rhs = (uint32_t)b + carry;
    uint32_t full = subtract ? (uint32_t)a - rhs : (uint32_t)a + rhs;
    uint16_t value = (uint16_t)(full & mask);
    awb_cpu_logic_flags(cpu, value, sign);
    if (subtract ? a < rhs : full > mask) cpu->flags |= FLAG_CF;
    if ((a ^ b ^ value) & 0x10) cpu->flags |= FLAG_AF;
    if (((a ^ b) & sign) == (subtract ? sign : 0) && ((a ^ value) & sign))
        cpu->flags |= FLAG_OF;
    return value;
}

uint16_t awb_cpu_alu(awb_cpu *cpu, unsigned operation, uint16_t lhs, uint16_t rhs,
                     uint16_t sign)
{
    unsigned carry = (cpu->flags & FLAG_CF) != 0;
    uint16_t result;
    switch (operation) {
    case 0: return awb_cpu_add_sub(cpu, lhs, rhs, sign, false, 0);
    case 2: return awb_cpu_add_sub(cpu, lhs, rhs, sign, false, carry);
    case 3: return awb_cpu_add_sub(cpu, lhs, rhs, sign, true, carry);
    case 5: case 7: return awb_cpu_add_sub(cpu, lhs, rhs, sign, true, 0);
    case 1: result = lhs | rhs; break;
    case 4: result = lhs & rhs; break;
    default: result = lhs ^ rhs; break;
    }
    awb_cpu_logic_flags(cpu, result, sign);
    return result;
}

int32_t awb_cpu_signed_value(uint16_t value, unsigned sign)
{
    return (int32_t)value - (value & sign ? (int32_t)sign * 2 : 0);
}

void awb_cpu_multiply_flags(awb_cpu *cpu, bool overflow, bool zero)
{
    /* CF and OF show a significant upper half; AF, PF and SF are cleared and ZF
     * takes the value the caller names (console model for MUL, set for IMUL). */
    cpu->flags &= (uint16_t)~(FLAG_CF | FLAG_OF | FLAG_AF | FLAG_PF | FLAG_SF | FLAG_ZF);
    if (overflow) cpu->flags |= FLAG_CF | FLAG_OF;
    if (zero) cpu->flags |= FLAG_ZF;
}

uint16_t awb_cpu_shift(awb_cpu *cpu, unsigned operation, bool word, uint16_t value,
                       unsigned count)
{
    unsigned top = word ? 0x8000 : 0x80;
    unsigned mask = top * 2 - 1;
    unsigned result = value;
    bool carry = (cpu->flags & FLAG_CF) != 0;
    unsigned shifts = count & 31;
    bool left = operation == 0 || operation == 2 || operation == 4;

    for (unsigned i = 0; i < shifts; ++i) {
        bool carry_in = carry;
        if (left) {
            carry = (result & top) != 0;
            result = (result << 1) & mask;
            if ((operation == 0 && carry) || (operation == 2 && carry_in)) result |= 1;
        } else {
            bool sign = (result & top) != 0;
            carry = (result & 1) != 0;
            result >>= 1;
            if ((operation == 1 && carry) || (operation == 3 && carry_in) ||
                (operation == 7 && sign)) result |= top;
        }
    }

    uint16_t flags = cpu->flags;
    if (operation >= 4) {
        /* V30MZ updates SZP and writes back even when the count masks to zero,
         * and the logic-flag update clears AF there too (held, unverified). */
        awb_cpu_logic_flags(cpu, result, top);
    }
    if (shifts) {
        cpu->flags = (uint16_t)((cpu->flags & ~FLAG_CF) | (carry ? FLAG_CF : 0));
    } else {
        cpu->flags |= flags & FLAG_CF;
    }
    /* OF at every count, a masked zero included: the left forms compare CF with
     * the top bit of the result, the right forms the top bit with the next one. */
    bool overflow = ((result & top) != 0) !=
                    (left ? carry : (result & (top >> 1)) != 0);
    cpu->flags = (uint16_t)((cpu->flags & ~FLAG_OF) | (overflow ? FLAG_OF : 0));
    return (uint16_t)result;
}

/* BOUND range test: true when the signed value is below the signed lower bound
 * or above the signed upper bound (equality with either bound is in range). A
 * lower bound above the upper bound is therefore always out of range. */
bool awb_cpu_bound_fault(int16_t value, int16_t lower, int16_t upper)
{
    return value < lower || value > upper;
}

/* ENTER nesting level: only the lower five bits of the second operand are valid
 * (V30MZ manual, the V30MZ versus V30HL table), so 32, 33 and 255 act as 0, 1 and
 * 31. The V20 hardware corpus stops at level 31, so levels above it rest on the
 * manual alone (MEDIUM-HIGH). No bus access. */
unsigned awb_cpu_enter_level(uint8_t operand)
{
    return operand & 31u;
}
