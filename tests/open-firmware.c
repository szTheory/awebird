#include <awebird/machine.h>

#include "diagnostic-oracle.h"

static void read_exact(const char *path, uint8_t *bytes, size_t size)
{
    FILE *file = fopen(path, "rb");
    CHECK(file);
    CHECK(fread(bytes, 1, size, file) == size);
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);
}

int main(int argc, char **argv)
{
    CHECK(argc == 3);
    uint8_t boot[AWB_FIRMWARE_BYTES];
    uint8_t *cart = malloc(AWB_ROM_BYTES);
    CHECK(cart);
    read_exact(argv[1], boot, sizeof(boot));
    read_exact(argv[2], cart, AWB_ROM_BYTES);
    awb_machine *machine = awb_create(NULL);
    CHECK(machine);
    CHECK(awb_load_with_firmware(machine, cart, AWB_ROM_BYTES, boot, sizeof(boot)) == AWB_OK);
    CHECK(awb_get_boot(machine).firmware_supplied && !awb_get_boot(machine).firmware_locked);
    const awb_frame *frame = NULL;
    for (unsigned i = 0; i < 4; ++i) {
        awb_status status = awb_run_frame(machine, AWB_Y2, &frame);
        if (status != AWB_OK) {
            awb_execution action = awb_get_execution(machine);
            fprintf(stderr, "%s at clock %llu, address %05x, opcode %02x\n",
                    awb_status_string(status), (unsigned long long)action.clocks,
                    (unsigned)action.instruction_address, action.opcode);
            return 1;
        }
    }
    awb_boot handoff = awb_get_boot(machine);
    CHECK(handoff.firmware_locked && handoff.cartridge_entered);
    CHECK(handoff.lockout_clock > 0 && handoff.entry_clock > handoff.lockout_clock);
    check_picture(frame->pixels, AWB_WIDTH, 3, AWB_Y2);
    check_tone(frame->audio);
    printf("Firmware locked at clock %llu, cartridge entered at clock %llu\n",
           (unsigned long long)handoff.lockout_clock, (unsigned long long)handoff.entry_clock);
    awb_destroy(machine);
    free(cart);
    return 0;
}
