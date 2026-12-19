#include <awebird/machine.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

static void read_exact(const char *path, uint8_t *bytes, size_t size)
{
    FILE *file = fopen(path, "rb");
    CHECK(file);
    CHECK(fread(bytes, 1, size, file) == size);
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);
}

/* The mutant must fail on the marker, not on the load, so each mismatch names
 * the offset and the expected value. */
static void check_marker(const uint8_t *sram, size_t offset, uint8_t expected)
{
    if (sram[offset] != expected) {
        fprintf(stderr, "type2 marker offset 0x%04zx: expected 0x%02x, got 0x%02x\n",
                offset, expected, sram[offset]);
        exit(1);
    }
}

static void run_type2(const char *firmware_path, const char *cart_path)
{
    uint8_t firmware[AWB_FIRMWARE_BYTES];
    uint8_t *cart = malloc(AWB_ROM_BYTES);
    CHECK(cart);
    read_exact(firmware_path, firmware, sizeof(firmware));
    read_exact(cart_path, cart, AWB_ROM_BYTES);

    awb_machine *machine = awb_create(NULL);
    CHECK(machine);
    CHECK(awb_load_with_firmware(machine, cart, AWB_ROM_BYTES, firmware, sizeof(firmware)) == AWB_OK);
    CHECK(awb_sram_size(machine) == 32768);

    const awb_frame *frame = NULL;
    for (unsigned i = 0; i < 4; ++i) CHECK(awb_run_frame(machine, 0, &frame) == AWB_OK);
    CHECK(frame != NULL);

    uint8_t sram[32768];
    CHECK(awb_copy_sram(machine, sram, sizeof(sram)) == AWB_OK);
    check_marker(sram, 0x0006, 0x55);
    check_marker(sram, 0x1006, 0x22);
    check_marker(sram, 0x2006, 0x33);
    check_marker(sram, 0x7006, 0x44);
    /* The guest reads each marker back through awb_read and parks the low byte
     * at 0x0010-0x0013, so the 32 KiB read mask is gated here too. */
    check_marker(sram, 0x0010, 0x55);
    check_marker(sram, 0x0011, 0x22);
    check_marker(sram, 0x0012, 0x33);
    check_marker(sram, 0x0013, 0x44);
    CHECK(awb_sram_generation(machine) > 0);
    awb_destroy(machine);
    free(cart);
}

static void import_type2(const char *firmware_path, const char *cart_path)
{
    uint8_t firmware[AWB_FIRMWARE_BYTES];
    uint8_t *cart = malloc(AWB_ROM_BYTES);
    CHECK(cart);
    read_exact(firmware_path, firmware, sizeof(firmware));
    read_exact(cart_path, cart, AWB_ROM_BYTES);

    awb_machine *machine = awb_create(NULL);
    CHECK(machine);
    CHECK(awb_load_with_firmware(machine, cart, AWB_ROM_BYTES, firmware, sizeof(firmware)) == AWB_OK);
    CHECK(awb_sram_size(machine) == 32768);

    uint8_t image[32768] = {0};
    image[0x1006] = 0x5A;
    image[0x7FFF] = 0xA5;
    CHECK(awb_import_sram(machine, image, sizeof(image)) == AWB_OK);
    uint8_t restored[32768];
    CHECK(awb_copy_sram(machine, restored, sizeof(restored)) == AWB_OK);
    CHECK(restored[0x1006] == 0x5A);
    CHECK(restored[0x7FFF] == 0xA5);
    awb_destroy(machine);
    free(cart);
}

static void expect_extent(const char *firmware_path, const char *cart_path, size_t extent)
{
    uint8_t firmware[AWB_FIRMWARE_BYTES];
    uint8_t *cart = malloc(AWB_ROM_BYTES);
    CHECK(cart);
    read_exact(firmware_path, firmware, sizeof(firmware));
    read_exact(cart_path, cart, AWB_ROM_BYTES);

    awb_machine *machine = awb_create(NULL);
    CHECK(machine);
    CHECK(awb_load_with_firmware(machine, cart, AWB_ROM_BYTES, firmware, sizeof(firmware)) == AWB_OK);
    CHECK(awb_sram_size(machine) == extent);
    awb_destroy(machine);
    free(cart);
}

int main(int argc, char **argv)
{
    CHECK(argc == 5);
    run_type2(argv[1], argv[2]);
    import_type2(argv[1], argv[2]);
    expect_extent(argv[1], argv[3], 0);      /* Type 0: no save. */
    expect_extent(argv[1], argv[4], 8192);   /* Type 1: authored 8 KiB. */
    puts("type2 SRAM: 32 KiB extent, distinct offsets, mirror and import");
    return 0;
}
