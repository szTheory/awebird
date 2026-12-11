#include "machine_internal.h"

#include <string.h>

static awb_status load_cart(awb_machine *m, const void *data, size_t size, bool firmware)
{
    if (!m || !data) return AWB_INVALID_ARGUMENT;
    if (size < 16) return AWB_TRUNCATED_FOOTER;
    const uint8_t *rom = data;
    const uint8_t *footer = rom + size - 16;
    if (size != AWB_ROM_BYTES || footer[10] != 0) return AWB_INVALID_ROM_SIZE;
    if (footer[7] != 0) return AWB_UNSUPPORTED_HARDWARE;
    if (footer[13] != 0) return AWB_UNSUPPORTED_MAPPER;
    bool has_sram = footer[11] == 1;
    if (footer[11] && !(firmware && has_sram)) return AWB_UNSUPPORTED_SAVE;
    if ((footer[12] & 0xf8) != 0 || footer[0] != 0xea || (footer[5] & 15u)) return AWB_INVALID_FOOTER;
    uint16_t sum = 0;
    for (size_t i = 0; i < size - 2; ++i) sum = (uint16_t)(sum + rom[i]);
    if (sum != (uint16_t)(footer[14] | (footer[15] << 8))) return AWB_INVALID_FOOTER;
    const char *signature = has_sram ? "AWBSRAM1" : "AWBDIAG1";
    if (memcmp(rom + 0x10000, signature, 8) != 0) return AWB_UNSUPPORTED_CARTRIDGE;

    awb_allocator allocator = m->allocator;
    uint16_t console[EEPROM_WORDS];
    memcpy(console, m->eeprom, sizeof(console));
    memset(m, 0, sizeof(*m));
    memcpy(m->eeprom, console, sizeof(console));
    m->allocator = allocator;
    memcpy(m->rom, rom, size);
    m->loaded = true;
    m->has_sram = has_sram;
    m->portrait = (footer[12] & 1) != 0;
    m->cpu.cs = 0xffff;
    m->cpu.flags = 2;
    m->ports[0xa0] = 0x85;
    m->ports[0xc0] = 0x0f;
    m->ports[0xc2] = 0xff;
    m->ports[0xc3] = 0xff;
    return AWB_OK;
}

awb_status awb_load_diagnostic(awb_machine *m, const void *rom, size_t size)
{
    return load_cart(m, rom, size, false);
}

awb_status awb_load_with_firmware(awb_machine *m, const void *rom, size_t rom_size,
                                 const void *firmware, size_t firmware_size)
{
    if (!m) return AWB_INVALID_ARGUMENT;
    if (!firmware || !firmware_size) return AWB_MISSING_FIRMWARE;
    if (firmware_size != AWB_FIRMWARE_BYTES) return AWB_INVALID_FIRMWARE;
    const uint8_t *bytes = firmware;
    bool all_zero = true, all_ones = true;
    for (size_t i = 0; i < firmware_size; ++i) {
        all_zero &= bytes[i] == 0;
        all_ones &= bytes[i] == 0xff;
    }
    if (all_zero || all_ones) return AWB_INVALID_FIRMWARE;

    awb_status status = load_cart(m, rom, rom_size, true);
    if (status != AWB_OK) return status;
    memcpy(m->firmware, bytes, firmware_size);
    m->boot.firmware_supplied = true;
    m->ports[0xa0] &= (uint8_t)~FIRMWARE_LOCKOUT;
    return AWB_OK;
}

size_t awb_sram_size(const awb_machine *m)
{
    return m && m->has_sram ? AWB_SRAM_BYTES : 0;
}

awb_status awb_import_sram(awb_machine *m, const void *bytes, size_t size)
{
    if (!m || !bytes || m->execution.clocks || m->faulted) return AWB_INVALID_ARGUMENT;
    if (!m->has_sram) return AWB_UNSUPPORTED_SAVE;
    if (size != AWB_SRAM_BYTES) return AWB_INVALID_SRAM_SIZE;
    memcpy(m->sram, bytes, size);
    return AWB_OK;
}

awb_status awb_copy_sram(const awb_machine *m, void *bytes, size_t size)
{
    if (!m || !bytes) return AWB_INVALID_ARGUMENT;
    if (!m->has_sram) return AWB_UNSUPPORTED_SAVE;
    if (size != AWB_SRAM_BYTES) return AWB_INVALID_SRAM_SIZE;
    memcpy(bytes, m->sram, size);
    return AWB_OK;
}

const char *awb_status_string(awb_status status)
{
    switch (status) {
    case AWB_OK: return "success";
    case AWB_INVALID_ARGUMENT: return "invalid argument";
    case AWB_TRUNCATED_FOOTER: return "cartridge footer needs sixteen bytes";
    case AWB_INVALID_ROM_SIZE: return "diagnostic profile requires the 128 KiB ROM size code and extent";
    case AWB_INVALID_FOOTER: return "invalid cartridge footer flags, entry opcode or checksum";
    case AWB_UNSUPPORTED_HARDWARE: return "diagnostic profile requires original monochrome hardware";
    case AWB_UNSUPPORTED_MAPPER: return "diagnostic profile requires the standard Bandai 2001 mapper";
    case AWB_UNSUPPORTED_SAVE: return "unsupported cartridge save type for the selected boot route";
    case AWB_UNSUPPORTED_CARTRIDGE: return "diagnostic profile requires an authored AweBird cartridge";
    case AWB_NOT_LOADED: return "load a diagnostic cartridge before running";
    case AWB_MISSING_FIRMWARE: return "supply an authorized original WonderSwan firmware image";
    case AWB_INVALID_FIRMWARE: return "original WonderSwan firmware must be a nonblank 4 KiB image";
    case AWB_INVALID_SRAM_SIZE: return "Bandai 2001 cartridge SRAM requires exactly 8192 bytes";
    case AWB_UNSUPPORTED_OPCODE: return "unsupported V30MZ instruction";
    }
    return "unknown machine status";
}
