#include "machine_internal.h"

#include <string.h>

static bool valid_rom_extent(size_t size, uint8_t code, bool cold_boot)
{
    if (!cold_boot) return size == AWB_ROM_BYTES && code == 0;
    static const unsigned bank_counts[] = {2, 4, 8, 16, 32, 0, 64, 0, 128, 256};
    return code < sizeof(bank_counts) / sizeof(bank_counts[0]) && bank_counts[code] != 0 &&
           size == ((size_t)bank_counts[code] << 16);
}

/* footer[11] is the WSdev save type/size byte. Only the authored 8 KiB
 * geometry and the documented 32 KiB type-2 geometry are admitted. */
static size_t save_extent(uint8_t save)
{
    switch (save) {
    case 0: return 0;
    case 1: return AWB_SRAM_BYTES; /* authored profile; documented divergence */
    case 2: return AWB_SRAM_MAX_BYTES; /* WSdev $02 and beetle-wswan */
    default: return 0;             /* refused below */
    }
}

static awb_status load_cart(awb_machine *m, const void *data, size_t size, bool firmware, bool sphinx)
{
    if (!m || !data) return AWB_INVALID_ARGUMENT;
    if (size < 16) return AWB_TRUNCATED_FOOTER;
    if (size > AWB_MAX_ROM_BYTES) return AWB_INVALID_ROM_SIZE;
    const uint8_t *rom = data;
    const uint8_t *footer = rom + size - 16;
    if (!valid_rom_extent(size, footer[10], firmware)) return AWB_INVALID_ROM_SIZE;
    if (footer[7] > (sphinx ? 1 : 0)) return AWB_UNSUPPORTED_HARDWARE;
    if (footer[13] != 0) return AWB_UNSUPPORTED_MAPPER;
    size_t extent = save_extent(footer[11]);
    if (footer[11] && !(firmware && extent)) return AWB_UNSUPPORTED_SAVE;
    if ((footer[12] & 0xf2) != 0 || footer[0] != 0xea || (footer[5] & 15u)) return AWB_INVALID_FOOTER;
    uint16_t sum = 0;
    for (size_t i = 0; i < size - 2; ++i) sum = (uint16_t)(sum + rom[i]);
    if (sum != (uint16_t)(footer[14] | (footer[15] << 8))) return AWB_INVALID_FOOTER;
    if (!firmware && memcmp(rom + 0x10000, "AWBDIAG1", 8) != 0)
        return AWB_UNSUPPORTED_CARTRIDGE;

    awb_allocator allocator = m->allocator;
    uint8_t *large_rom = NULL;
    if (size > sizeof(m->rom)) {
        large_rom = allocator.allocate(allocator.context, size);
        if (!large_rom) return AWB_RESOURCE_EXHAUSTED;
        memcpy(large_rom, rom, size);
    }
    if (m->large_rom) allocator.deallocate(allocator.context, m->large_rom);
    bool headphones_connected = m->headphones_connected;
    uint16_t console[EEPROM_WORDS];
    memcpy(console, m->eeprom, sizeof(console));
    memset(m, 0, sizeof(*m));
    memcpy(m->eeprom, console, sizeof(console));
    m->headphones_connected = headphones_connected;
    m->allocator = allocator;
    m->large_rom = large_rom;
    m->rom_mask = size - 1;
    if (!large_rom) memcpy(m->rom, rom, size);
    m->loaded = true;
    m->sphinx = sphinx;
    m->sram_bytes = extent;
    m->has_sram = extent != 0;
    m->portrait = (footer[12] & 1) != 0;
    m->cpu.cs = 0xffff;
    m->cpu.flags = 2;
    m->ports[0xa0] = (uint8_t)(0x81 | (sphinx ? COLOR_MODEL : 0) | (footer[12] & 0x0c));
    m->ports[0xc0] = 0x0f;
    m->ports[0xc2] = 0xff;
    m->ports[0xc3] = 0xff;
    return AWB_OK;
}

awb_status awb_load_diagnostic(awb_machine *m, const void *rom, size_t size)
{
    return load_cart(m, rom, size, false, false);
}

static awb_status load_with_firmware(awb_machine *m, const void *rom, size_t rom_size,
                                     const void *firmware, size_t firmware_size, bool sphinx)
{
    if (!m) return AWB_INVALID_ARGUMENT;
    if (!firmware || !firmware_size) return AWB_MISSING_FIRMWARE;
    size_t expected = sphinx ? AWB_COLOR_FIRMWARE_BYTES : AWB_FIRMWARE_BYTES;
    if (firmware_size != expected) return AWB_INVALID_FIRMWARE;
    const uint8_t *bytes = firmware;
    bool all_zero = true, all_ones = true;
    for (size_t i = 0; i < firmware_size; ++i) {
        all_zero &= bytes[i] == 0;
        all_ones &= bytes[i] == 0xff;
    }
    if (all_zero || all_ones) return AWB_INVALID_FIRMWARE;

    awb_status status = load_cart(m, rom, rom_size, true, sphinx);
    if (status != AWB_OK) return status;
    memcpy(m->firmware, bytes, firmware_size);
    m->boot.firmware_supplied = true;
    m->ports[0xa0] &= (uint8_t)~FIRMWARE_LOCKOUT;
    return AWB_OK;
}

awb_status awb_load_with_firmware(awb_machine *m, const void *rom, size_t rom_size,
                                 const void *firmware, size_t firmware_size)
{
    return load_with_firmware(m, rom, rom_size, firmware, firmware_size, false);
}

awb_status awb_load_color_with_firmware(awb_machine *m, const void *rom, size_t rom_size,
                                       const void *firmware, size_t firmware_size)
{
    return load_with_firmware(m, rom, rom_size, firmware, firmware_size, true);
}

size_t awb_sram_size(const awb_machine *m)
{
    return m ? m->sram_bytes : 0;
}

uint64_t awb_sram_generation(const awb_machine *m)
{
    return m ? m->sram_generation : 0;
}

awb_status awb_import_sram(awb_machine *m, const void *bytes, size_t size)
{
    if (!m || !bytes || m->execution.clocks || m->faulted) return AWB_INVALID_ARGUMENT;
    if (!m->has_sram) return AWB_UNSUPPORTED_SAVE;
    if (size != m->sram_bytes) return AWB_INVALID_SRAM_SIZE;
    memcpy(m->sram, bytes, size);
    return AWB_OK;
}

awb_status awb_copy_sram(const awb_machine *m, void *bytes, size_t size)
{
    if (!m || !bytes) return AWB_INVALID_ARGUMENT;
    if (!m->has_sram) return AWB_UNSUPPORTED_SAVE;
    if (size != m->sram_bytes) return AWB_INVALID_SRAM_SIZE;
    memcpy(bytes, m->sram, size);
    return AWB_OK;
}

const char *awb_status_string(awb_status status)
{
    switch (status) {
    case AWB_OK: return "success";
    case AWB_INVALID_ARGUMENT: return "invalid argument";
    case AWB_TRUNCATED_FOOTER: return "cartridge footer needs sixteen bytes";
    case AWB_INVALID_ROM_SIZE: return "unsupported ROM extent or cartridge size code for the selected boot route";
    case AWB_INVALID_FOOTER: return "invalid cartridge footer flags, entry opcode or checksum";
    case AWB_UNSUPPORTED_HARDWARE: return "cartridge requires a different hardware profile";
    case AWB_UNSUPPORTED_MAPPER: return "diagnostic profile requires the standard Bandai 2001 mapper";
    case AWB_UNSUPPORTED_SAVE: return "unsupported cartridge save type for the selected boot route";
    case AWB_UNSUPPORTED_CARTRIDGE: return "diagnostic profile requires an authored AweBird cartridge";
    case AWB_NOT_LOADED: return "load a diagnostic cartridge before running";
    case AWB_MISSING_FIRMWARE: return "supply an authorized firmware image for the selected model";
    case AWB_INVALID_FIRMWARE: return "firmware must be a nonblank image of the selected model's size";
    case AWB_INVALID_SRAM_SIZE: return "cartridge SRAM extent does not match the declared save type";
    case AWB_RESOURCE_EXHAUSTED: return "could not allocate cartridge ROM storage";
    case AWB_UNSUPPORTED_OPCODE: return "unsupported V30MZ instruction";
    }
    return "unknown machine status";
}
