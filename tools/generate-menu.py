"""Generate an Apache-2.0 original monochrome WonderSwan menu cartridge."""

import argparse
from pathlib import Path
import struct

from wonderswan_rom import PROGRAM_SEGMENT, Program, cartridge, tile

# Original 5x7 glyphs, stored as five low bits per row.
GLYPHS = {
    "A": (14, 17, 17, 31, 17, 17, 17),
    "B": (30, 17, 17, 30, 17, 17, 30),
    "D": (30, 17, 17, 17, 17, 17, 30),
    "E": (31, 16, 16, 30, 16, 16, 31),
    "I": (31, 4, 4, 4, 4, 4, 31),
    "P": (30, 17, 17, 30, 16, 16, 16),
    "R": (30, 17, 17, 30, 20, 18, 17),
    "S": (15, 16, 16, 14, 1, 1, 30),
    "W": (17, 17, 17, 21, 21, 27, 17),
    "Y": (17, 17, 10, 4, 4, 4, 4),
}
GLYPH_TILES = {letter: index for index, letter in enumerate(GLYPHS, 1)}
MENU_MAP, READY_MAP = 0x0800, 0x1000
WIDTH = 28  # Visible columns in an otherwise 32-column map.


def write_line(p, screen, row, text, attributes):
    left = (WIDTH - len(text)) // 2
    for column, letter in enumerate(text, left):
        if letter != " ":
            p.store(screen + row * 64 + column * 2, attributes | GLYPH_TILES[letter])


def make_rom():
    p = Program()
    p.emit(0xFA)  # cli
    p.ds(0)
    p.emit(0x8E, 0xC0, 0x8E, 0xD0)  # mov es, ax; mov ss, ax
    p.word(0xBC, 0x3F00)  # mov sp, 0x3f00
    p.out(0x00, 0)
    p.emit(0xFC)  # cld
    p.ax(0)
    p.word(0xBF, MENU_MAP)  # mov di, 0x0800
    p.word(0xB9, 2048)  # mov cx, 2048 words across both 2 KiB tile maps
    p.emit(0xF3, 0xAB)  # rep stosw

    for row in range(8):
        p.store(tile(0, row), 0)
        for letter, rows in GLYPHS.items():
            bits = rows[row] << 2 if row < 7 else 0
            p.store(tile(GLYPH_TILES[letter], row), bits)

    # The header stripe reverses white and dark grayscale using palette 1.
    for screen, prompt in ((MENU_MAP, "PRESS A"), (READY_MAP, "READY")):
        for column in range(WIDTH):
            for row in (4, 5, 6):
                p.store(screen + row * 64 + column * 2, 1 << 9)
        write_line(p, screen, 5, "AWEBIRD", 1 << 9)
        write_line(p, screen, 11, prompt, 0)

    for port, value in {
        0x01: 0, 0x07: MENU_MAP // 0x800, 0x10: 0, 0x11: 0,
        0x14: 1, 0x1C: 0xF0, 0x20: 0x10, 0x22: 0x01,
        0xB0: 0x20, 0xB2: 0, 0xB6: 0xFF,
    }.items():
        p.out(port, value)
    handler_offset = len(p.code) + 1
    p.store(0x26 * 4, 0)
    p.store(0x26 * 4 + 2, PROGRAM_SEGMENT)
    p.out(0x00, 1)
    p.out(0xB2, 0x40)  # Enable vertical blank.
    p.emit(0xFB, 0xF4, 0xEB, 0xFD)  # sti; idle: hlt; jmp idle

    struct.pack_into("<H", p.code, handler_offset, p.offset)
    p.emit(0x50)  # push ax
    p.out(0xB5, 0x40)
    p.emit(0x90, 0x90, 0x90)  # Let the selected keypad row settle.
    p.emit(0xE4, 0xB5, 0xA8, 0x04)  # in al, 0xb5; test al, guest A
    p.emit(0x74, 4)  # Skip the map write if A was released.
    p.out(0x07, READY_MAP // 0x800)
    p.out(0xB6, 0x40)
    p.emit(0x58, 0xCF)  # pop ax; iret
    return cartridge(p, b"AWBMENU1")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(make_rom())
