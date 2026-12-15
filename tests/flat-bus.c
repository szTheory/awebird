#include "flat-bus.h"

static uint8_t memory[FLAT_BYTES];
static uint32_t writes[FLAT_LOG_ENTRIES];
static flat_port_access ports[FLAT_LOG_ENTRIES];
static size_t write_count, port_count;
static bool overflowed;

static uint32_t wrap(uint32_t address)
{
    return address & 0xfffff;
}

/* Both logs append through here, so neither can fill up silently. */
static bool reserve(size_t *count, size_t *slot)
{
    if (*count >= FLAT_LOG_ENTRIES) {
        overflowed = true;
        return false;
    }
    *slot = (*count)++;
    return true;
}

static void log_port(uint8_t write, uint8_t port, uint8_t value)
{
    size_t slot;
    if (reserve(&port_count, &slot)) ports[slot] = (flat_port_access){write, port, value};
}

uint8_t awb_read(const awb_machine *machine, uint32_t address)
{
    (void)machine;
    return memory[wrap(address)];
}

void awb_write(awb_machine *machine, uint32_t address, uint8_t value)
{
    (void)machine;
    address = wrap(address);
    memory[address] = value;
    size_t slot;
    if (reserve(&write_count, &slot)) writes[slot] = address;
}

uint8_t awb_in(const awb_machine *machine, uint8_t port)
{
    (void)machine;
    log_port(0, port, 0xff);
    return 0xff;
}

void awb_out(awb_machine *machine, uint8_t port, uint8_t value)
{
    (void)machine;
    log_port(1, port, value);
}

void flat_poke(uint32_t address, uint8_t value)
{
    memory[wrap(address)] = value;
}

uint8_t flat_peek(uint32_t address)
{
    return memory[wrap(address)];
}

void flat_log_reset(void)
{
    write_count = port_count = 0;
    overflowed = false;
}

bool flat_log_overflowed(void)
{
    return overflowed;
}

size_t flat_write_count(void)
{
    return write_count;
}

uint32_t flat_write_address(size_t index)
{
    return writes[index];
}

size_t flat_port_count(void)
{
    return port_count;
}

flat_port_access flat_port_at(size_t index)
{
    return ports[index];
}
