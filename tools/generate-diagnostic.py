"""Generate two original WonderSwan diagnostic carts using V30MZ machine code."""

import argparse
import struct
from pathlib import Path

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


def make_rom(portrait, sram=False):
    p = Program()
    p.emit(0xFA)  # cli
    p.ds(0)
    p.emit(0x8E, 0xD0)  # mov ss, ax
    p.word(0xBC, 0x3F00)  # mov sp, 0x3f00

    p.store(0x0400, 0x1234)
    p.ds(0x0040)
    p.word(0xA1, 0)  # mov ax, [0], alias of 0000:0400
    p.emit(0x50)
    p.ds(0)
    p.emit(0x58)
    p.word(0xA3, tile(4))

    p.out(0xC2, 0xFE)
    p.out(0xC3, 0xFF)
    p.ds(0x2FFF)
    p.word(0xA1, 0x000F)  # Word spans physical 2FFFF and 30000.
    p.emit(0x50)
    p.ds(0)
    p.emit(0x58)
    p.word(0xA3, tile(2))

    p.out(0xC2, 0xFF)
    p.ds(0x2000)
    p.word(0xA0, 0)
    p.emit(0x50)
    p.ds(0)
    p.emit(0x58)
    p.word(0xA2, tile(3))

    for port, value in {
        0x00: 5, 0x03: 32, 0x04: 8, 0x05: 0, 0x06: 1, 0x07: 1, 0x14: 1,
        0x1C: 0x50, 0x1D: 0xFC, 0x20: 0x10, 0x21: 0x32, 0x38: 0x20, 0x39: 0x31,
        0x80: 0x80, 0x81: 7, 0x88: 0xC5, 0x8F: 0x50,
    }.items():
        p.out(port, value)
    for index in range(1, 10):
        p.store(0x0800 + 5 * 64 + (index - 1) * 2, index)
    p.store(tile(1), 0x2080)
    p.store(tile(1, 1), 0x0040)
    p.store(tile(10), 0x0840)
    p.store(0x1000, 10 | (4 << 9))  # Sprite palette 12, tile 10.
    p.store(0x1002, (29 << 8) | 17)

    for offset in range(0, 16, 2):
        p.store(0x1400 + offset, 0x0000 if offset < 8 else 0xFFFF)
    if sram:
        p.store(0x0800 + 5 * 64 + 9 * 2, 11)
        p.store(0x0800 + 5 * 64 + 10 * 2, 12)
        # Write and read an independent console EEPROM word at byte offset 6.
        p.ax(0x0130)
        p.emit(0xE7, 0xBC)
        p.out(0xBE, 0x40)
        p.ax(0x0080)
        p.emit(0xE7, 0xBA)
        p.ax(0x0143)
        p.emit(0xE7, 0xBC)
        p.out(0xBE, 0x20)
        p.ax(0x0183)
        p.emit(0xE7, 0xBC)
        p.out(0xBE, 0x10)
        p.emit(0xE5, 0xBA)
        p.word(0xA2, tile(12))
    p.out(0x91, 8)
    p.out(0x90, 1)

    handlers = {}
    for vector in (0x24, 0x26):
        # Patch the offset word in mov ax, imm16 once the handlers are placed.
        handlers[vector] = len(p.code) + 1
        p.store(vector * 4, 0)
        p.store(vector * 4 + 2, PROGRAM_SEGMENT)
    p.out(0xB0, 0x20)
    p.out(0xB2, 0x50)
    p.emit(0xFB, 0xF4, 0xEB, 0xFD)  # sti; idle: hlt; jmp idle

    struct.pack_into("<H", p.code, handlers[0x24], p.offset)
    p.emit(0x50)
    p.capture_port(0x02, tile(7))  # Record the scanline seen by the guest ISR.
    p.out(0xB5, 0x20)
    p.capture_port(0xB5, tile(5), 0x0F)
    p.out(0xB5, 0x10)
    p.capture_port(0xB5, tile(6), 0x0F)
    if sram:
        p.out(0xB5, 0x40)
        p.emit(0xE4, 0xB5, 0xA8, 0x04)  # A pressed?
        skip_write = len(p.code) + 1
        p.emit(0x74, 0)
        p.ds(0x1000)
        p.store(6, 0x005A)
        p.emit(0xB0, 0xA5)
        p.word(0xA2, 0x1FFF)
        p.code[skip_write] = len(p.code) - (skip_write + 1)
        p.ds(0x1000)
        p.word(0xA0, 0x2006)  # Read through the 8 KiB SRAM mirror.
        p.emit(0x50)
        p.ds(0)
        p.emit(0x58)
        p.word(0xA2, tile(11))
    p.out(0xB6, 0x10)
    p.emit(0x58, 0xCF)

    struct.pack_into("<H", p.code, handlers[0x26], p.offset)
    p.emit(0x50)
    p.capture_port(0x02, tile(8))
    p.word(0xA0, tile(7))
    p.word(0xA2, tile(9))  # Preserve what the earlier line-match ISR wrote.
    p.out(0xB6, 0x40)
    p.emit(0x58, 0xCF)

    rom = bytearray(ROM_SIZE)
    rom[0xFFFF] = 0x81
    rom[0x10000:0x10008] = b"AWBSRAM1" if sram else b"AWBDIAG1"
    start = 0x10000 + PROGRAM_OFFSET
    rom[start:start + len(p.code)] = p.code
    # Far jump, original hardware, 128 KiB, selected save type, 16-bit ROM, Bandai 2001.
    struct.pack_into("<BHH", rom, ROM_SIZE - 16, 0xEA, PROGRAM_OFFSET, PROGRAM_SEGMENT)
    rom[-5] = int(sram)
    rom[-4] = 4 | portrait
    struct.pack_into("<H", rom, ROM_SIZE - 2, sum(rom[:-2]) & 0xFFFF)
    return rom


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    parser.add_argument("--portrait", action="store_true")
    parser.add_argument("--sram", action="store_true")
    args = parser.parse_args()
    args.output.write_bytes(make_rom(args.portrait, args.sram))
