#include "machine_internal.h"

enum {
    DMA_SRC = 0x40, DMA_SRC_BANK = 0x42, DMA_DST = 0x44, DMA_LEN = 0x46, DMA_CTRL = 0x48,
    DMA_ACTIVE = 0x80, DMA_DECREMENT = 0x40, DMA_SETUP_CLOCKS = 5, DMA_WORD_CLOCKS = 2,
    UART_DATA = 0xb1, UART_STATUS = 0xb3, UART_ENABLED = 0x80, UART_FAST = 0x40,
    UART_TX_READY = 0x04, UART_FRAME_BITS = 10
};

static bool uart_tx_busy(const awb_machine *m)
{
    return m->execution.clocks - m->uart_tx_start < m->uart_tx_clocks;
}

/* Segment 1 is masked by the cartridge's declared extent. The planted mutant
 * pins the mask to the authored 8 KiB geometry; the loader and awb_sram_size
 * stay untouched, so the mutant still admits type 2 and reports 32768. */
static size_t sram_mask(const awb_machine *m)
{
#ifdef AWB_TEST_SRAM_MASK_8K
    (void)m;
    return AWB_SRAM_BYTES - 1;
#else
    return m->sram_bytes - 1;
#endif
}

static unsigned port_word(const awb_machine *m, unsigned port)
{
    return m->ports[port] | ((unsigned)m->ports[port + 1] << 8);
}

static void set_port_word(awb_machine *m, unsigned port, unsigned value)
{
    m->ports[port] = (uint8_t)value;
    m->ports[port + 1] = (uint8_t)(value >> 8);
}

static uint32_t dma_source(const awb_machine *m)
{
    return port_word(m, DMA_SRC) | ((uint32_t)m->ports[DMA_SRC_BANK] << 16);
}

static bool dma_source_valid(const awb_machine *m, uint32_t address)
{
    return address < 0x10000u || (address >= 0x20000u && (m->ports[0xa0] & 0x0c) == 4);
}

bool awb_tick_dma(awb_machine *m)
{
    if (!(m->ports[DMA_CTRL] & DMA_ACTIVE)) return false;
    if (--m->dma_word_clocks) return true;

    uint32_t source = dma_source(m);
    unsigned destination = port_word(m, DMA_DST);
    unsigned remaining = port_word(m, DMA_LEN) - 2;
    uint8_t low = awb_read(m, source);
    uint8_t high = awb_read(m, source + 1);
    awb_write(m, destination, low);
    awb_write(m, destination + 1, high);

    unsigned step = (m->ports[DMA_CTRL] & DMA_DECREMENT) ? 0u - 2u : 2u;
    source = (source + step) & 0xfffffu;
    set_port_word(m, DMA_SRC, source & 0xffffu);
    m->ports[DMA_SRC_BANK] = (uint8_t)(source >> 16);
    set_port_word(m, DMA_DST, destination + step);
    set_port_word(m, DMA_LEN, remaining);
    if (remaining && dma_source_valid(m, source))
        m->dma_word_clocks = DMA_WORD_CLOCKS;
    else
        m->ports[DMA_CTRL] &= (uint8_t)~DMA_ACTIVE;
    return true;
}

uint8_t awb_read(const awb_machine *m, uint32_t address)
{
    address &= 0xfffff;
    uint32_t firmware_base = 0x100000u - (m->sphinx ? AWB_COLOR_FIRMWARE_BYTES : AWB_FIRMWARE_BYTES);
    if (address >= firmware_base && m->boot.firmware_supplied && !m->boot.firmware_locked)
        return m->firmware[address - firmware_base];
    unsigned segment = address >> 16;
    const uint8_t *rom = m->large_rom ? m->large_rom : m->rom;
    switch (segment) {
    case 0: return address < MONO_RAM_BYTES || awb_color_mode(m) ? m->ram[address] : 0xff;
    case 1: return m->has_sram ? m->sram[address & sram_mask(m)] : 0xff;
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
    if (address < MONO_RAM_BYTES || (address < COLOR_RAM_BYTES && awb_color_mode(m)))
        m->ram[address] = value;
    if ((address >> 16) == 1 && m->has_sram) {
        uint8_t *byte = &m->sram[address & sram_mask(m)];
        if (*byte != value) {
            *byte = value;
            ++m->sram_generation;
        }
    }
}

uint8_t awb_in(const awb_machine *m, uint8_t port)
{
    if (port >= DMA_SRC && port <= DMA_CTRL && (port == 0x43 || !awb_color_mode(m)))
        return 0xff;
    if ((port == 0x60 || port == 0x62) && !m->sphinx) return 0xff;
    if (port == 0x02) return (uint8_t)m->line;
    if (port == UART_DATA) return 0; /* The link is disconnected. */
    if (port == UART_STATUS) {
        uint8_t control = m->ports[UART_STATUS];
        if (!(control & UART_ENABLED)) return 0;
#ifdef AWB_TEST_UART_NOT_READY
        return control;
#else
        return (uint8_t)(control | (uart_tx_busy(m) ? 0 : UART_TX_READY));
#endif
    }
    if (port == 0x91) return (uint8_t)(m->ports[port] | (m->headphones_connected ? 0x80 : 0));
    if (port == 0x92) return (uint8_t)m->noise_lfsr;
    if (port == 0x93) return (uint8_t)(m->noise_lfsr >> 8);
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
    if (port >= DMA_SRC && port <= DMA_CTRL && !awb_color_mode(m)) return;
    switch (port) {
    case 0x02: case 0xb4: return;
    case DMA_SRC: case DMA_DST: case DMA_LEN: value &= 0xfe; break;
    case DMA_SRC_BANK: value &= 0x0f; break;
    case 0x43: return;
    case DMA_CTRL:
        value &= DMA_ACTIVE | DMA_DECREMENT;
        if (!port_word(m, DMA_LEN) || !dma_source_valid(m, dma_source(m)))
            value &= (uint8_t)~DMA_ACTIVE;
        if (value & DMA_ACTIVE) m->dma_word_clocks = DMA_SETUP_CLOCKS + DMA_WORD_CLOCKS;
        break;
    case 0x60: if (!m->sphinx) return; break;
    case 0x62: if (!m->sphinx) return; value &= 1; break;
    case 0x8e:
        if (value & 8) m->noise_lfsr = 0;
        value &= 0x17;
        break;
    case 0x91: value &= 0x0f; break;
    case 0x92: case 0x93: return;
    case HBLANK_RELOAD_LO:
    case HBLANK_RELOAD_HI:
        m->ports[port] = value;
        m->ports[HBLANK_COUNTER_LO] = m->ports[HBLANK_RELOAD_LO];
        m->ports[HBLANK_COUNTER_HI] = m->ports[HBLANK_RELOAD_HI];
        return;
    case HBLANK_COUNTER_LO: case HBLANK_COUNTER_HI: return;
    case 0xa0:
        if (m->boot.firmware_supplied && !m->boot.firmware_locked && (value & FIRMWARE_LOCKOUT)) {
            m->boot.firmware_locked = true;
            m->boot.lockout_clock = m->execution.clocks;
        }
        value = (uint8_t)((m->ports[port] & 0x83) | (value & 0x0d));
        break;
    case 0xb0: value &= 0xf8; break;
    case UART_DATA:
        if ((m->ports[UART_STATUS] & UART_ENABLED) && !uart_tx_busy(m)) {
            unsigned baud = (m->ports[UART_STATUS] & UART_FAST) ? 38400u : 9600u;
            m->uart_tx_start = m->execution.clocks;
            m->uart_tx_clocks = AWB_CLOCK_HZ / baud * UART_FRAME_BITS;
        }
        return;
    case UART_STATUS:
        value &= UART_ENABLED | UART_FAST;
        if (!(value & UART_ENABLED)) m->uart_tx_clocks = 0;
        break;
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
