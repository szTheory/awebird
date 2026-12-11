#include <awebird/machine.h>

#include "diagnostic-oracle.h"

#include <string.h>

static void put_word(uint8_t *image, size_t *cursor, uint16_t word)
{
    image[(*cursor)++] = (uint8_t)word;
    image[(*cursor)++] = (uint8_t)(word >> 8);
}

static void make_firmware(uint8_t *image)
{
    /* FF00:0020 begins by setting DS to zero, then copies a handoff stub to
       RAM at 0000:0410. The stub locks out the firmware, tries to reopen
       it, and far jumps to the same address the CPU fetched at reset. */
    static const uint8_t setup[] = {0xB8, 0, 0, 0x8E, 0xD8};
    static const uint8_t stub[] = {
        0xB0, 0x05, 0xE6, 0xA0,        /* mov al, 5; out 0xa0, al */
        0xB0, 0x04, 0xE6, 0xA0,        /* mov al, 4; out 0xa0, al */
        0xEA, 0, 0, 0xFF, 0xFF, 0x90,  /* jmp FFFF:0000; nop */
    };
    size_t offset = 0x20;
    memcpy(image + offset, setup, sizeof(setup));
    offset += sizeof(setup);
    for (unsigned i = 0; i < sizeof(stub); i += 2) {
        image[offset++] = 0xB8;  /* mov ax, word */
        put_word(image, &offset, (uint16_t)(stub[i] | (stub[i + 1] << 8)));
        image[offset++] = 0xA3;  /* mov [0410 + i], ax */
        put_word(image, &offset, (uint16_t)(0x0410 + i));
    }
    static const uint8_t ram_entry[] = {0xEA, 0x10, 0x04, 0, 0};
    memcpy(image + offset, ram_entry, sizeof(ram_entry));
    static const uint8_t reset[] = {0xEA, 0x20, 0, 0, 0xFF};
    memcpy(image + 0xFF0, reset, sizeof(reset));
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    uint8_t *rom = malloc(AWB_ROM_BYTES);
    CHECK(rom);
    FILE *file = fopen(argv[1], "rb");
    CHECK(file);
    CHECK(fread(rom, 1, AWB_ROM_BYTES, file) == AWB_ROM_BYTES);
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);

    awb_machine *machine = awb_create(NULL);
    CHECK(machine);
    uint8_t firmware[AWB_FIRMWARE_BYTES] = {0};
    CHECK(awb_load_with_firmware(machine, rom, AWB_ROM_BYTES, NULL, 0) == AWB_MISSING_FIRMWARE);
    CHECK(awb_load_with_firmware(machine, rom, AWB_ROM_BYTES, firmware,
                                 sizeof(firmware)) == AWB_INVALID_FIRMWARE);
    make_firmware(firmware);
    CHECK(awb_load_with_firmware(machine, rom, AWB_ROM_BYTES, firmware,
                                 sizeof(firmware) - 1) == AWB_INVALID_FIRMWARE);
    CHECK(awb_load_with_firmware(machine, rom, AWB_ROM_BYTES, firmware,
                                 sizeof(firmware)) == AWB_OK);
    CHECK(awb_get_boot(machine).firmware_supplied);
    CHECK(!awb_get_boot(machine).firmware_locked && !awb_get_boot(machine).cartridge_entered);
    memset(firmware, 0xcc, sizeof(firmware));
    const awb_frame *frame;
    CHECK(awb_run_frame(machine, AWB_X1, &frame) == AWB_OK);
    awb_boot boot = awb_get_boot(machine);
    CHECK(boot.firmware_locked && boot.cartridge_entered);
    CHECK(boot.lockout_clock > 0 && boot.entry_clock > boot.lockout_clock);
    check_picture(frame->pixels, AWB_WIDTH, 0, AWB_X1);
    check_tone(frame->audio);
    CHECK(awb_load_with_firmware(machine, rom, AWB_ROM_BYTES, firmware,
                                 sizeof(firmware) - 1) == AWB_INVALID_FIRMWARE);
    CHECK(awb_get_boot(machine).entry_clock == boot.entry_clock);
    CHECK(awb_run_frame(machine, AWB_Y2, &frame) == AWB_OK);
    check_picture(frame->pixels, AWB_WIDTH, 1, AWB_Y2);
    check_tone(frame->audio);
    awb_destroy(machine);
    free(rom);
    return 0;
}
