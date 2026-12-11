#include <awebird/machine.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static bool read_exact(const char *name, void *buffer, size_t size)
{
    FILE *file = fopen(name, "rb");
    if (!file) {
        perror(name);
        return false;
    }
    bool valid = fread(buffer, 1, size, file) == size && fgetc(file) == EOF && !ferror(file);
    if (fclose(file) != 0) valid = false;
    if (!valid) fprintf(stderr, "%s must contain exactly %zu bytes\n", name, size);
    return valid;
}

static bool run(awb_machine *machine, const char *cart_path, const char *firmware_path, bool write)
{
    uint8_t *cart = malloc(AWB_ROM_BYTES);
    uint8_t firmware[AWB_FIRMWARE_BYTES], sram[AWB_SRAM_BYTES];
    if (!cart) {
        fputs("Unable to allocate cartridge buffer\n", stderr);
        return false;
    }
    bool read = read_exact(cart_path, cart, AWB_ROM_BYTES) &&
                read_exact(firmware_path, firmware, AWB_FIRMWARE_BYTES);
    awb_status status = read ? awb_load_with_firmware(machine, cart, AWB_ROM_BYTES,
                                                     firmware, sizeof(firmware))
                             : AWB_INVALID_ARGUMENT;
    free(cart);
    if (!read) return false;
    if (status != AWB_OK || awb_sram_size(machine) != sizeof(sram)) {
        fprintf(stderr, "SRAM cartridge load failed: %s\n",
                awb_status_string(status == AWB_OK ? AWB_UNSUPPORTED_SAVE : status));
        return false;
    }

    size_t received = fread(sram, 1, sizeof(sram), stdin);
    if ((received && received != sizeof(sram)) || fgetc(stdin) != EOF || ferror(stdin) ||
        (received && awb_import_sram(machine, sram, received) != AWB_OK)) {
        fputs("Initial SRAM must be absent or exactly 8192 bytes\n", stderr);
        return false;
    }
    const awb_frame *frame = NULL;
    for (unsigned i = 0; i < 4; ++i) {
        status = awb_run_frame(machine, write && i == 3 ? AWB_A : 0, &frame);
        if (status != AWB_OK) {
            awb_execution execution = awb_get_execution(machine);
            fprintf(stderr, "%s at clock %llu, address %05x, opcode %02x\n",
                    awb_status_string(status), (unsigned long long)execution.clocks,
                    (unsigned)execution.instruction_address, execution.opcode);
            return false;
        }
    }
    awb_boot boot = awb_get_boot(machine);
    if (!boot.firmware_locked || !boot.cartridge_entered || boot.entry_clock <= boot.lockout_clock) {
        fputs("Firmware did not lock out and hand off to the cartridge within four frames\n", stderr);
        return false;
    }
    /* The cart renders its SRAM byte and its independent EEPROM marker. */
    if (frame->pixels[40 * AWB_WIDTH + 80] != 170 ||
        (frame->pixels[40 * AWB_WIDTH + 73] != 170 &&
         frame->pixels[40 * AWB_WIDTH + 73] != 255)) {
        fputs("Guest progress or console EEPROM marker did not render\n", stderr);
        return false;
    }
    fputs(frame->pixels[40 * AWB_WIDTH + 73] == 170 ? "Guest progress: saved\n" :
                                                    "Guest progress: empty\n", stderr);
    return awb_copy_sram(machine, sram, sizeof(sram)) == AWB_OK &&
        fwrite(sram, 1, sizeof(sram), stdout) == sizeof(sram) && fflush(stdout) == 0;
}

int main(int argc, char **argv)
{
    if (argc != 4 || (strcmp(argv[3], "read") && strcmp(argv[3], "write"))) {
        fputs("Usage: awebird-sram-session CART FIRMWARE read|write\n", stderr);
        return 2;
    }
#ifdef _WIN32
    if (_setmode(_fileno(stdin), _O_BINARY) < 0 || _setmode(_fileno(stdout), _O_BINARY) < 0)
        return 1;
#endif
    awb_machine *machine = awb_create(NULL);
    if (!machine) {
        fputs("Unable to allocate machine\n", stderr);
        return 1;
    }
    bool success = run(machine, argv[1], argv[2], strcmp(argv[3], "write") == 0);
    awb_destroy(machine);
    return success ? 0 : 1;
}
