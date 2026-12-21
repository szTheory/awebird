#ifndef AWEBIRD_MACHINE_H
#define AWEBIRD_MACHINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AWB_WIDTH 224u
#define AWB_HEIGHT 144u
#define AWB_CLOCK_HZ 3072000u
#define AWB_FRAME_CLOCKS 40704u
#define AWB_AUDIO_HZ 48000u
#define AWB_AUDIO_FRAMES 636u
#define AWB_AUDIO_CHANNELS 2u
#define AWB_ROM_BYTES 131072u
#define AWB_MAX_ROM_BYTES (16u * 1024u * 1024u)
#define AWB_FIRMWARE_BYTES 4096u
#define AWB_COLOR_FIRMWARE_BYTES 8192u
#define AWB_SRAM_BYTES 8192u
#define AWB_SRAM_MAX_BYTES 32768u

/* Each direction group has its own four physical positions, 1 through 4. */
enum awb_button {
    AWB_Y1 = 1u << 0, AWB_Y2 = 1u << 1, AWB_Y3 = 1u << 2, AWB_Y4 = 1u << 3,
    AWB_X1 = 1u << 4, AWB_X2 = 1u << 5, AWB_X3 = 1u << 6, AWB_X4 = 1u << 7,
    AWB_START = 1u << 9, AWB_A = 1u << 10, AWB_B = 1u << 11
};
#define AWB_BUTTON_MASK UINT32_C(0xeff)

typedef enum {
    AWB_OK, AWB_INVALID_ARGUMENT, AWB_TRUNCATED_FOOTER, AWB_INVALID_ROM_SIZE,
    AWB_INVALID_FOOTER, AWB_UNSUPPORTED_HARDWARE, AWB_UNSUPPORTED_MAPPER,
    AWB_UNSUPPORTED_SAVE, AWB_UNSUPPORTED_CARTRIDGE, AWB_NOT_LOADED,
    AWB_UNSUPPORTED_OPCODE, AWB_MISSING_FIRMWARE, AWB_INVALID_FIRMWARE, AWB_INVALID_SRAM_SIZE,
    AWB_RESOURCE_EXHAUSTED
} awb_status;

typedef struct awb_machine awb_machine;
/* The optional allocator pair owns all storage for one machine. */
typedef struct {
    void *(*allocate)(void *context, size_t bytes);
    void (*deallocate)(void *context, void *allocation);
    void *context;
} awb_allocator;

typedef struct {
    /* Grayscale raster for the original model. For SPHINX use awb_color_pixels. */
    uint8_t pixels[AWB_HEIGHT * AWB_WIDTH];
    int16_t audio[AWB_AUDIO_FRAMES * AWB_AUDIO_CHANNELS];
} awb_frame;

typedef struct {
    uint64_t clocks;
    uint32_t instruction_address;
    uint8_t opcode;
} awb_execution;

typedef struct {
    bool firmware_supplied;
    bool firmware_locked;
    bool cartridge_entered;
    uint64_t lockout_clock;
    uint64_t entry_clock;
} awb_boot;

awb_machine *awb_create(const awb_allocator *allocator);
void awb_destroy(awb_machine *machine);
/* The diagnostic starts at the cartridge entry. Successful load copies the ROM.
 * A failed load leaves the current machine intact. */
awb_status awb_load_diagnostic(awb_machine *machine, const void *rom, size_t size);
/* Start an original-model cartridge through supplied 4 KiB firmware. The
 * loader accepts standard Bandai 2001 power-of-two ROMs through 16 MiB, with
 * no save, 8 KiB authored SRAM or 32 KiB type-2 SRAM. A successful load owns
 * both byte spans. */
awb_status awb_load_with_firmware(awb_machine *machine, const void *rom, size_t rom_size,
                                 const void *firmware, size_t firmware_size);
/* Select the SPHINX model and boot a standard cartridge through 8 KiB firmware. */
awb_status awb_load_color_with_firmware(awb_machine *machine, const void *rom, size_t rom_size,
                                       const void *firmware, size_t firmware_size);
/* The cold-boot route accepts the authored battery-backed cartridge and the
 * 32 KiB type-2 cartridge. The declared extent is 0, 8192 or 32768 bytes, at
 * most AWB_SRAM_MAX_BYTES. The host must validate the backing file identity
 * before importing its bytes. */
size_t awb_sram_size(const awb_machine *machine);
/* Counts guest writes that changed an SRAM byte since the last successful load. */
uint64_t awb_sram_generation(const awb_machine *machine);
awb_status awb_import_sram(awb_machine *machine, const void *bytes, size_t size);
awb_status awb_copy_sram(const awb_machine *machine, void *bytes, size_t size);
awb_boot awb_get_boot(const awb_machine *machine);
bool awb_is_portrait(const awb_machine *machine);
/* Set the virtual accessory state visible to the guest, including during boot.
 * It persists across cartridge loads. The guest controls audio routing. */
void awb_set_headphones_connected(awb_machine *machine, bool connected);
/* Output remains owned by the machine until the next load, run or destroy. */
awb_status awb_run_frame(awb_machine *machine, uint32_t buttons, const awb_frame **frame);
/* SPHINX video is XRGB8888 in guest raster order. The original model returns NULL.
 * Read after a successful frame. Ownership is the same as for awb_run_frame. */
const uint32_t *awb_color_pixels(const awb_machine *machine);
awb_execution awb_get_execution(const awb_machine *machine);
const char *awb_status_string(awb_status status);

#endif
