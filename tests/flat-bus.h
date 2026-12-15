#ifndef AWEBIRD_FLAT_BUS_H
#define AWEBIRD_FLAT_BUS_H

/* A flat 1 MiB bus that stands in for src/bus.c in CPU tests. It defines the
 * four functions src/cpu.c calls and records every write and port access. */

#include "machine_internal.h"

#include <stddef.h>

enum { FLAT_BYTES = 0x100000, FLAT_LOG_ENTRIES = 4096 };

typedef struct {
    uint8_t write, port, value;
} flat_port_access;

/* Neither of these is logged. */
void flat_poke(uint32_t address, uint8_t value);
uint8_t flat_peek(uint32_t address);

/* Empties both logs and clears the overflow flag. Memory is left alone. */
void flat_log_reset(void);
/* True once either log was asked to hold more than FLAT_LOG_ENTRIES. */
bool flat_log_overflowed(void);
size_t flat_write_count(void);
uint32_t flat_write_address(size_t index);
size_t flat_port_count(void);
flat_port_access flat_port_at(size_t index);

#endif
