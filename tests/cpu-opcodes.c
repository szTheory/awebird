/* Checks src/cpu.c on the flat test bus: every first byte and ModRM byte
 * against the hand-written manifest, then the instruction vectors. */

#include "cpu-manifest.h"
#include "flat-bus.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { V_CS = 8, V_DS, V_ES, V_SS, V_IP, V_FLAGS, V_REG_COUNT };
enum { FLAG_BITS = 0x0fd5, FLAG_FIXED = 0xf002, DEFAULT_STEP_CAP = 0x20000, MAX_REPORTS = 50 };

typedef struct {
    uint32_t address;
    uint8_t value;
} flat_byte;

/* Field order is the initializer order in the .inc files. Registers are
 * AX CX DX BX SP BP SI DI CS DS ES SS IP FLAGS. A set flags_mask bit is
 * compared and a clear bit is ignored. ram is the memory before the step and
 * out holds the bytes that differ afterwards. A nonzero flags_word_address
 * names a stored flags image that is compared like FLAGS. */
typedef struct {
    const char *id;
    uint16_t flags_mask;
    uint16_t before[V_REG_COUNT], after[V_REG_COUNT];
    const flat_byte *ram;
    size_t ram_count;
    const flat_byte *out;
    size_t out_count;
    const flat_port_access *ports;
    size_t port_count;
    uint32_t flags_word_address;
    bool sphinx;
    bool halted;
} cpu_vector;

static const cpu_vector hand_vectors[] = {
#include "fixtures/v30mz/vectors.inc"
};

/* Recorded on a NEC V20 by SingleStepTests; see fixtures/v20/README.md. */
static const cpu_vector corpus_vectors[] = {
#include "fixtures/v20/vectors.inc"
};

/* A sequence is a vector that runs several steps. IRQ lines are written into
 * the machine's interrupt ports before step from_step (0 means never) and
 * zeroed after step clear_after_step (0 means never). last_clocks is the
 * clock count the final step must return (0 means unchecked). When
 * check_raw_flags is set the stored flags word after the last step must equal
 * raw_flags exactly, with no mask and no fixed bits. */
typedef struct {
    cpu_vector vector;
    unsigned steps;
    struct {
        uint8_t base, status, enable;
        unsigned from_step, clear_after_step;
    } irq;
    unsigned last_clocks;
    bool check_raw_flags;
    uint16_t raw_flags;
} sequence_vector;

static const sequence_vector sequence_vectors[] = {
#include "fixtures/v30mz/sequences.inc"
};

static unsigned step_cap = DEFAULT_STEP_CAP;
static uint8_t expected[FLAT_BYTES];
static char reason[160];

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
static const char *failure(const cpu_vector *vector, const char *format, ...)
{
    int used = snprintf(reason, sizeof(reason), "%s: ", vector->id);
    if (used < 0 || (size_t)used >= sizeof(reason)) return reason;
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(reason + used, sizeof(reason) - (size_t)used, format, arguments);
    va_end(arguments);
    return reason;
}

static const char *mismatch(const cpu_vector *vector, const char *field,
                            unsigned wanted, unsigned actual)
{
    return failure(vector, "%s expected %04X, got %04X", field, wanted, actual);
}

/* Bits 12-15 are fixed on the V30MZ and differ on the V20 that recorded the
 * vendored vectors, so both sides are given the V30MZ image. */
static uint16_t canonical_flags(uint16_t flags, uint16_t mask)
{
    return (uint16_t)((flags & FLAG_BITS & mask) | FLAG_FIXED);
}

static bool has_repeat_prefix(uint16_t cs, uint16_t ip)
{
    for (unsigned i = 0; i < 0x10000; ++i) {
        uint8_t byte = flat_peek(((uint32_t)cs << 4) + (uint16_t)(ip + i));
        if (byte == 0xf2 || byte == 0xf3) return true;
        if (byte != 0x26 && byte != 0x2e && byte != 0x36 && byte != 0x3e) return false;
    }
    return false;
}

static void load(awb_machine *machine, const cpu_vector *vector)
{
    const uint16_t *before = vector->before;
    machine->cpu = (awb_cpu){
        .cs = before[V_CS], .ds = before[V_DS], .es = before[V_ES],
        .ss = before[V_SS], .ip = before[V_IP], .flags = before[V_FLAGS]
    };
    memcpy(machine->cpu.r, before, sizeof(machine->cpu.r));
    machine->sphinx = vector->sphinx;
    flat_log_reset();
    for (size_t i = 0; i < vector->ram_count; ++i) {
        flat_poke(vector->ram[i].address, vector->ram[i].value);
        expected[vector->ram[i].address & 0xfffff] = vector->ram[i].value;
    }
    for (size_t i = 0; i < vector->out_count; ++i)
        expected[vector->out[i].address & 0xfffff] = vector->out[i].value;
}

/* Runs one instruction. A repeated string instruction takes one step per
 * iteration and keeps CS:IP at its start until it is done. */
static const char *execute(awb_machine *machine, const cpu_vector *vector)
{
    uint16_t cs = machine->cpu.cs, ip = machine->cpu.ip;
    bool repeats = has_repeat_prefix(cs, ip);
    unsigned steps = 0;
    do {
        if (steps++ == step_cap) return failure(vector, "step cap reached");
        if (!awb_cpu_step(machine)) return failure(vector, "unsupported instruction");
    } while (repeats && machine->cpu.cs == cs && machine->cpu.ip == ip);
    if (flat_log_overflowed()) return failure(vector, "log overflow");
    return NULL;
}

static const char *compare_registers(const awb_machine *machine, const cpu_vector *vector)
{
    static const char *const names[] = {
        "AX", "CX", "DX", "BX", "SP", "BP", "SI", "DI",
        "CS", "DS", "ES", "SS", "IP", "FLAGS"
    };
    const awb_cpu *cpu = &machine->cpu;
    uint16_t actual[V_REG_COUNT] = {
        [V_CS] = cpu->cs, [V_DS] = cpu->ds, [V_ES] = cpu->es, [V_SS] = cpu->ss,
        [V_IP] = cpu->ip, [V_FLAGS] = canonical_flags(cpu->flags, vector->flags_mask)
    };
    memcpy(actual, cpu->r, sizeof(cpu->r));
    for (size_t i = 0; i < V_REG_COUNT; ++i) {
        uint16_t wanted = i == V_FLAGS ?
            canonical_flags(vector->after[i], vector->flags_mask) : vector->after[i];
        if (actual[i] != wanted) return mismatch(vector, names[i], wanted, actual[i]);
    }
    if (cpu->halted != vector->halted)
        return mismatch(vector, "halted", vector->halted, cpu->halted);
    return NULL;
}

static bool in_flags_word(const cpu_vector *vector, uint32_t address)
{
    uint32_t word = vector->flags_word_address;
    return word && (address == word || address == ((word + 1) & 0xfffff));
}

static const char *compare_byte(const cpu_vector *vector, uint32_t address)
{
    address &= 0xfffff;
    if (in_flags_word(vector, address) || flat_peek(address) == expected[address]) return NULL;
    char field[16];
    snprintf(field, sizeof(field), "byte %05X", (unsigned)address);
    return mismatch(vector, field, expected[address], flat_peek(address));
}

static const char *compare_memory(const cpu_vector *vector)
{
    const char *result;
    for (size_t i = 0; i < flat_write_count(); ++i)
        if ((result = compare_byte(vector, flat_write_address(i))) != NULL) return result;
    for (size_t i = 0; i < vector->out_count; ++i)
        if ((result = compare_byte(vector, vector->out[i].address)) != NULL) return result;

    uint32_t word = vector->flags_word_address;
    if (word) {
        uint32_t high = (word + 1) & 0xfffff;
        uint16_t actual = canonical_flags(
            (uint16_t)(flat_peek(word) | (flat_peek(high) << 8)), vector->flags_mask);
        uint16_t wanted = canonical_flags(
            (uint16_t)(expected[word & 0xfffff] | (expected[high] << 8)), vector->flags_mask);
        if (actual != wanted)
            return failure(vector, "flags word at %05X expected %04X, got %04X",
                           (unsigned)word, (unsigned)wanted, (unsigned)actual);
    }
    return NULL;
}

static const char *compare_ports(const cpu_vector *vector)
{
    if (flat_port_count() != vector->port_count)
        return mismatch(vector, "port access count", (unsigned)vector->port_count,
                        (unsigned)flat_port_count());
    for (size_t i = 0; i < vector->port_count; ++i) {
        flat_port_access actual = flat_port_at(i), wanted = vector->ports[i];
        if (actual.write != wanted.write)
            return mismatch(vector, "port direction", wanted.write, actual.write);
        if (actual.port != wanted.port)
            return mismatch(vector, "port number", wanted.port, actual.port);
        if (actual.value != wanted.value)
            return mismatch(vector, "port value", wanted.value, actual.value);
    }
    return NULL;
}

static void clear_address(uint32_t address)
{
    flat_poke(address, 0);
    expected[address & 0xfffff] = 0;
}

/* Returns memory and the expectation to all zeros for the next case. An
 * overflowed write log no longer names every touched byte. */
static void unload(const cpu_vector *vector)
{
    if (flat_log_overflowed()) {
        for (uint32_t address = 0; address < FLAT_BYTES; ++address) clear_address(address);
        return;
    }
    for (size_t i = 0; i < vector->ram_count; ++i) clear_address(vector->ram[i].address);
    for (size_t i = 0; i < vector->out_count; ++i) clear_address(vector->out[i].address);
    for (size_t i = 0; i < flat_write_count(); ++i) clear_address(flat_write_address(i));
}

/* Returns NULL on a pass, or the first difference. */
static const char *run_vector(awb_machine *machine, const cpu_vector *vector)
{
    load(machine, vector);
    const char *result = execute(machine, vector);
    if (!result) result = compare_registers(machine, vector);
    if (!result) result = compare_memory(vector);
    if (!result) result = compare_ports(vector);
    unload(vector);
    return result;
}

static void set_irq_lines(awb_machine *machine, const sequence_vector *sequence, bool raise)
{
    machine->ports[0xb0] = raise ? sequence->irq.base : 0;
    machine->ports[0xb2] = raise ? sequence->irq.status : 0;
    machine->ports[0xb4] = raise ? sequence->irq.enable : 0;
}

/* Runs the steps in order; each must report nonzero clocks. */
static const char *run_steps(awb_machine *machine, const sequence_vector *sequence)
{
    const cpu_vector *vector = &sequence->vector;
    unsigned clocks = 0;
    if (sequence->irq.status && !sequence->irq.from_step)
        return failure(vector, "irq status is set but from_step is 0, so no IRQ is ever raised");
    for (unsigned step = 1; step <= sequence->steps; ++step) {
        if (sequence->irq.from_step == step) set_irq_lines(machine, sequence, true);
        clocks = awb_cpu_step(machine);
        if (!clocks) return failure(vector, "unsupported instruction at step %u", step);
        if (sequence->irq.clear_after_step == step) machine->ports[0xb2] = 0;
    }
    if (flat_log_overflowed()) return failure(vector, "log overflow");
    if (sequence->last_clocks && clocks != sequence->last_clocks)
        return failure(vector, "clocks expected %u, got %u", sequence->last_clocks, clocks);
    return NULL;
}

static const char *run_sequence(awb_machine *machine, const sequence_vector *sequence)
{
    const cpu_vector *vector = &sequence->vector;
    load(machine, vector);
    const char *result = run_steps(machine, sequence);
    if (!result) result = compare_registers(machine, vector);
    if (!result) result = compare_memory(vector);
    if (!result) result = compare_ports(vector);
    if (!result && sequence->check_raw_flags && machine->cpu.flags != sequence->raw_flags)
        result = failure(vector, "raw flags expected %04X, got %04X",
                         (unsigned)sequence->raw_flags, (unsigned)machine->cpu.flags);
    set_irq_lines(machine, sequence, false);
    unload(vector);
    return result;
}

/* Cases that drive the harness's own failure branches. Each gives a different
 * result if the branch it names is removed. */
static const flat_byte store_word_ram[] = {{0x10100, 0xa3}, {0x10101, 0x00}, {0x10102, 0x00}};
static const flat_byte stored_flags[] = {{0x20000, 0x02}, {0x20001, 0xf0}};
static const flat_byte rep_stosb_ram[] = {{0x10100, 0xf3}, {0x10101, 0xaa}};
static const flat_byte eight_zeros[] = {
    {0x30000, 0}, {0x30001, 0}, {0x30002, 0}, {0x30003, 0},
    {0x30004, 0}, {0x30005, 0}, {0x30006, 0}, {0x30007, 0}
};

#define STATE(ax, cx, di, ip) \
    {(ax), (cx), 0, 0, 0x1000, 0, 0, (di), 0x1000, 0x2000, 0x3000, 0x4000, (ip), 0xf002}

static const cpu_vector flags_word_same = {
    "self/flags-word-same", 0x0fd5, STATE(0x0002, 0, 0, 0x0100), STATE(0x0002, 0, 0, 0x0103),
    store_word_ram, 3, stored_flags, 2, NULL, 0, 0x20000, false, false
};
static const cpu_vector flags_word_differs = {
    "self/flags-word-differs", 0x0fd5, STATE(0x0003, 0, 0, 0x0100), STATE(0x0003, 0, 0, 0x0103),
    store_word_ram, 3, stored_flags, 2, NULL, 0, 0x20000, false, false
};
static const cpu_vector over_step_cap = {
    "self/step-cap", 0x0fd5, STATE(0, 8, 0, 0x0100), STATE(0, 0, 8, 0x0102),
    rep_stosb_ram, 2, eight_zeros, 8, NULL, 0, 0, false, false
};
static const cpu_vector over_log = {
    "self/log-overflow", 0x0fd5, STATE(0, 5000, 0, 0x0100), STATE(0, 0, 5000, 0x0102),
    rep_stosb_ram, 2, NULL, 0, NULL, 0, 0, false, false
};

/* Port, halted and stray-write cases. out_al writes 42 to port 5 and out_ax
 * writes AX to ports 5 and 6, low byte first. */
static const flat_byte out_al_ram[] = {{0x10100, 0xe6}, {0x10101, 0x05}};
static const flat_byte out_ax_ram[] = {{0x10100, 0xe7}, {0x10101, 0x05}};
static const flat_byte hlt_ram[] = {{0x10100, 0xf4}};
static const flat_port_access out_al_ports[] = {{1, 5, 0x42}};
static const flat_port_access out_al_wrong_port[] = {{1, 6, 0x42}};
static const flat_port_access out_al_wrong_value[] = {{1, 5, 0x43}};
static const flat_port_access out_al_wrong_direction[] = {{0, 5, 0x42}};
static const flat_port_access out_ax_ports[] = {{1, 5, 0x42}, {1, 6, 0x12}};
static const flat_port_access out_ax_swapped[] = {{1, 6, 0x12}, {1, 5, 0x42}};

#define PORT_CASE(id, ram, ports) \
    {id, 0x0fd5, STATE(0x1242, 0, 0, 0x0100), STATE(0x1242, 0, 0, 0x0102), \
     ram, 2, NULL, 0, ports, sizeof(ports) / sizeof((ports)[0]), 0, false, false}
static const cpu_vector out_al_ok = PORT_CASE("self/out-al-ok", out_al_ram, out_al_ports);
static const cpu_vector out_wrong_port = PORT_CASE("self/out-wrong-port", out_al_ram, out_al_wrong_port);
static const cpu_vector out_wrong_value = PORT_CASE("self/out-wrong-value", out_al_ram, out_al_wrong_value);
static const cpu_vector out_wrong_direction =
    PORT_CASE("self/out-wrong-direction", out_al_ram, out_al_wrong_direction);
static const cpu_vector out_ax_ok = PORT_CASE("self/out-ax-ok", out_ax_ram, out_ax_ports);
static const cpu_vector out_ax_order = PORT_CASE("self/out-ax-order", out_ax_ram, out_ax_swapped);
static const cpu_vector halts = {
    "self/halted-ok", 0x0fd5, STATE(0, 0, 0, 0x0100), STATE(0, 0, 0, 0x0101),
    hlt_ram, 1, NULL, 0, NULL, 0, 0, false, true
};
static const cpu_vector halt_unexpected = {
    "self/halted-wrong", 0x0fd5, STATE(0, 0, 0, 0x0100), STATE(0, 0, 0, 0x0101),
    hlt_ram, 1, NULL, 0, NULL, 0, 0, false, false
};
/* MOV [0],AX stores 0003 at 20000, which this vector does not list. */
static const cpu_vector stray_write = {
    "self/stray-write", 0x0fd5, STATE(0x0003, 0, 0, 0x0100), STATE(0x0003, 0, 0, 0x0103),
    store_word_ram, 3, NULL, 0, NULL, 0, 0, false, false
};

/* Sequence cases. self/seq-ok is HLT then a hardware wake through vector 23
 * (entry 5000:0300 at 0008C); each other case changes one expectation or input
 * so that one named branch of run_sequence must fire. */
static const flat_byte wake_ram[] = {
    {0x10100, 0xf4}, {0x10101, 0x90}, {0x0008c, 0x00}, {0x0008d, 0x03}, {0x0008e, 0x00}, {0x0008f, 0x50}
};
static const flat_byte wake_out[] = {
    {0x40ffa, 0x01}, {0x40ffb, 0x01}, {0x40ffc, 0x00}, {0x40ffd, 0x10}, {0x40ffe, 0x02}, {0x40fff, 0x02}
};
static const flat_byte wake_out_wrong[] = {
    {0x40ffa, 0x02}, {0x40ffb, 0x01}, {0x40ffc, 0x00}, {0x40ffd, 0x10}, {0x40ffe, 0x02}, {0x40fff, 0x02}
};
static const flat_byte f1_ram[] = {{0x10100, 0x90}, {0x10101, 0xf1}};

#define SEQ_REGS(sp, cs, ip, flags) \
    {0, 0, 0, 0, (sp), 0, 0, 0, (cs), 0x2000, 0x3000, 0x4000, (ip), (flags)}
#define SEQ_WAKE(id, ram, ram_n, out, irq_from, clocks, raw_check, raw) \
    SEQ_WAKE_STATUS(id, ram, ram_n, out, irq_from, 0x08, clocks, raw_check, raw)
#define SEQ_WAKE_STATUS(id, ram, ram_n, out, irq_from, status, clocks, raw_check, raw) \
    {{id, 0x0fd5, SEQ_REGS(0x1000, 0x1000, 0x0100, 0x0202), SEQ_REGS(0x0ffa, 0x5000, 0x0300, 0x0002), \
      ram, ram_n, out, 6, NULL, 0, 0x40ffe, false, false}, \
     .steps = 2, .irq = {0x20, (status), 0x08, irq_from, 0}, .last_clocks = clocks, \
     .check_raw_flags = raw_check, .raw_flags = raw}

static const sequence_vector seq_ok = SEQ_WAKE("self/seq-ok", wake_ram, 6, wake_out, 2, 32, true, 0x0002);
static const sequence_vector seq_wrong_byte =
    SEQ_WAKE("self/seq-wrong-byte", wake_ram, 6, wake_out_wrong, 2, 32, false, 0);
static const sequence_vector seq_wrong_clocks =
    SEQ_WAKE("self/seq-wrong-clocks", wake_ram, 6, wake_out, 2, 31, false, 0);
static const sequence_vector seq_unsupported = {
    {"self/seq-unsupported", 0x0fd5, SEQ_REGS(0x1000, 0x1000, 0x0100, 0x0002),
     SEQ_REGS(0x1000, 0x1000, 0x0102, 0x0002), f1_ram, 2, NULL, 0, NULL, 0, 0, false, false},
    .steps = 2
};
/* Same expectation as seq_ok but no line has status, so the CPU stays put. */
static const sequence_vector seq_lines_unset =
    SEQ_WAKE_STATUS("self/seq-lines-unset", wake_ram, 6, wake_out, 0, 0x00, 0, false, 0);
/* A status line is set but from_step is 0, so the IRQ would never be raised. */
static const sequence_vector seq_irq_never_raised =
    SEQ_WAKE("self/seq-irq-never-raised", wake_ram, 6, wake_out, 0, 0, false, 0);
static const sequence_vector seq_wrong_raw =
    SEQ_WAKE("self/seq-wrong-raw", wake_ram, 6, wake_out, 2, 32, true, 0x0202);

static bool expect_sequence(awb_machine *machine, const sequence_vector *sequence, const char *wanted)
{
    const char *result = run_sequence(machine, sequence);
    if (wanted ? result && strstr(result, wanted) : !result) return true;
    fprintf(stderr, "%s: self-test expected %s, got %s\n", sequence->vector.id,
            wanted ? wanted : "a pass", result ? result : "a pass");
    return false;
}

/* wanted is NULL for a case that must pass, else part of the required reason. */
static bool expect(awb_machine *machine, const cpu_vector *vector, const char *wanted)
{
    const char *result = run_vector(machine, vector);
    if (wanted ? result && strstr(result, wanted) : !result) return true;
    fprintf(stderr, "%s: self-test expected %s, got %s\n", vector->id,
            wanted ? wanted : "a pass", result ? result : "a pass");
    return false;
}

#define COUNT(table) (sizeof(table) / sizeof((table)[0]))

/* Hand vectors first, so their failures are not lost behind the report cap. */
static size_t vector_count(void)
{
    return COUNT(hand_vectors) + COUNT(corpus_vectors);
}

static const cpu_vector *vector_at(size_t index)
{
    return index < COUNT(hand_vectors) ? &hand_vectors[index] :
           &corpus_vectors[index - COUNT(hand_vectors)];
}

enum { CLASS_NONE, CLASS_DOCUMENTED, CLASS_ACCEPTED, CLASS_UNSUPPORTED };
enum { SUB_NONE = 8 };

typedef struct {
    unsigned class, matches;
    unsigned sub;  /* reg value used as a sub-opcode, or SUB_NONE */
    unsigned form; /* FORM_NONE, FORM_REG or FORM_MEM */
} form_class;

static void match_rows(form_class *found, unsigned class, const manifest_row *rows,
                       size_t count, unsigned opcode, unsigned second)
{
    for (size_t i = 0; i < count; ++i) {
        const manifest_row *row = &rows[i];
        unsigned reg = (second >> 3) & 7;
        unsigned form = row->forms == FORM_NONE ? FORM_NONE : second >= 0xc0 ? FORM_REG : FORM_MEM;
        if (opcode < row->first || opcode > row->last) continue;
        if (form != FORM_NONE && !(row->forms & form)) continue;
        if (row->subs != NO_SUB && !(row->subs & (1u << reg))) continue;
        if (row->second == SECOND_0A && second != 0x0a) continue;
        if (row->second == SECOND_NOT_0A && second == 0x0a) continue;
        ++found->matches;
        found->class = class;
        found->form = form;
        found->sub = row->subs != NO_SUB ? reg : SUB_NONE;
    }
}

/* The three row tables the coverage walk judges. A test can supply others. */
typedef struct {
    const manifest_row *documented, *accepted, *unsupported;
    size_t documented_count, accepted_count, unsupported_count;
} row_tables;

static const row_tables production_tables = {
    documented_rows, accepted_rows, unsupported_rows,
    COUNT(documented_rows), COUNT(accepted_rows), COUNT(unsupported_rows)
};

static form_class classify(const row_tables *tables, unsigned opcode, unsigned second)
{
    form_class found = {CLASS_NONE, 0, SUB_NONE, FORM_NONE};
    match_rows(&found, CLASS_DOCUMENTED, tables->documented, tables->documented_count, opcode, second);
    match_rows(&found, CLASS_ACCEPTED, tables->accepted, tables->accepted_count, opcode, second);
    match_rows(&found, CLASS_UNSUPPORTED, tables->unsupported, tables->unsupported_count,
               opcode, second);
    return found;
}

static bool is_prefix(unsigned opcode)
{
    for (size_t i = 0; i < COUNT(prefix_rows); ++i)
        if (prefix_rows[i].byte == opcode) return true;
    return false;
}

/* Steps one instruction from a full CPU reset, then returns memory to zero. */
static bool probe(awb_machine *machine, bool nonzero, uint8_t first, uint8_t second)
{
    static const awb_cpu zero = {0}, busy = {
        .r = {0x1234, 0x0003, 0x0056, 0x0200, 0x1000, 0x0300, 0x0400, 0x0500},
        .cs = 0x1000, .ds = 0x2000, .es = 0x3000, .ss = 0x4000, .ip = 0x0100, .flags = 0xf002
    };
    machine->cpu = nonzero ? busy : zero;
    machine->sphinx = false;
    uint32_t address = ((uint32_t)machine->cpu.cs << 4) + machine->cpu.ip;
    flat_log_reset();
    flat_poke(address, first);
    flat_poke(address + 1, second);
    bool ran = awb_cpu_step(machine) != 0;
    for (size_t i = 0; i < flat_write_count(); ++i) flat_poke(flat_write_address(i), 0);
    flat_poke(address, 0);
    flat_poke(address + 1, 0);
    return ran;
}

/* NULL when the core did what the class requires: a documented or accepted
 * form must run and an expected-unsupported form must not. */
static const char *judge(bool ran, unsigned class)
{
    if (class == CLASS_UNSUPPORTED) return ran ? "unsupported form executes" : NULL;
    if (ran) return NULL;
    return class == CLASS_DOCUMENTED ? "documented form reports unsupported" :
                                       "accepted form reports unsupported";
}

/* The first problem the coverage walk or the cell check found is kept in
 * coverage_problem so the self-tests can check what was reported. */
static char coverage_problem[200];
static bool coverage_quiet;

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
static void coverage_report(const char *format, ...)
{
    char line[sizeof(coverage_problem)];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    if (!coverage_problem[0]) snprintf(coverage_problem, sizeof(coverage_problem), "%s", line);
    if (!coverage_quiet) fprintf(stderr, "cpu_opcodes: %s\n", line);
}

static void report_form(unsigned opcode, unsigned sub, unsigned form, const char *problem)
{
    char suffix[16] = "";
    if (sub != SUB_NONE) snprintf(suffix, sizeof(suffix), " /%u", sub);
    coverage_report("opcode %02X%s%s: %s", opcode, suffix,
                    form == FORM_REG ? " reg" : form == FORM_MEM ? " mem" : "", problem);
}

static bool check_prefixes(awb_machine *machine)
{
    bool passed = true;
    for (size_t i = 0; i < COUNT(prefix_probes); ++i) {
        uint8_t prefix = prefix_probes[i].prefix, opcode = prefix_probes[i].opcode;
        unsigned class = prefix_probes[i].rule == PREFIX_ACCEPTED ? CLASS_ACCEPTED : CLASS_DOCUMENTED;
        const char *problem = NULL;
        for (int state = 0; state < 2 && !problem; ++state)
            problem = judge(probe(machine, state != 0, prefix, opcode), class);
        if (problem) {
            coverage_report("opcode %02X before %02X (%s): %s", (unsigned)prefix,
                            (unsigned)opcode, prefix_probes[i].reason, problem);
            passed = false;
        }
    }
    return passed;
}

/* The locked cell and form counts of each class (tests/cpu-manifest.h). */
typedef struct {
    unsigned documented_cells, documented_forms, accepted_cells, accepted_forms,
             unsupported_cells, unsupported_forms;
} locked_counts;

static const locked_counts production_counts = {DOCUMENTED_CELLS, DOCUMENTED_FORMS,
                                                ACCEPTED_CELLS, ACCEPTED_FORMS,
                                                UNSUPPORTED_CELLS, UNSUPPORTED_FORMS};

/* Two-way check: what the manifest says runs must run, and nothing else may.
 * The cell and form counts of the three classes are recounted here and compared
 * with locked, unless locked is NULL (the self-tests that change the tables). */
static bool check_coverage(awb_machine *machine, const row_tables *tables,
                           const locked_counts *locked)
{
    static bool seen[CLASS_UNSUPPORTED + 1][256][SUB_NONE + 1][3], reported[256][SUB_NONE + 1][3];
    unsigned cells[CLASS_UNSUPPORTED + 1] = {0}, forms[CLASS_UNSUPPORTED + 1] = {0}, reports = 0;
    bool passed = true;
    memset(seen, 0, sizeof(seen));
    memset(reported, 0, sizeof(reported));
    coverage_problem[0] = '\0';
    for (unsigned opcode = 0; opcode < 256; ++opcode) {
        bool form_seen[CLASS_UNSUPPORTED + 1][SUB_NONE + 1] = {{false}};
        for (unsigned second = 0; second < 256; ++second) {
            form_class found = classify(tables, opcode, second);
            const char *problem = NULL;
            unsigned sub = found.sub, form = found.form;
            if (found.matches != (is_prefix(opcode) ? 0u : 1u)) {
                sub = (second >> 3) & 7;
                form = second >= 0xc0 ? FORM_REG : FORM_MEM;
                problem = found.matches ? "classified twice" : "unclassified form";
            } else if (!found.matches) {
                continue; /* prefix bytes are probed with a following instruction */
            } else {
                if (!seen[found.class][opcode][sub][form]) {
                    seen[found.class][opcode][sub][form] = true;
                    ++cells[found.class];
                    forms[found.class] += !form_seen[found.class][sub];
                    form_seen[found.class][sub] = true;
                }
                for (int state = 0; state < 2 && !problem; ++state)
                    problem = judge(probe(machine, state != 0, (uint8_t)opcode, (uint8_t)second),
                                    found.class);
            }
            if (!problem) continue;
            passed = false;
            if (reported[opcode][sub][form]) continue;
            reported[opcode][sub][form] = true;
            if (reports++ < MAX_REPORTS) report_form(opcode, sub, form, problem);
        }
    }
    if (locked) {
        if (cells[CLASS_DOCUMENTED] != locked->documented_cells ||
            forms[CLASS_DOCUMENTED] != locked->documented_forms) {
            coverage_report("manifest has %u documented cells and %u forms, expected %u and %u",
                            cells[CLASS_DOCUMENTED], forms[CLASS_DOCUMENTED],
                            locked->documented_cells, locked->documented_forms);
            passed = false;
        }
        if (cells[CLASS_ACCEPTED] != locked->accepted_cells ||
            forms[CLASS_ACCEPTED] != locked->accepted_forms) {
            coverage_report("manifest has %u accepted cells and %u forms, expected %u and %u",
                            cells[CLASS_ACCEPTED], forms[CLASS_ACCEPTED],
                            locked->accepted_cells, locked->accepted_forms);
            passed = false;
        }
        if (cells[CLASS_UNSUPPORTED] != locked->unsupported_cells ||
            forms[CLASS_UNSUPPORTED] != locked->unsupported_forms) {
            coverage_report("manifest has %u expected-unsupported cells and %u forms, "
                            "expected %u and %u", cells[CLASS_UNSUPPORTED],
                            forms[CLASS_UNSUPPORTED], locked->unsupported_cells,
                            locked->unsupported_forms);
            passed = false;
        }
    }
    passed &= check_prefixes(machine);
    if (locked && !coverage_quiet)
        printf("cpu_opcodes: cells: %u documented, %u accepted, %u expected unsupported\n",
               cells[CLASS_DOCUMENTED], cells[CLASS_ACCEPTED], cells[CLASS_UNSUPPORTED]);
    return passed;
}

typedef struct {
    uint8_t opcode, mod, reg, rm; /* the last three are the byte after opcode */
} decoded;

static uint8_t vector_byte(const cpu_vector *vector, uint16_t offset)
{
    uint32_t address = (((uint32_t)vector->before[V_CS] << 4) + offset) & 0xfffff;
    for (size_t i = 0; i < vector->ram_count; ++i)
        if (vector->ram[i].address == address) return vector->ram[i].value;
    return 0;
}

/* Reads the vector's own instruction bytes; it never asks the CPU what ran. */
static decoded decode_vector(const cpu_vector *vector)
{
    uint16_t offset = vector->before[V_IP];
    uint8_t opcode = vector_byte(vector, offset);
    for (unsigned i = 0; i < 0x10000 && is_prefix(opcode); ++i)
        opcode = vector_byte(vector, ++offset);
    uint8_t modrm = vector_byte(vector, (uint16_t)(offset + 1));
    return (decoded){opcode, (uint8_t)(modrm >> 6), (uint8_t)((modrm >> 3) & 7),
                     (uint8_t)(modrm & 7)};
}

/* Cells with a vector that passed, by class: AAM with base 0A is documented and
 * with another immediate is accepted, and both are the same opcode cell. */
typedef bool checked_cells[CLASS_UNSUPPORTED + 1][256][SUB_NONE + 1][3];
static checked_cells behavior_checked;

static void mark_cell(const cpu_vector *vector)
{
    decoded found = decode_vector(vector);
    uint8_t modrm = (uint8_t)((found.mod << 6) | (found.reg << 3) | found.rm);
    form_class cell = classify(&production_tables, found.opcode, modrm);
    behavior_checked[cell.class][found.opcode][cell.sub][cell.form] = true;
}

/* A documented or accepted cell that runs needs a behavior check, not only a
 * probe. */
/* checked is not const-qualified: a pointer to a const array is not compatible in ISO C. */
static bool check_cell_vectors(const row_tables *tables, checked_cells *checked)
{
    static bool reported[256][SUB_NONE + 1][3];
    unsigned reports = 0;
    bool passed = true;
    memset(reported, 0, sizeof(reported));
    coverage_problem[0] = '\0';
    for (unsigned opcode = 0; opcode < 256; ++opcode)
        for (unsigned second = 0; second < 256; ++second) {
            form_class found = classify(tables, opcode, second);
            if ((found.class != CLASS_DOCUMENTED && found.class != CLASS_ACCEPTED) ||
                (*checked)[found.class][opcode][found.sub][found.form] ||
                reported[opcode][found.sub][found.form])
                continue;
            reported[opcode][found.sub][found.form] = true;
            passed = false;
            if (reports++ < MAX_REPORTS)
                report_form(opcode, found.sub, found.form,
                            found.class == CLASS_DOCUMENTED ? "documented cell has no passing vector" :
                                                              "accepted cell has no passing vector");
        }
    return passed;
}

/* Sequences never mark a documented cell. */
static bool run_sequences(awb_machine *machine)
{
    size_t count = COUNT(sequence_vectors), passed = 0, reports = 0;
    for (size_t i = 0; i < count; ++i) {
        const char *result = run_sequence(machine, &sequence_vectors[i]);
        if (!result) {
            ++passed;
        } else if (reports++ < MAX_REPORTS) {
            fprintf(stderr, "%s\n", result);
        }
    }
    printf("cpu_opcodes: %zu of %zu sequences passed\n", passed, count);
    if (!count) fprintf(stderr, "cpu_opcodes: empty sequence array\n");
    return count && passed == count;
}

/* The mask register (tests/cpu-manifest.h). The first problem found is kept in
 * register_problem so the self-tests can check what was reported. */
static char register_problem[200];
static bool register_quiet;

static void flag_names(uint16_t bits, char *out, size_t size)
{
    static const struct { uint16_t bit; const char *name; } names[] = {
        {0x0001, "CF"}, {0x0004, "PF"}, {0x0010, "AF"}, {0x0040, "ZF"}, {0x0080, "SF"},
        {0x0100, "TF"}, {0x0200, "IF"}, {0x0400, "DF"}, {0x0800, "OF"}
    };
    size_t used = 0;
    out[0] = '\0';
    for (size_t i = 0; i < COUNT(names); ++i)
        if ((bits & names[i].bit) && used + 4 < size)
            used += (size_t)snprintf(out + used, size - used, "%s%s", used ? " " : "", names[i].name);
    if (!used) snprintf(out, size, "none");
}

static bool is_hand_row(const mask_row *row)
{
    return !strncmp(row->source, "hand/", 5);
}

/* A corpus id is two hex digits, an optional ".N" sub-opcode, then "/IDX". */
static bool parse_stem(const char *id, unsigned *opcode, unsigned *sub)
{
    char *end;
    if (!id[0] || !id[1]) return false;
    char digits[3] = {id[0], id[1], '\0'};
    unsigned long value = strtoul(digits, &end, 16);
    if (*end) return false;
    *opcode = (unsigned)value;
    *sub = SUB_NONE;
    const char *rest = id + 2;
    if (*rest == '.') {
        if (rest[1] < '0' || rest[1] > '7') return false;
        *sub = (unsigned)(rest[1] - '0');
        rest += 2;
    }
    return *rest == '/';
}

static bool row_matches(const mask_row *row, const cpu_vector *vector)
{
    if (is_hand_row(row)) return !strncmp(vector->id, row->source, strlen(row->source));
    unsigned opcode, sub;
    if (strcmp(row->source, "V20") || !parse_stem(vector->id, &opcode, &sub)) return false;
    if (opcode < row->first || opcode > row->last) return false;
    return row->subs == NO_SUB || (sub != SUB_NONE && (row->subs & (1u << sub)));
}

static void register_report(unsigned *problems, const char *format, ...)
{
    char line[sizeof(register_problem)];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    if (!*problems) snprintf(register_problem, sizeof(register_problem), "%s", line);
    if ((*problems)++ < MAX_REPORTS && !register_quiet) fprintf(stderr, "cpu_opcodes: %s\n", line);
}

/* Returns the number of problems: a vector hiding a bit that no row names, a hand
 * vector whose hidden bits differ from its exact row, overlapping hand prefixes,
 * and a row under which no vector hides any named bit. */
static unsigned check_mask_register(const mask_row *rows, size_t row_count,
                                    const cpu_vector *const *lists, const size_t *counts,
                                    size_t list_count)
{
    unsigned problems = 0;
    bool used[64] = {false};
    register_problem[0] = '\0';
    if (row_count > COUNT(used)) {
        register_report(&problems, "mask register has more than %zu rows", COUNT(used));
        return problems;
    }
    for (size_t a = 0; a < row_count; ++a)
        for (size_t b = a + 1; b < row_count; ++b)
            if (is_hand_row(&rows[a]) && is_hand_row(&rows[b]) &&
                (!strncmp(rows[a].source, rows[b].source, strlen(rows[a].source)) ||
                 !strncmp(rows[a].source, rows[b].source, strlen(rows[b].source))))
                register_report(&problems, "mask register hand prefixes overlap: %s and %s",
                                rows[a].source, rows[b].source);
    for (size_t l = 0; l < list_count; ++l)
        for (size_t v = 0; v < counts[l]; ++v) {
            const cpu_vector *vector = &lists[l][v];
            uint16_t hidden = (uint16_t)(FLAG_BITS & ~vector->flags_mask), covered = 0;
            char hidden_names[48], row_names[48];
            for (size_t r = 0; r < row_count; ++r) {
                if (!row_matches(&rows[r], vector)) continue;
                covered |= rows[r].ignored;
                if (hidden & rows[r].ignored) used[r] = true;
                if (is_hand_row(&rows[r]) && hidden != rows[r].ignored) {
                    flag_names(hidden, hidden_names, sizeof(hidden_names));
                    flag_names(rows[r].ignored, row_names, sizeof(row_names));
                    register_report(&problems, "%s: hand vector hides %s but its register row says %s",
                                    vector->id, hidden_names, row_names);
                }
            }
            if (hidden & ~covered) {
                flag_names((uint16_t)(hidden & ~covered), hidden_names, sizeof(hidden_names));
                register_report(&problems, "%s: mask hides %s, which no register row names",
                                vector->id, hidden_names);
            }
        }
    for (size_t r = 0; r < row_count; ++r)
        if (!used[r]) {
            char range[48];
            if (is_hand_row(&rows[r]))
                snprintf(range, sizeof(range), "%s", rows[r].source);
            else
                snprintf(range, sizeof(range), "%02X-%02X sub %02X", rows[r].first, rows[r].last,
                         rows[r].subs);
            register_report(&problems, "mask register row matches no vector: %s %s", range,
                            rows[r].reason);
        }
    return problems;
}

static void print_mask_register(void)
{
    printf("cpu_opcodes: mask register\n");
    for (size_t r = 0; r < COUNT(mask_register); ++r) {
        const mask_row *row = &mask_register[r];
        char range[40], bits[48], subs[24] = "";
        flag_names(row->ignored, bits, sizeof(bits));
        if (is_hand_row(row)) {
            snprintf(range, sizeof(range), "%s*", row->source);
        } else {
            if (row->first == row->last) snprintf(range, sizeof(range), "%02X", row->first);
            else snprintf(range, sizeof(range), "%02X-%02X", row->first, row->last);
            size_t used = 0;
            for (unsigned sub = 0; sub < 8 && row->subs; ++sub)
                if (row->subs & (1u << sub))
                    used += (size_t)snprintf(subs + used, sizeof(subs) - used, " /%u", sub);
        }
        printf("  %s%s %s ignores %s (%s): %s\n", range, subs, is_hand_row(row) ? "hand" : row->source,
               bits, row->confidence, row->reason);
    }
}

static bool check_register(void)
{
    const cpu_vector *lists[] = {hand_vectors, corpus_vectors};
    const size_t counts[] = {COUNT(hand_vectors), COUNT(corpus_vectors)};
    print_mask_register();
    return check_mask_register(mask_register, COUNT(mask_register), lists, counts, 2) == 0;
}

/* Mask register cases. Each is a one-row or one-vector register that makes one
 * check fire (or none). The vectors carry only an id and a mask. */
static const cpu_vector reg_or_hides_of = {.id = "08/1", .flags_mask = 0x07d5};
static const cpu_vector reg_or_hides_af = {.id = "08/2", .flags_mask = 0x0fc5};
static const cpu_vector reg_daa_full = {.id = "27/1", .flags_mask = 0x0fd5};
static const cpu_vector reg_hand_wider = {.id = "hand/probe-1", .flags_mask = 0x0f01};
static const mask_row reg_af_row = {0x08, 0x0d, NO_SUB, MF_AF, "V20", "HIGH", "AF test row"};
static const mask_row reg_daa_row = {0x27, 0x27, NO_SUB, MF_OF, "V20", "HIGH", "stale test row"};
static const mask_row reg_hand_row = {0, 0, NO_SUB, MF_SF | MF_ZF | MF_AF, "hand/probe-",
                                      "HIGH", "exact test row"};

/* wanted is NULL for a register that must be clean, else part of the first problem. */
static bool expect_register(const mask_row *rows, size_t row_count, const cpu_vector *vectors,
                            size_t vector_total, const char *wanted)
{
    const cpu_vector *lists[] = {vectors};
    const size_t counts[] = {vector_total};
    register_quiet = true;
    unsigned problems = check_mask_register(rows, row_count, lists, counts, 1);
    register_quiet = false;
    if (wanted ? problems && strstr(register_problem, wanted) : !problems) return true;
    fprintf(stderr, "mask register self-test expected %s, got %s\n", wanted ? wanted : "a pass",
            problems ? register_problem : "a pass");
    return false;
}

/* Gate cases. Each runs the coverage walk or the cell check on a changed copy of
 * the row tables and expects one named message first. */
enum { MAX_ROWS = 128 };

typedef struct {
    manifest_row documented[MAX_ROWS], accepted[MAX_ROWS], unsupported[MAX_ROWS];
    row_tables tables;
} table_copy;

static void copy_tables(table_copy *copy)
{
    memcpy(copy->documented, documented_rows, sizeof(documented_rows));
    memcpy(copy->accepted, accepted_rows, sizeof(accepted_rows));
    memcpy(copy->unsupported, unsupported_rows, sizeof(unsupported_rows));
    copy->tables = (row_tables){copy->documented, copy->accepted, copy->unsupported,
                                COUNT(documented_rows), COUNT(accepted_rows),
                                COUNT(unsupported_rows)};
}

/* Removes the row that covers exactly first..last from the documented copy. */
static bool drop_documented(table_copy *copy, uint8_t first, uint8_t last)
{
    for (size_t i = 0; i < copy->tables.documented_count; ++i)
        if (copy->documented[i].first == first && copy->documented[i].last == last) {
            memmove(&copy->documented[i], &copy->documented[i + 1],
                    (copy->tables.documented_count - i - 1) * sizeof(manifest_row));
            --copy->tables.documented_count;
            return true;
        }
    return false;
}

static bool gate_said(const char *wanted, const char *what)
{
    if (strstr(coverage_problem, wanted)) return true;
    fprintf(stderr, "gate self-test %s: expected \"%s\", got \"%s\"\n", what, wanted,
            coverage_problem[0] ? coverage_problem : "no problem");
    return false;
}

/* No table names 40-4F, so the walk reports the first of them as unclassified. */
static bool gate_reports_unlisted(awb_machine *machine)
{
    table_copy copy;
    copy_tables(&copy);
    if (!drop_documented(&copy, 0x40, 0x4f)) return false;
    coverage_quiet = true;
    bool passed = check_coverage(machine, &copy.tables, NULL);
    coverage_quiet = false;
    return !passed && gate_said("opcode 40 /0 mem: unclassified form", "unlisted opcode");
}

/* Every cell has a check but one documented cell and one accepted cell lose it. */
static bool gate_reports_missing_vector(void)
{
    static checked_cells checked;
    memset(checked, 1, sizeof(checked));
    coverage_quiet = true;
    bool clean = check_cell_vectors(&production_tables, &checked);
    checked[CLASS_DOCUMENTED][0x90][SUB_NONE][FORM_NONE] = false;
    bool documented = !check_cell_vectors(&production_tables, &checked) &&
                      gate_said("opcode 90: documented cell has no passing vector",
                                "documented cell without a vector");
    checked[CLASS_DOCUMENTED][0x90][SUB_NONE][FORM_NONE] = true;
    checked[CLASS_ACCEPTED][0xd8][SUB_NONE][FORM_REG] = false;
    bool accepted = !check_cell_vectors(&production_tables, &checked) &&
                    gate_said("opcode D8 reg: accepted cell has no passing vector",
                              "accepted cell without a vector");
    coverage_quiet = false;
    return clean && documented && accepted;
}

/* AAM with base 0A and AAM with another immediate are the same cell of the
 * opcode map: a vector for the documented one must not stand in for the accepted one. */
static bool gate_reports_missing_accepted_aam_vector(void)
{
    static checked_cells checked;
    memset(checked, 1, sizeof(checked)); /* the documented D4 cell keeps its vector */
    coverage_quiet = true;
    bool clean = check_cell_vectors(&production_tables, &checked);
    checked[CLASS_ACCEPTED][0xd4][SUB_NONE][FORM_NONE] = false;
    bool missing = !check_cell_vectors(&production_tables, &checked) &&
                   gate_said("opcode D4: accepted cell has no passing vector",
                             "accepted AAM cell without a vector");
    coverage_quiet = false;
    return clean && missing;
}

/* The locked counts are compared in a run that is not the production one. */
static bool lock_fails(awb_machine *machine, locked_counts locked, const char *wanted,
                       const char *what)
{
    coverage_quiet = true;
    bool passed = check_coverage(machine, &production_tables, &locked);
    coverage_quiet = false;
    return !passed && gate_said(wanted, what);
}

static bool gate_reports_wrong_counts(awb_machine *machine)
{
    locked_counts wrong = production_counts;
    wrong.documented_cells += 1;
    bool documented = lock_fails(machine, wrong, "manifest has 532 documented cells and 385 forms, expected 533 and 385",
                                 "documented cell count");
    wrong = production_counts;
    wrong.accepted_forms += 1;
    bool accepted = lock_fails(machine, wrong, "manifest has 10 accepted cells and 10 forms, expected 10 and 11",
                               "accepted form count");
    wrong = production_counts;
    wrong.unsupported_forms -= 1;
    bool unsupported = lock_fails(machine, wrong, "manifest has 104 expected-unsupported cells and 59 forms, expected 104 and 58",
                                  "expected-unsupported form count");
    return documented && accepted && unsupported;
}

/* NOP is listed as expected-unsupported although the core runs it. */
static bool gate_reports_unsupported_runs(awb_machine *machine)
{
    table_copy copy;
    copy_tables(&copy);
    for (size_t i = 0; i < copy.tables.documented_count; ++i)
        if (copy.documented[i].first == 0x90 && copy.documented[i].last == 0x97)
            copy.documented[i].first = 0x91;
    copy.unsupported[copy.tables.unsupported_count++] =
        (manifest_row){0x90, 0x90, NO_SUB, FORM_NONE, SECOND_ANY, "test row"};
    coverage_quiet = true;
    bool passed = check_coverage(machine, &copy.tables, NULL);
    coverage_quiet = false;
    return !passed && gate_said("opcode 90: unsupported form executes", "unsupported form runs");
}

enum { SELF_TESTS = 29 };

static int self_test(awb_machine *machine)
{
    unsigned passed = 0;
    passed += expect(machine, &flags_word_same, NULL);
    passed += expect(machine, &flags_word_differs, "flags word at 20000");
    step_cap = 4;
    passed += expect(machine, &over_step_cap, "step cap reached");
    step_cap = DEFAULT_STEP_CAP;
    passed += expect(machine, &over_log, "log overflow");
    passed += expect(machine, &out_al_ok, NULL);
    passed += expect(machine, &out_wrong_port, "port number");
    passed += expect(machine, &out_wrong_value, "port value");
    passed += expect(machine, &out_wrong_direction, "port direction");
    passed += expect(machine, &out_ax_ok, NULL);
    passed += expect(machine, &out_ax_order, "port number");
    passed += expect(machine, &halts, NULL);
    passed += expect(machine, &halt_unexpected, "halted expected 0000, got 0001");
    passed += expect(machine, &stray_write, "byte 20000");
    passed += expect_sequence(machine, &seq_ok, NULL);
    passed += expect_sequence(machine, &seq_wrong_byte, "byte 40FFA");
    passed += expect_sequence(machine, &seq_wrong_clocks, "clocks expected 31, got 32");
    passed += expect_sequence(machine, &seq_unsupported, "unsupported instruction at step 2");
    passed += expect_sequence(machine, &seq_lines_unset, "SP expected 0FFA, got 1000");
    passed += expect_sequence(machine, &seq_irq_never_raised, "from_step is 0");
    passed += expect_sequence(machine, &seq_wrong_raw, "raw flags expected 0202, got 0002");
    passed += expect_register(&reg_af_row, 1, &reg_or_hides_of, 1, "08/1: mask hides OF");
    passed += expect_register(&reg_daa_row, 1, &reg_daa_full, 1, "row matches no vector");
    passed += expect_register(&reg_af_row, 1, &reg_or_hides_af, 1, NULL);
    passed += expect_register(&reg_hand_row, 1, &reg_hand_wider, 1,
                              "hand/probe-1: hand vector hides PF AF ZF SF but");
    passed += gate_reports_unlisted(machine);
    passed += gate_reports_missing_vector();
    passed += gate_reports_missing_accepted_aam_vector();
    passed += gate_reports_wrong_counts(machine);
    passed += gate_reports_unsupported_runs(machine);
    printf("cpu_opcodes_selftest: %u of %u\n", passed, SELF_TESTS);
    return passed == SELF_TESTS ? EXIT_SUCCESS : EXIT_FAILURE;
}

static int replay(awb_machine *machine)
{
    size_t count = vector_count(), passed = 0, reports = 0;
    bool failed = false;
    for (size_t i = 0; i < count; ++i) {
        const cpu_vector *vector = vector_at(i);
        const char *result = run_vector(machine, vector);
        if (!result) {
            ++passed;
            mark_cell(vector);
        } else {
            failed = true;
            if (reports++ < MAX_REPORTS) fprintf(stderr, "%s\n", result);
        }
    }
    printf("cpu_opcodes: %zu of %zu vectors passed\n", passed, count);
    failed |= !run_sequences(machine);
    failed |= !check_cell_vectors(&production_tables, &behavior_checked);
    if (!COUNT(hand_vectors) || !COUNT(corpus_vectors)) {
        fprintf(stderr, "cpu_opcodes: empty vector array\n");
        failed = true;
    }
    return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
    bool testing_harness = argc == 2 && !strcmp(argv[1], "--self-test");
    if (argc != 1 && !testing_harness) {
        fprintf(stderr, "usage: %s [--self-test]\n", argv[0]);
        return EXIT_FAILURE;
    }
    awb_machine *machine = calloc(1, sizeof(*machine));
    if (!machine) return EXIT_FAILURE;
    int status;
    if (testing_harness) {
        status = self_test(machine);
    } else {
        bool covered = check_coverage(machine, &production_tables, &production_counts);
        bool registered = check_register();
        status = replay(machine);
        if (!covered || !registered) status = EXIT_FAILURE;
    }
    free(machine);
    return status;
}
