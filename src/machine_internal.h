#ifndef AWEBIRD_MACHINE_INTERNAL_H
#define AWEBIRD_MACHINE_INTERNAL_H

#include <awebird/machine.h>

enum { MONO_RAM_BYTES = 0x4000, COLOR_RAM_BYTES = 0x10000, LINE_CLOCKS = 256, FRAME_LINES = 159 };
enum { RESET_ADDRESS = 0xffff0, FIRMWARE_LOCKOUT = 1, COLOR_MODEL = 2, COLOR_MODE = 0x80 };
enum { EEPROM_WORDS = 64 };
enum { IRQ_LINE_MATCH = 0x10, IRQ_VBLANK = 0x40, IRQ_HBLANK_TIMER = 0x80 };
enum {
    TIMER_CONTROL = 0xa2, HBLANK_RELOAD_LO = 0xa4, HBLANK_RELOAD_HI = 0xa5,
    HBLANK_COUNTER_LO = 0xa8, HBLANK_COUNTER_HI = 0xa9,
    HBLANK_COUNTDOWN = 1, HBLANK_REPEAT = 2
};

enum { AX, CX, DX, BX, SP, BP, SI, DI };

typedef struct {
    unsigned position, clocks;
} awb_wave;

typedef struct {
    uint16_t r[8];
    uint16_t cs, ds, es, ss, ip, flags;
    bool halted;
    bool irq_inhibit;
    bool trap_pending, trap_inhibit;
} awb_cpu;

struct awb_machine {
    awb_allocator allocator;
    uint8_t rom[AWB_ROM_BYTES];
    uint8_t *large_rom;
    size_t rom_mask;
    uint8_t firmware[AWB_COLOR_FIRMWARE_BYTES];
    uint8_t sram[AWB_SRAM_MAX_BYTES];
    size_t sram_bytes;
    uint64_t sram_generation;
    uint64_t uart_tx_start;
    unsigned uart_tx_clocks;
    uint16_t eeprom[EEPROM_WORDS];
    uint16_t eeprom_read;
    bool eeprom_write_enable, eeprom_protected, eeprom_read_done, has_sram;
    uint8_t ram[COLOR_RAM_BYTES];
    uint8_t ports[256];
    uint8_t sprite_table[512];
    unsigned sprite_first, sprite_count;
    awb_cpu cpu;
    awb_frame frame;
    uint32_t color_pixels[AWB_WIDTH * AWB_HEIGHT];
    awb_execution execution;
    awb_boot boot;
    uint32_t buttons;
    unsigned line, dot, cycles_left, audio_index;
    unsigned dma_word_clocks;
    awb_wave waves[4];
    uint16_t noise_lfsr;
    bool loaded, portrait, faulted, sphinx, headphones_connected;
};

static inline bool awb_color_mode(const awb_machine *m)
{
    return m->sphinx && (m->ports[0x60] & COLOR_MODE);
}

uint8_t awb_read(const awb_machine *machine, uint32_t address);
void awb_write(awb_machine *machine, uint32_t address, uint8_t value);
uint8_t awb_in(const awb_machine *machine, uint8_t port);
void awb_out(awb_machine *machine, uint8_t port, uint8_t value);
bool awb_tick_dma(awb_machine *machine);
/* Returns CPU clocks for a step, or zero at an unsupported instruction. */
unsigned awb_cpu_step(awb_machine *machine);
void awb_latch_sprites(awb_machine *machine);
void awb_render_line(awb_machine *machine);
void awb_tick_audio(awb_machine *machine);

#endif
