"""Instruction emitter and cartridge layout for authored WonderSwan fixtures."""

import struct

ROM_SIZE = 128 * 1024
PROGRAM_SEGMENT = 0xF000
PROGRAM_OFFSET = 0x0100


class Program:
    def __init__(self):
        self.code = bytearray()

    @property
    def offset(self):
        return PROGRAM_OFFSET + len(self.code)

    def emit(self, *values):
        self.code.extend(values)

    def word(self, opcode, value):
        self.emit(opcode, value & 0xFF, value >> 8)

    def ax(self, value):
        self.word(0xB8, value)

    def ds(self, value):
        self.ax(value)
        self.emit(0x8E, 0xD8)  # mov ds, ax

    def store(self, address, value):
        self.ax(value)
        self.word(0xA3, address)

    def out(self, port, value):
        self.emit(0xB0, value, 0xE6, port)  # mov al, value; out port, al

    def capture_port(self, port, address, mask=None):
        self.emit(0xE4, port)  # in al, port
        if mask is not None:
            self.emit(0x24, mask)  # and al, mask
        self.word(0xA2, address)


def tile(index, row=0):
    return 0x2000 + index * 16 + row * 2


def cartridge(p, identity, *, portrait=False, sram=False, bank_boundary=0, color=False,
              save_type=None):
    rom = bytearray(ROM_SIZE)
    rom[0xFFFF] = bank_boundary
    rom[0x10000:0x10008] = identity
    start = 0x10000 + PROGRAM_OFFSET
    rom[start:start + len(p.code)] = p.code
    # Far jump, selected hardware, 128 KiB, selected save type, 16-bit ROM, Bandai 2001.
    struct.pack_into("<BHH", rom, ROM_SIZE - 16, 0xEA, PROGRAM_OFFSET, PROGRAM_SEGMENT)
    rom[-9] = int(color)
    # save_type overrides the authored sram flag only when supplied, so every
    # existing caller emits byte-identical cartridges.
    rom[-5] = int(sram) if save_type is None else save_type
    rom[-4] = 4 | portrait
    struct.pack_into("<H", rom, ROM_SIZE - 2, sum(rom[:-2]) & 0xFFFF)
    return rom
