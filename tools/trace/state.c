/* Exact comparison for the generated 128 KiB test fixture on this host. */
#include "machine_internal.h"

#include <stdio.h>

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

    /* The generated fixture uses the inline ROM. Skip the allocator pointers. */
    const size_t start = offsetof(awb_machine, rom);
    const size_t length = sizeof(*machine) - start;
    bool written = status == AWB_OK && !machine->large_rom &&
                   fwrite((const unsigned char *)machine + start, 1, length, stdout) == length;
    awb_destroy(machine);
    return !written || fflush(stdout) == EOF;
}
