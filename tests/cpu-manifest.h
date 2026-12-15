/* The documented V30MZ forms, hand-transcribed from Appendix A, Table A-1 of
 * the NEC V30MZ Preliminary User's Manual, Hardware (A13761EJ1V1UM00, printed
 * pp. 74-84). The coverage gate checks the core against these tables, so never
 * derive them from src/cpu.c or from vector corpus metadata. */
#ifndef AWEBIRD_CPU_MANIFEST_H
#define AWEBIRD_CPU_MANIFEST_H

#include <stdint.h>

/* FORM_NONE means the first byte takes no ModRM byte. */
enum { FORM_NONE = 0, FORM_REG = 1, FORM_MEM = 2, FORM_BOTH = FORM_REG | FORM_MEM };
/* A rule on the second byte of a form without ModRM. */
enum { SECOND_ANY, SECOND_0A, SECOND_NOT_0A };
/* One bit per ModRM reg value used as a sub-opcode. NO_SUB rows cover every
 * reg value, which then names an operand. */
enum { NO_SUB = 0, ALL_SUBS = 0xff };

typedef struct {
    uint8_t first, last; /* first-byte range */
    uint8_t subs, forms, second;
    const char *reason;
} manifest_row;

#define PLAIN(first, last, name) {first, last, NO_SUB, FORM_NONE, SECOND_ANY, name}
#define MODRM(first, last, subs, forms, name) {first, last, subs, forms, SECOND_ANY, name}

/* 532 cells (opcode, sub-opcode, register or memory) over 385 forms. */
enum { DOCUMENTED_CELLS = 532, DOCUMENTED_FORMS = 385 };

static const manifest_row documented_rows[] = {
    MODRM(0x00, 0x03, NO_SUB, FORM_BOTH, "ADD"),
    PLAIN(0x04, 0x05, "ADD acc,imm"),
    PLAIN(0x06, 0x07, "PUSH and POP DS1"),
    MODRM(0x08, 0x0b, NO_SUB, FORM_BOTH, "OR"),
    PLAIN(0x0c, 0x0d, "OR acc,imm"),
    PLAIN(0x0e, 0x0e, "PUSH PS; POP PS is left out by decision D1"),
    MODRM(0x10, 0x13, NO_SUB, FORM_BOTH, "ADDC"),
    PLAIN(0x14, 0x15, "ADDC acc,imm"),
    PLAIN(0x16, 0x17, "PUSH and POP SS"),
    MODRM(0x18, 0x1b, NO_SUB, FORM_BOTH, "SUBC"),
    PLAIN(0x1c, 0x1d, "SUBC acc,imm"),
    PLAIN(0x1e, 0x1f, "PUSH and POP DS0"),
    MODRM(0x20, 0x23, NO_SUB, FORM_BOTH, "AND"),
    PLAIN(0x24, 0x25, "AND acc,imm"),
    PLAIN(0x27, 0x27, "ADJ4A"),
    MODRM(0x28, 0x2b, NO_SUB, FORM_BOTH, "SUB"),
    PLAIN(0x2c, 0x2d, "SUB acc,imm"),
    PLAIN(0x2f, 0x2f, "ADJ4S"),
    MODRM(0x30, 0x33, NO_SUB, FORM_BOTH, "XOR"),
    PLAIN(0x34, 0x35, "XOR acc,imm"),
    PLAIN(0x37, 0x37, "ADJBA"),
    MODRM(0x38, 0x3b, NO_SUB, FORM_BOTH, "CMP"),
    PLAIN(0x3c, 0x3d, "CMP acc,imm"),
    PLAIN(0x3f, 0x3f, "ADJBS"),
    PLAIN(0x40, 0x4f, "INC and DEC r16"),
    PLAIN(0x50, 0x5f, "PUSH and POP r16"),
    PLAIN(0x60, 0x61, "PUSH R and POP R"),
    MODRM(0x62, 0x62, NO_SUB, FORM_MEM, "CHKIND, memory operand only"),
    PLAIN(0x68, 0x68, "PUSH imm16"),
    MODRM(0x69, 0x69, NO_SUB, FORM_BOTH, "MUL r16,r/m16,imm16"),
    PLAIN(0x6a, 0x6a, "PUSH imm8"),
    MODRM(0x6b, 0x6b, NO_SUB, FORM_BOTH, "MUL r16,r/m16,imm8"),
    PLAIN(0x6c, 0x6f, "INM and OUTM"),
    PLAIN(0x70, 0x7f, "conditional branches"),
    MODRM(0x80, 0x81, ALL_SUBS, FORM_BOTH, "immediate group"),
    MODRM(0x82, 0x83, 0xad, FORM_BOTH, "immediate group /0 /2 /3 /5 /7, listed with s"),
    /* Table A-1 prints s=0 only for AND, OR and XOR. WSdev lists them, the core
     * already runs 83, and the maintainer put 0x82 in scope. */
    MODRM(0x82, 0x83, 0x52, FORM_BOTH, "immediate group /1 /4 /6, documented by decision"),
    MODRM(0x84, 0x85, NO_SUB, FORM_BOTH, "TEST r/m,r"),
    MODRM(0x86, 0x87, NO_SUB, FORM_BOTH, "XCH r/m,r"),
    MODRM(0x88, 0x8b, NO_SUB, FORM_BOTH, "MOV"),
    MODRM(0x8c, 0x8c, 0x0f, FORM_BOTH, "MOV r/m16,sreg /0-/3"),
    MODRM(0x8d, 0x8d, NO_SUB, FORM_MEM, "LDEA, memory operand only"),
    MODRM(0x8e, 0x8e, 0x0d, FORM_BOTH, "MOV sreg,r/m16 /0 /2 /3"),
    MODRM(0x8f, 0x8f, 0x01, FORM_BOTH, "POP r/m16 /0"),
    PLAIN(0x90, 0x97, "NOP and XCH AW,r16"),
    PLAIN(0x98, 0x99, "CVTBW and CVTWL"),
    PLAIN(0x9a, 0x9a, "CALL far"),
    PLAIN(0x9b, 0x9b, "POLL"),
    PLAIN(0x9c, 0x9f, "PUSH PSW, POP PSW, MOV PSW,AH, MOV AH,PSW"),
    PLAIN(0xa0, 0xa3, "MOV accumulator and memory"),
    PLAIN(0xa4, 0xa7, "MOVBK and CMPBK"),
    PLAIN(0xa8, 0xa9, "TEST acc,imm"),
    PLAIN(0xaa, 0xaf, "STM, LDM and CMPM"),
    PLAIN(0xb0, 0xbf, "MOV r,imm"),
    MODRM(0xc0, 0xc1, 0xbf, FORM_BOTH, "rotate and shift by imm8, /6 excluded"),
    PLAIN(0xc2, 0xc3, "RET near"),
    MODRM(0xc4, 0xc5, NO_SUB, FORM_MEM, "MOV DS1 or DS0 with pointer, memory only"),
    MODRM(0xc6, 0xc7, 0x01, FORM_BOTH, "MOV r/m,imm /0"),
    PLAIN(0xc8, 0xc9, "PREPARE and DISPOSE"),
    PLAIN(0xca, 0xcb, "RET far"),
    PLAIN(0xcc, 0xcf, "BRK 3, BRK imm8, BRKV and RETI"),
    MODRM(0xd0, 0xd3, 0xbf, FORM_BOTH, "rotate and shift by 1 or CL, /6 excluded"),
    {0xd4, 0xd5, NO_SUB, FORM_NONE, SECOND_0A, "CVTBD and CVTDB, listed with 0A"},
    PLAIN(0xd7, 0xd7, "TRANS"),
    MODRM(0xd8, 0xdf, ALL_SUBS, FORM_MEM, "FPO1, listed with a memory operand"),
    PLAIN(0xe0, 0xe3, "DBNZNE, DBNZE, DBNZ and BCWZ"),
    PLAIN(0xe4, 0xe7, "IN and OUT imm8"),
    PLAIN(0xe8, 0xeb, "CALL near, BR near, far and short"),
    PLAIN(0xec, 0xef, "IN and OUT DW"),
    PLAIN(0xf4, 0xf5, "HALT and NOT1 CY"),
    MODRM(0xf6, 0xf7, 0xfd, FORM_BOTH, "TEST NOT NEG MULU MUL DIVU DIV, /1 excluded"),
    PLAIN(0xf8, 0xfd, "CLR1 and SET1 of CY, IE and DIR"),
    MODRM(0xfe, 0xfe, 0x03, FORM_BOTH, "INC and DEC r/m8"),
    MODRM(0xff, 0xff, 0x57, FORM_BOTH, "INC DEC CALL BR PUSH r/m16"),
    MODRM(0xff, 0xff, 0x28, FORM_MEM, "CALL and BR far, memory only")
};

/* Executes by decision D2 although Table A-1 does not list it. Not a documented
 * cell, so it needs no vector per cell. F2 before a non-compare string is the
 * third such form and is probed with the prefixes below. */
static const manifest_row accepted_rows[] = {
    MODRM(0xd8, 0xdf, NO_SUB, FORM_REG, "FPO1 with mod=11, no effect"),
    {0xd4, 0xd5, NO_SUB, FORM_NONE, SECOND_NOT_0A, "AAM and AAD with another immediate"}
};

/* Must report unsupported (decision D1). */
static const manifest_row unsupported_rows[] = {
    PLAIN(0x0f, 0x0f, "not documented; the 2-bit sreg pattern would make it POP PS, "
                      "kept unsupported as a named exception"),
    PLAIN(0x63, 0x67, "not documented"),
    PLAIN(0xd6, 0xd6, "not documented"),
    PLAIN(0xf1, 0xf1, "not documented"),
    MODRM(0x62, 0x62, NO_SUB, FORM_REG, "CHKIND has no register form"),
    MODRM(0x8c, 0x8c, 0xf0, FORM_BOTH, "no segment register for /4-/7"),
    MODRM(0x8d, 0x8d, NO_SUB, FORM_REG, "LDEA has no register form"),
    /* The 2-bit sreg pattern literally includes PS for 8E /1. */
    MODRM(0x8e, 0x8e, 0xf2, FORM_BOTH, "/1 is a named exception; /4-/7 have no register"),
    MODRM(0x8f, 0x8f, 0xfe, FORM_BOTH, "undocumented group forms"),
    MODRM(0xc0, 0xc1, 0x40, FORM_BOTH, "undocumented shift /6"),
    MODRM(0xc4, 0xc5, NO_SUB, FORM_REG, "pointer load has no register form"),
    MODRM(0xc6, 0xc7, 0xfe, FORM_BOTH, "undocumented group forms"),
    MODRM(0xd0, 0xd3, 0x40, FORM_BOTH, "undocumented shift /6"),
    MODRM(0xf6, 0xf7, 0x02, FORM_BOTH, "undocumented TEST alias"),
    MODRM(0xfe, 0xfe, 0xfc, FORM_BOTH, "undocumented group forms"),
    MODRM(0xff, 0xff, 0x28, FORM_REG, "far CALL and BR have no register form"),
    MODRM(0xff, 0xff, 0x80, FORM_BOTH, "undocumented group form")
};

#undef PLAIN
#undef MODRM

static const struct {
    uint8_t byte;
    const char *reason;
} prefix_rows[] = {
    {0x26, "DS1: segment override"},
    {0x2e, "PS: segment override"},
    {0x36, "SS: segment override"},
    {0x3e, "DS0: segment override"},
    {0xf0, "BUSLOCK"},
    {0xf2, "REPNE"},
    {0xf3, "REP and REPE"}
};

/* PREFIX_REP_IGNORED follows the rule that REP before a non-string instruction
 * is ignored. PREFIX_LOCK follows the pending state of F0. */
enum { PREFIX_RUNS, PREFIX_ACCEPTED, PREFIX_REP_IGNORED, PREFIX_LOCK };

static const struct {
    uint8_t prefix, opcode, rule;
    const char *reason;
} prefix_probes[] = {
    {0x26, 0x90, PREFIX_RUNS, "segment override before NOP"},
    {0x2e, 0x90, PREFIX_RUNS, "segment override before NOP"},
    {0x36, 0x90, PREFIX_RUNS, "segment override before NOP"},
    {0x3e, 0x90, PREFIX_RUNS, "segment override before NOP"},
    {0xf2, 0x90, PREFIX_REP_IGNORED, "REPNE before a non-string instruction"},
    {0xf3, 0x90, PREFIX_REP_IGNORED, "REP before a non-string instruction"},
    {0xf3, 0xaa, PREFIX_RUNS, "REP STM, listed"},
    {0xf2, 0xae, PREFIX_RUNS, "REPNE CMPM, listed"},
    {0xf2, 0xaa, PREFIX_ACCEPTED, "REPNE STM, accepted by decision D2 and not listed"},
    {0xf0, 0x90, PREFIX_LOCK, "BUSLOCK before NOP"}
};

/* Documented or accepted forms the core does not run yet. Each must report
 * unsupported until its row is removed. subs 0 covers the whole first byte. */
static const struct {
    uint8_t first, last, subs;
    const char *reason;
} pending_rows[] = {
    {0x2f, 0x2f, 0, "ADJ4S"},
    {0x37, 0x37, 0, "ADJBA"},
    {0x3f, 0x3f, 0, "ADJBS"},
    {0x62, 0x62, 0, "CHKIND"},
    {0x6c, 0x6f, 0, "block I/O"},
    {0x82, 0x82, 0, "byte immediate group alias"},
    {0x8f, 0x8f, 0, "POP r/m16"},
    {0x9b, 0x9b, 0, "POLL"},
    {0xc8, 0xc8, 0, "PREPARE"},
    {0xd4, 0xd5, 0, "BCD multiply and divide adjusts"},
    {0xd8, 0xdf, 0, "FPO1"},
    {0xf6, 0xf7, 0xc0, "DIVU and DIV"}
};

/* REP before a non-string instruction is ignored (decision D2) and the core
 * runs it. INS and OUTS (6C-6F) stay in pending_rows until Phase 23, so a
 * REP before them still reports unsupported. */
static const int pending_rep_ignored = 0;

/* Behavior the core runs but gets wrong. Each vector named here must still
 * fail; the named phase removes its entry. B6 (AF at shift count 0) is closed
 * by the count-zero rule, held as an unverified default (vector README). */
static const struct {
    const char *id, *bug;
    int phase;
} pending_fixes[] = {
    /* B5, B7 and B8 are closed. The terminating all-zero row stays so the table
     * is never empty (an empty initializer is rejected in C17); loops stop at it. */
    {0, 0, 0}
};

/* B4 (phase 23): PUSH SP stores the value before the decrement. The rule names
 * the two encodings by decoded instruction, so vectors added later fall under it
 * without an entry. -1 matches any ModRM field. The rule as a whole must match
 * at least one vector. */
static const struct {
    uint8_t opcode;
    int mod, reg, rm;
} b4_forms[] = {
    {0x54, -1, -1, -1}, /* PUSH SP */
    {0xff, 3, 6, 4}     /* FF /6 with SP */
};

/* Flag bits a vector may hide, as in the V30MZ FLAGS word. */
enum {
    MF_CF = 0x0001, MF_PF = 0x0004, MF_AF = 0x0010, MF_ZF = 0x0040, MF_SF = 0x0080,
    MF_OF = 0x0800
};

/* Every flag bit that any vector's flags_mask ignores, with the reason. A row
 * covers the vectors whose opcode lies in first-last and whose sub-opcode is in
 * subs (0 means any), where `source` is "V20" (corpus ids STEM/IDX) or a "hand/"
 * id prefix. A V20 row gives the bits its vectors may hide, and some of its
 * vectors hide fewer (a rotate at count one). A hand row is exact: every vector
 * whose id starts with the prefix hides precisely `ignored`. The test program
 * prints this table, fails on a vector that hides a bit no row names, and fails
 * on a row that no vector hides a named bit under. Add a row, with a source,
 * before a mask is allowed. */
typedef struct {
    uint8_t first, last, subs;
    uint16_t ignored;
    const char *source;
    const char *confidence;
    const char *reason;
} mask_row;

static const mask_row mask_register[] = {
    {0x08, 0x0d, NO_SUB, MF_AF, "V20", "HIGH", "AF is undefined after OR"},
    {0x20, 0x25, NO_SUB, MF_AF, "V20", "HIGH", "AF is undefined after AND"},
    {0x30, 0x35, NO_SUB, MF_AF, "V20", "HIGH", "AF is undefined after XOR"},
    {0x84, 0x85, NO_SUB, MF_AF, "V20", "HIGH", "AF is undefined after TEST"},
    {0xa8, 0xa9, NO_SUB, MF_AF, "V20", "HIGH", "AF is undefined after TEST"},
    {0xf6, 0xf7, 0x01, MF_AF, "V20", "HIGH", "AF is undefined after TEST"},
    {0x80, 0x83, 0x52, MF_AF, "V20", "HIGH", "AF is undefined after OR, AND and XOR"},
    {0xc0, 0xc1, 0xb0, MF_AF | MF_OF, "V20", "HIGH",
     "AF is undefined after a shift; OF is defined only for a count of one"},
    {0xd0, 0xd1, 0xb0, MF_AF, "V20", "HIGH", "AF is undefined after a shift"},
    {0xd2, 0xd3, 0xb0, MF_AF | MF_OF, "V20", "HIGH",
     "AF is undefined after a shift; OF is defined only for a count of one"},
    {0xc0, 0xc1, 0x0f, MF_OF, "V20", "HIGH", "OF is defined only for a rotate count of one"},
    {0xd2, 0xd3, 0x0f, MF_OF, "V20", "HIGH", "OF is defined only for a rotate count of one"},
    {0x27, 0x27, NO_SUB, MF_OF, "V20", "MEDIUM", "undefined on the V20; V30MZ OF is checked by hand vectors"},
    {0x2f, 0x2f, NO_SUB, MF_OF, "V20", "MEDIUM", "undefined on the V20; V30MZ OF is checked by hand vectors"},
    {0x37, 0x37, NO_SUB, MF_OF | MF_SF | MF_ZF | MF_PF, "V20", "HIGH",
     "undefined after ASCII adjust"},
    {0x3f, 0x3f, NO_SUB, MF_OF | MF_SF | MF_ZF | MF_PF, "V20", "HIGH",
     "undefined after ASCII adjust"},
    {0x69, 0x69, NO_SUB, MF_SF | MF_ZF | MF_AF | MF_PF, "V20", "MEDIUM", "undefined after multiply"},
    {0x6b, 0x6b, NO_SUB, MF_SF | MF_ZF | MF_AF | MF_PF, "V20", "MEDIUM", "undefined after multiply"},
    {0xf6, 0xf7, 0x30, MF_SF | MF_ZF | MF_AF | MF_PF, "V20", "MEDIUM", "undefined after multiply"},
    {0xf6, 0xf7, 0xc0, MF_OF | MF_SF | MF_ZF | MF_AF | MF_PF | MF_CF, "V20", "MEDIUM",
     "undefined after divide"},
    {0xd4, 0xd5, NO_SUB, MF_OF | MF_AF | MF_CF, "V20", "MEDIUM",
     "undefined after BCD multiply and divide adjusts"},
    {0, 0, NO_SUB, MF_SF | MF_ZF | MF_AF | MF_PF, "hand/imul-6b-", "MEDIUM",
     "no source states SF, ZF, AF or PF for IMUL with an immediate"}
};

#endif
