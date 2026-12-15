#include "trace.h"
#include "cpu_internal.h"

#include <inttypes.h>
#include <stdio.h>

enum { PC_COUNT = 1 << 20, EVENT_COUNT = 128, TOP_PC_COUNT = 12, SINGLE_STEP = 8 };

typedef struct {
    uint64_t count, first_clock, last_clock;
    unsigned first_value, last_value;
} port_stat;

typedef struct {
    uint64_t reads, writes;
    uint32_t last_read, last_write;
} bank_stat;

typedef struct {
    uint64_t clock;
    uint32_t pc;
    const char *kind;
    unsigned arg, value;
} event;

typedef struct {
    uint64_t steps, reads, writes, interrupts, halts;
} counts;

static uint64_t pcs[PC_COUNT];
static port_stat reads[256], writes[256];
static uint64_t interrupts[SINGLE_STEP + 1];
static bank_stat banks[16];
static event events[EVENT_COUNT];
static uint64_t event_count;
static counts total, previous;
static uint32_t step_pc;
static bool took_interrupt;
static uint8_t final_lcd, final_irq_enable, final_irq_pending;
static bool final_halted, final_if;

unsigned awb_cpu_step_real(awb_machine *machine);
unsigned awb_cpu_take_pending_real(awb_machine *machine);
uint8_t awb_in_real(const awb_machine *machine, uint8_t port);
void awb_out_real(awb_machine *machine, uint8_t port, uint8_t value);
uint8_t awb_read_real(const awb_machine *machine, uint32_t address);
void awb_write_real(awb_machine *machine, uint32_t address, uint8_t value);

static void record(const awb_machine *machine, const char *kind, unsigned arg, unsigned value)
{
    events[event_count % EVENT_COUNT] =
        (event){machine->execution.clocks, step_pc, kind, arg, value};
    ++event_count;
}

static void touch(port_stat *stat, uint64_t clock, uint8_t value)
{
    if (!stat->count++) {
        stat->first_clock = clock;
        stat->first_value = value;
    }
    stat->last_clock = clock;
    stat->last_value = value;
}

uint8_t awb_in(const awb_machine *machine, uint8_t port)
{
    uint8_t value = awb_in_real(machine, port);
    touch(&reads[port], machine->execution.clocks, value);
    ++total.reads;
    record(machine, "in", port, value);
    trace_audio_access(machine, step_pc, false, port, value);
    return value;
}

void awb_out(awb_machine *machine, uint8_t port, uint8_t value)
{
    touch(&writes[port], machine->execution.clocks, value);
    ++total.writes;
    record(machine, "out", port, value);
    awb_out_real(machine, port, value);
    trace_audio_access(machine, step_pc, true, port, value);
}

uint8_t awb_read(const awb_machine *machine, uint32_t address)
{
    address &= PC_COUNT - 1;
    unsigned window = address >> 16;
    unsigned firmware_size = machine->sphinx ? AWB_COLOR_FIRMWARE_BYTES : AWB_FIRMWARE_BYTES;
    bool overlay = machine->boot.firmware_supplied && !machine->boot.firmware_locked &&
                   address >= PC_COUNT - firmware_size;
    if (window && !overlay) {
        ++banks[window].reads;
        banks[window].last_read = address;
    }
    return awb_read_real(machine, address);
}

void awb_write(awb_machine *machine, uint32_t address, uint8_t value)
{
    address &= PC_COUNT - 1;
    unsigned window = address >> 16;
    if (window) {
        ++banks[window].writes;
        banks[window].last_write = address;
    }
    awb_write_real(machine, address, value);
}

unsigned awb_cpu_take_pending(awb_machine *machine)
{
    unsigned pending = machine->ports[0xb2] & machine->ports[0xb4];
    bool hardware = pending && (machine->cpu.flags & FLAG_IF) && !machine->cpu.irq_inhibit;
    unsigned clocks = awb_cpu_take_pending_real(machine);
    if (clocks) {
        took_interrupt = true;
        unsigned source = SINGLE_STEP;
        unsigned vector = 1;
        if (hardware) {
            source = 7;
            while ((pending & (1u << source)) == 0) --source;
            vector = machine->ports[0xb0] | source;
        }
        ++interrupts[source];
        ++total.interrupts;
        record(machine, "irq", source, vector);
    }
    return clocks;
}

unsigned awb_cpu_step(awb_machine *machine)
{
    bool was_halted = machine->cpu.halted;
    step_pc = ((uint32_t)machine->cpu.cs * 16 + machine->cpu.ip) & (PC_COUNT - 1);
    took_interrupt = false;
    unsigned clocks = awb_cpu_step_real(machine);
    if (!took_interrupt && !was_halted) {
        ++total.steps;
        ++pcs[step_pc];
        record(machine, "step", 0, 0);
        if (machine->cpu.halted) {
            ++total.halts;
            record(machine, "hlt", 0, 0);
        }
    }
    final_halted = machine->cpu.halted;
    final_if = (machine->cpu.flags & FLAG_IF) != 0;
    final_lcd = machine->ports[0x14];
    final_irq_enable = machine->ports[0xb2];
    final_irq_pending = machine->ports[0xb4];
    return clocks;
}

void trace_frame(void)
{
    printf("trace frame steps=%" PRIu64 " in=%" PRIu64 " out=%" PRIu64
           " irq=%" PRIu64 " hlt=%" PRIu64 " halted=%d if=%d lcd=%02x"
           " irq_enable=%02x irq_pending=%02x\n",
           total.steps - previous.steps, total.reads - previous.reads,
           total.writes - previous.writes, total.interrupts - previous.interrupts,
           total.halts - previous.halts, final_halted, final_if, final_lcd,
           final_irq_enable, final_irq_pending);
    previous = total;
}

static void report_ports(const port_stat *stats, const char *kind)
{
    for (unsigned port = 0; port < 256; ++port) {
        const port_stat *stat = &stats[port];
        if (stat->count)
            printf("trace %s port=%02x count=%" PRIu64 " first=%02x@%" PRIu64
                   " last=%02x@%" PRIu64 "\n", kind, port, stat->count,
                   stat->first_value, stat->first_clock, stat->last_value, stat->last_clock);
    }
}

static void report_pcs(void)
{
    unsigned top[TOP_PC_COUNT] = {0};
    unsigned distinct = 0;
    for (unsigned pc = 0; pc < PC_COUNT; ++pc) {
        if (!pcs[pc]) continue;
        ++distinct;
        for (unsigned i = 0; i < TOP_PC_COUNT; ++i) {
            if (i < distinct - 1 && pcs[pc] <= pcs[top[i]]) continue;
            for (unsigned j = TOP_PC_COUNT - 1; j > i; --j) top[j] = top[j - 1];
            top[i] = pc;
            break;
        }
    }
    printf("trace distinct_pc=%u\n", distinct);
    for (unsigned i = 0; i < TOP_PC_COUNT && i < distinct; ++i)
        printf("trace pc=%05x count=%" PRIu64 "\n", top[i], pcs[top[i]]);
}

void trace_report(void)
{
    printf("trace total steps=%" PRIu64 " in=%" PRIu64 " out=%" PRIu64
           " irq=%" PRIu64 " hlt=%" PRIu64 "\n",
           total.steps, total.reads, total.writes, total.interrupts, total.halts);
    report_pcs();
    report_ports(reads, "in");
    report_ports(writes, "out");
    for (unsigned i = 1; i < 16; ++i) {
        const bank_stat *bank = &banks[i];
        if (bank->reads || bank->writes)
            printf("trace bank window=%x reads=%" PRIu64 " writes=%" PRIu64
                   " last_read=%05" PRIx32 " last_write=%05" PRIx32 "\n",
                   i, bank->reads, bank->writes, bank->last_read, bank->last_write);
    }
    for (unsigned i = 0; i <= SINGLE_STEP; ++i)
        if (interrupts[i])
            printf("trace irq source=%u count=%" PRIu64 "\n", i, interrupts[i]);
    uint64_t first = event_count > EVENT_COUNT ? event_count - EVENT_COUNT : 0;
    for (uint64_t i = first; i < event_count; ++i) {
        const event *e = &events[i % EVENT_COUNT];
        printf("trace event clock=%" PRIu64 " pc=%05" PRIx32 " %s arg=%02x value=%02x\n",
               e->clock, e->pc, e->kind, e->arg, e->value);
    }
}
