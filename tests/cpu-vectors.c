#include "machine_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { V_CS = 8, V_DS, V_ES, V_SS, V_IP, V_FLAGS, V_REG_COUNT };

typedef struct {
    uint16_t address;
    uint8_t before, after;
} memory_byte;

typedef struct {
    const char *id;
    uint16_t flags_mask;
    uint16_t before[V_REG_COUNT], after[V_REG_COUNT];
    memory_byte memory[8];
    size_t memory_count;
} cpu_vector;

static const cpu_vector vectors[] = {
#include "fixtures/8086/vectors.inc"
};

static bool check_vector(awb_machine *machine, const cpu_vector *vector)
{
    static const char *const names[] = {
        "AX", "CX", "DX", "BX", "SP", "BP", "SI", "DI",
        "CS", "DS", "ES", "SS", "IP", "FLAGS"
    };
    const uint16_t *before = vector->before;
    uint8_t expected_ram[MONO_RAM_BYTES] = {0};
    machine->cpu = (awb_cpu){
        .cs = before[V_CS], .ds = before[V_DS], .es = before[V_ES],
        .ss = before[V_SS], .ip = before[V_IP], .flags = before[V_FLAGS] | 2u
    };
    memcpy(machine->cpu.r, before, sizeof(machine->cpu.r));
    memset(machine->ram, 0, sizeof(machine->ram));
    for (size_t i = 0; i < vector->memory_count; ++i) {
        memory_byte byte = vector->memory[i];
        machine->ram[byte.address] = byte.before;
        expected_ram[byte.address] = byte.after;
    }

    if (!awb_cpu_step(machine)) {
        fprintf(stderr, "%s: unsupported instruction\n", vector->id);
        return false;
    }
    const awb_cpu *cpu = &machine->cpu;
    uint16_t actual[V_REG_COUNT] = {
        [V_CS] = cpu->cs, [V_DS] = cpu->ds, [V_ES] = cpu->es, [V_SS] = cpu->ss,
        [V_IP] = cpu->ip, [V_FLAGS] = cpu->flags & vector->flags_mask
    };
    memcpy(actual, cpu->r, sizeof(cpu->r));
    for (size_t i = 0; i < V_REG_COUNT; ++i) {
        if (actual[i] != vector->after[i]) {
            fprintf(stderr, "%s: %s expected %04x, got %04x\n", vector->id,
                    names[i], (unsigned)vector->after[i], (unsigned)actual[i]);
            return false;
        }
    }
    for (unsigned i = 0; i < MONO_RAM_BYTES; ++i) {
        if (machine->ram[i] != expected_ram[i]) {
            fprintf(stderr, "%s: RAM[%04x] expected %02x, got %02x\n",
                    vector->id, i, (unsigned)expected_ram[i], (unsigned)machine->ram[i]);
            return false;
        }
    }
    return true;
}

int main(void)
{
    awb_machine *machine = awb_create(NULL);
    if (!machine) return EXIT_FAILURE;
    bool passed = true;
    for (size_t i = 0; i < sizeof(vectors) / sizeof(vectors[0]); ++i) {
        if (!check_vector(machine, &vectors[i])) passed = false;
    }
    awb_destroy(machine);
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
