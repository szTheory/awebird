#include <awebird/machine.h>

#include "diagnostic-oracle.h"

#include <string.h>

static void read_rom(const char *name, uint8_t *rom)
{
    FILE *file = fopen(name, "rb");
    CHECK(file);
    CHECK(fread(rom, 1, AWB_ROM_BYTES, file) == AWB_ROM_BYTES);
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);
}

static void check_load_errors(awb_machine *m, const uint8_t *rom)
{
    uint8_t *bad = malloc(AWB_ROM_BYTES);
    CHECK(bad);
    CHECK(awb_load_diagnostic(m, rom, 15) == AWB_TRUNCATED_FOOTER);
    CHECK(awb_load_diagnostic(m, rom, AWB_ROM_BYTES - 1) == AWB_INVALID_ROM_SIZE);
    const struct { unsigned field; awb_status status; } cases[] = {
        {0, AWB_INVALID_FOOTER}, {7, AWB_UNSUPPORTED_HARDWARE},
        {10, AWB_INVALID_ROM_SIZE}, {11, AWB_UNSUPPORTED_SAVE},
        {13, AWB_UNSUPPORTED_MAPPER}, {14, AWB_INVALID_FOOTER},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        memcpy(bad, rom, AWB_ROM_BYTES);
        size_t byte = AWB_ROM_BYTES - 16 + cases[i].field;
        uint8_t changed = (uint8_t)(rom[byte] ^ 1);
        bad[byte] = changed;
        CHECK(awb_load_diagnostic(m, bad, AWB_ROM_BYTES) == cases[i].status);
        CHECK(bad[byte] == changed);
        bad[byte] ^= 1;
        CHECK(memcmp(rom, bad, AWB_ROM_BYTES) == 0);
    }
    free(bad);
}

static void run_case(const char *path, bool portrait)
{
    uint8_t *rom = malloc(AWB_ROM_BYTES), *input = malloc(AWB_ROM_BYTES);
    CHECK(rom && input);
    read_rom(path, rom);
    memcpy(input, rom, AWB_ROM_BYTES);
    awb_machine *machine = awb_create(NULL), *replay = awb_create(NULL);
    CHECK(machine && replay);
    const awb_frame *a, *b;
    CHECK(awb_run_frame(machine, 0, &a) == AWB_NOT_LOADED);
    CHECK(awb_load_diagnostic(machine, input, AWB_ROM_BYTES) == AWB_OK);
    CHECK(awb_is_portrait(machine) == portrait);
    CHECK(memcmp(rom, input, AWB_ROM_BYTES) == 0);
    CHECK(awb_load_diagnostic(replay, input, AWB_ROM_BYTES) == AWB_OK);
    memset(input, 0, AWB_ROM_BYTES);
    free(input);

    const uint32_t buttons[] = {0, AWB_X1, AWB_Y2, AWB_X1 | AWB_Y2, 0};
    for (unsigned i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i) {
        awb_status status = awb_run_frame(machine, buttons[i], &a);
        awb_execution execution = awb_get_execution(machine);
        if (status != AWB_OK) {
            fprintf(stderr, "%s: %s at clock %llu, address %05x, opcode %02x\n",
                    path, awb_status_string(status), (unsigned long long)execution.clocks,
                    (unsigned)execution.instruction_address, execution.opcode);
            exit(1);
        }
        CHECK(execution.clocks == (uint64_t)(i + 1) * 256 * 159);
        check_picture(a->pixels, AWB_WIDTH, i, buttons[i]);
        check_tone(a->audio);
        CHECK(awb_run_frame(replay, buttons[i], &b) == AWB_OK);
        CHECK(memcmp(a, b, sizeof(*a)) == 0);
        if (i == 0) check_load_errors(machine, rom);
    }
    CHECK(awb_is_portrait(machine) == portrait);
    printf("%s: IRQ lines 32 and 144, bank crossing, independent X/Y, sprite and tone\n", path);
    awb_destroy(replay);
    awb_destroy(machine);
    free(rom);
}

int main(int argc, char **argv)
{
    CHECK(argc == 3);
    run_case(argv[1], false);
    run_case(argv[2], true);
    return 0;
}
