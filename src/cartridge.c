#include "machine_internal.h"

#include <string.h>

awb_status awb_load_diagnostic(awb_machine *m, const void *data, size_t size)
{
    if (!m || !data) return AWB_INVALID_ARGUMENT;
    if (size < 16) return AWB_TRUNCATED_FOOTER;
    const uint8_t *rom = data;
    const uint8_t *footer = rom + size - 16;
    if (size != AWB_ROM_BYTES || footer[10] != 0) return AWB_INVALID_ROM_SIZE;
    if (footer[7] != 0) return AWB_UNSUPPORTED_HARDWARE;
    if (footer[13] != 0) return AWB_UNSUPPORTED_MAPPER;
    if (footer[11] != 0) return AWB_UNSUPPORTED_SAVE;
    if ((footer[12] & 0xf8) != 0 || footer[0] != 0xea) return AWB_INVALID_FOOTER;
    uint16_t sum = 0;
    for (size_t i = 0; i < size - 2; ++i) sum = (uint16_t)(sum + rom[i]);
    if (sum != (uint16_t)(footer[14] | (footer[15] << 8))) return AWB_INVALID_FOOTER;
    /* Reserved diagnostic profile. General cartridges require the cold-boot route. */
    if (memcmp(rom + 0x10000, "AWBDIAG1", 8) != 0) return AWB_UNSUPPORTED_CARTRIDGE;

    awb_allocator allocator = m->allocator;
    memset(m, 0, sizeof(*m));
    m->allocator = allocator;
    memcpy(m->rom, rom, size);
    m->loaded = true;
    m->portrait = (footer[12] & 1) != 0;
    m->cpu.cs = 0xffff;
    m->cpu.flags = 2;
    m->ports[0xa0] = 0x85;
    m->ports[0xc0] = 0x0f;
    m->ports[0xc2] = 0xff;
    m->ports[0xc3] = 0xff;
    return AWB_OK;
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

    awb_status status = awb_load_diagnostic(m, rom, rom_size);
    if (status != AWB_OK) return status;
    memcpy(m->firmware, bytes, firmware_size);
    m->boot.firmware_supplied = true;
    m->ports[0xa0] &= (uint8_t)~FIRMWARE_LOCKOUT;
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
    case AWB_UNSUPPORTED_SAVE: return "diagnostic profile requires a cartridge without save media";
    case AWB_UNSUPPORTED_CARTRIDGE: return "diagnostic profile requires an authored AweBird cartridge";
    case AWB_NOT_LOADED: return "load a diagnostic cartridge before running";
    case AWB_MISSING_FIRMWARE: return "supply an authorized original WonderSwan firmware image";
    case AWB_INVALID_FIRMWARE: return "original WonderSwan firmware must be a nonblank 4 KiB image";
    case AWB_UNSUPPORTED_OPCODE: return "unsupported V30MZ instruction";
    }
    return "unknown machine status";
}
