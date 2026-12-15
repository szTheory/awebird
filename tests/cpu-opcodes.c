/* Replays instruction vectors through src/cpu.c on the flat test bus. */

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

static const cpu_vector vectors[] = {
#include "fixtures/v30mz/vectors.inc"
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

/* wanted is NULL for a case that must pass, else part of the required reason. */
static bool expect(awb_machine *machine, const cpu_vector *vector, const char *wanted)
{
    const char *result = run_vector(machine, vector);
    if (wanted ? result && strstr(result, wanted) : !result) return true;
    fprintf(stderr, "%s: self-test expected %s, got %s\n", vector->id,
            wanted ? wanted : "a pass", result ? result : "a pass");
    return false;
}

static int self_test(awb_machine *machine)
{
    unsigned passed = 0;
    passed += expect(machine, &flags_word_same, NULL);
    passed += expect(machine, &flags_word_differs, "flags word at 20000");
    step_cap = 4;
    passed += expect(machine, &over_step_cap, "step cap reached");
    step_cap = DEFAULT_STEP_CAP;
    passed += expect(machine, &over_log, "log overflow");
    printf("cpu_opcodes_selftest: %u of 4\n", passed);
    return passed == 4 ? EXIT_SUCCESS : EXIT_FAILURE;
}

static int replay(awb_machine *machine)
{
    size_t count = sizeof(vectors) / sizeof(vectors[0]), passed = 0, reports = 0;
    for (size_t i = 0; i < count; ++i) {
        const char *result = run_vector(machine, &vectors[i]);
        if (!result) ++passed;
        else if (reports++ < MAX_REPORTS) fprintf(stderr, "%s\n", result);
    }
    printf("cpu_opcodes: %zu of %zu vectors passed\n", passed, count);
    return count && passed == count ? EXIT_SUCCESS : EXIT_FAILURE;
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
    int status = testing_harness ? self_test(machine) : replay(machine);
    free(machine);
    return status;
}
