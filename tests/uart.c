#include "machine_internal.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "UART: %s\n", #condition); \
        exit(1); \
    } \
} while (0)

static void generated_poll(awb_machine *machine, const char *path)
{
    static uint8_t rom[AWB_ROM_BYTES];
    FILE *file = fopen(path, "rb");
    CHECK(file);
    CHECK(fread(rom, 1, sizeof(rom), file) == sizeof(rom));
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);
    CHECK(awb_load_diagnostic(machine, rom, sizeof(rom)) == AWB_OK);
    const awb_frame *frame;
    CHECK(awb_run_frame(machine, 0, &frame) == AWB_OK);
    CHECK(awb_read(machine, 0x0500) == 0x34 && awb_read(machine, 0x0501) == 0x12);
    CHECK(machine->cpu.halted);
    CHECK(awb_load_diagnostic(machine, rom, sizeof(rom)) == AWB_OK);
    CHECK(awb_in(machine, 0xb3) == 0);
}

static void check_transmit(awb_machine *machine, uint8_t control, unsigned clocks)
{
    uint8_t status = control & 0xc0;
    awb_out(machine, 0xb3, control);
    CHECK(awb_in(machine, 0xb3) == (status | 4));
    awb_out(machine, 0xb1, 0x12);
    CHECK(awb_in(machine, 0xb3) == status);
    ++machine->execution.clocks;
    awb_out(machine, 0xb1, 0x34); /* Full transmitter keeps its existing deadline. */
    machine->execution.clocks += clocks - 2;
    CHECK(awb_in(machine, 0xb3) == status);
    ++machine->execution.clocks;
    CHECK(awb_in(machine, 0xb3) == (status | 4));
    CHECK(awb_in(machine, 0xb1) == 0); /* No receive data with the link disconnected. */
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    awb_machine *machine = awb_create(NULL);
    CHECK(machine);
    generated_poll(machine, argv[1]);
    check_transmit(machine, 0xbf, 3200);
    check_transmit(machine, 0xc0, 800);
    awb_out(machine, 0xb1, 0x56);
    awb_out(machine, 0xb3, 0x40);
    CHECK(awb_in(machine, 0xb3) == 0);
    awb_out(machine, 0xb1, 0x78);
    awb_out(machine, 0xb3, 0x80);
    CHECK(awb_in(machine, 0xb3) == 0x84);
    awb_destroy(machine);
    return 0;
}
