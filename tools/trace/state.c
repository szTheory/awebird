/* Exact comparison for the generated 128 KiB test fixture on this host. */
#include "machine_internal.h"

#include <stdio.h>
#include <string.h>

int main(void)
{
    static uint8_t rom[AWB_ROM_BYTES];
    if (fread(rom, 1, sizeof(rom), stdin) != sizeof(rom) || fgetc(stdin) != EOF) return 1;
    awb_machine *machine = awb_create(NULL);
    if (!machine) return 1;

    awb_status status = awb_load_diagnostic(machine, rom, sizeof(rom));
    for (unsigned i = 0; i < 4 && status == AWB_OK; ++i) {
        const awb_frame *frame;
        status = awb_run_frame(machine, 0, &frame);
    }

    unsigned char state[sizeof(*machine)];
    memcpy(state, machine, sizeof(state));
    memset(state + offsetof(awb_machine, allocator), 0, sizeof(machine->allocator));
    memset(state + offsetof(awb_machine, large_rom), 0, sizeof(machine->large_rom));
    awb_destroy(machine);
    return status != AWB_OK || fwrite(state, 1, sizeof(state), stdout) != sizeof(state);
}
