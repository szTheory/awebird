"""Build AweBird's original Color-only diagnostic cartridge."""

import argparse
from pathlib import Path

from wonderswan_rom import Program, cartridge


class ColorDiagnostic(Program):
    def require_equal(self):
        self.emit(0x74, 1, 0xF4)  # je past hlt

    def require_port(self, port, expected, mask=0xFF):
        self.emit(0xE4, port, 0x24, mask, 0x3C, expected)  # in; and; cmp
        self.require_equal()

    def require_word(self, address, expected):
        self.emit(0x81, 0x3E, address & 255, address >> 8, expected & 255, expected >> 8)
        self.require_equal()


def diagnostic():
    p = ColorDiagnostic()
    p.emit(0xFA)  # cli, including on a failed assertion
    p.emit(0x83, 0xFB, 0x43)  # cmp bx, 0x43 (stock SPHINX Metis handoff)
    p.require_equal()
    p.ds(0)
    p.out(0x00, 0)  # hide the tile map until all checks pass
    p.require_port(0xA0, 3, mask=3)  # SPHINX and firmware locked out
    p.out(0xA0, 5)  # attempt to clear the read-only model bit
    p.require_port(0xA0, 3, mask=3)

    p.out(0x60, 0x80)  # Color with 2bpp planar tiles
    p.store(0x8000, 0x1234)
    p.out(0x60, 0)
    p.store(0x8000, 0x5678)
    p.require_word(0x8000, 0xFFFF)
    p.out(0x48, 0x80)  # ignored with Color mode off
    p.out(0x60, 0x80)
    p.require_word(0x8000, 0x1234)
    p.require_port(0x48, 0)

    for y in range(8):
        p.store(0x1000 + y * 2, 0x3366 if y % 2 == 0 else 0xCC99)
    # DMA the tile into bank 1, tile 1. The hardware ignores address/length bit 0.
    for port, value in ((0x40, 1), (0x41, 0x10), (0x42, 0), (0x44, 0x11),
                        (0x45, 0x40), (0x46, 17), (0x47, 0), (0x48, 0x80)):
        p.out(port, value)
    for port, value in ((0x40, 16), (0x44, 0x20), (0x46, 0), (0x48, 0)):
        p.require_port(port, value)
    p.require_word(0x4010, 0x3366)
    p.require_word(0x401E, 0xCC99)

    # Metis used the first tile's bytes for its lockout trampoline.
    for y in range(8):
        p.store(0x2000 + y * 2, 0)
    p.store(0xFE00, 0x0123)
    for i, rgb in enumerate((0xF246, 0x0F00, 0x00F0, 0x000F)):
        p.store(0xFE60 + 2 * i, rgb)
    p.store(0x0800, 0x2601)  # bank 1, palette 3, tile 1
    p.out(0x07, 1)           # Screen 1 tile map at 0x0800
    p.out(0x14, 1)
    p.out(0x00, 1)
    p.emit(0xF4)
    return cartridge(p, b"AWBCOLR1", color=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.parse_args().output.write_bytes(diagnostic())
