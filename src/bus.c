#include "machine_internal.h"

uint8_t awb_read(const awb_machine *m, uint32_t address)
{
    address &= 0xfffff;
    if (address >= FIRMWARE_BASE && m->boot.firmware_supplied && !m->boot.firmware_locked)
        return m->firmware[address - FIRMWARE_BASE];
    unsigned segment = address >> 16;
    const uint8_t *rom = m->large_rom ? m->large_rom : m->rom;
    switch (segment) {
    case 0: return address < sizeof(m->ram) ? m->ram[address] : 0xff;
    case 1: return m->has_sram ? m->sram[address & (AWB_SRAM_BYTES - 1)] : 0xff;
    case 2: case 3:
        return rom[(((uint32_t)m->ports[0xc2 + segment - 2] << 16) |
                    (address & 0xffff)) & m->rom_mask];
    default:
        return rom[(address | ((uint32_t)m->ports[0xc0] << 20)) & m->rom_mask];
    }
}

void awb_write(awb_machine *m, uint32_t address, uint8_t value)
{
    address &= 0xfffff;
    if (address < sizeof(m->ram)) m->ram[address] = value;
    if ((address >> 16) == 1 && m->has_sram)
        m->sram[address & (AWB_SRAM_BYTES - 1)] = value;
}

uint8_t awb_in(const awb_machine *m, uint8_t port)
{
    if (port == 0x02) return (uint8_t)m->line;
    if (port == 0xb5) {
        uint8_t select = m->ports[port];
        unsigned rows = 0;
        if (select & 0x10) rows |= m->buttons & 0x0f;
        if (select & 0x20) rows |= (m->buttons >> 4) & 0x0f;
        if (select & 0x40) rows |= (m->buttons >> 8) & 0x0e;
        return (uint8_t)(select | rows);
    }
    if (port == 0xba) return (uint8_t)m->eeprom_read;
    if (port == 0xbb) return (uint8_t)(m->eeprom_read >> 8);
    if (port == 0xbe) return (uint8_t)(2 | (m->eeprom_read_done ? 1 : 0) |
                                      (m->eeprom_protected ? 0x80 : 0));
    if (port == 0xbf) return 0;
    return m->ports[port];
}

/* The monochrome chip has a six-bit word address. Model completion
 * synchronously for the qualified fixture. */
static void eeprom_control(awb_machine *m, uint8_t control)
{
    unsigned command = m->ports[0xbc] | ((unsigned)m->ports[0xbd] << 8);
    unsigned address = command & 63u;
    unsigned opcode = command >> 6;
    switch (control & 0xf0) {
    case 0x80: m->eeprom_protected = true; break;
    case 0x10:
        if (opcode == 6) {
            m->eeprom_read = m->eeprom[address];
            m->eeprom_read_done = true;
        }
        break;
    case 0x20:
        if (opcode == 5 && m->eeprom_write_enable && (!m->eeprom_protected || address < 48))
            m->eeprom[address] = (uint16_t)(m->ports[0xba] | (m->ports[0xbb] << 8));
        break;
    case 0x40:
        if (opcode == 4 && address < 16) m->eeprom_write_enable = false;
        if (opcode == 4 && address >= 48) m->eeprom_write_enable = true;
        break;
    default: break;
    }
}

void awb_out(awb_machine *m, uint8_t port, uint8_t value)
{
    switch (port) {
    case 0x02: case 0xb4: return;
    case 0xa0:
        if (m->boot.firmware_supplied && !m->boot.firmware_locked && (value & FIRMWARE_LOCKOUT)) {
            m->boot.firmware_locked = true;
            m->boot.lockout_clock = m->execution.clocks;
        }
        value = (uint8_t)((m->ports[port] & 0x81) | (value & 0x0d));
        break;
    case 0xb0: value &= 0xf8; break;
    case 0xb5: value &= 0x70; break;
    case 0xb6:
        m->ports[0xb4] &= (uint8_t)~value;
        return;
    case 0xbe: eeprom_control(m, value); return;
    case 0xbf: return;
    case 0xc0: value &= 0x0f; break;
    default: break;
    }
    m->ports[port] = value;
}
