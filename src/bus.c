#include "machine_internal.h"

uint8_t awb_read(const awb_machine *m, uint32_t address)
{
    address &= 0xfffff;
    if (address >= FIRMWARE_BASE && m->boot.firmware_supplied && !m->boot.firmware_locked)
        return m->firmware[address - FIRMWARE_BASE];
    unsigned segment = address >> 16;
    switch (segment) {
    case 0: return address < sizeof(m->ram) ? m->ram[address] : 0xff;
    case 1: return 0xff;
    case 2: case 3:
        return m->rom[((unsigned)(m->ports[0xc2 + segment - 2] & 1) << 16) |
                      (address & 0xffff)];
    default:
        return m->rom[(address | ((uint32_t)m->ports[0xc0] << 20)) & (AWB_ROM_BYTES - 1)];
    }
}

void awb_write(awb_machine *m, uint32_t address, uint8_t value)
{
    address &= 0xfffff;
    if (address < sizeof(m->ram)) m->ram[address] = value;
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
    return m->ports[port];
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
    case 0xc0: value &= 0x0f; break;
    default: break;
    }
    m->ports[port] = value;
}
