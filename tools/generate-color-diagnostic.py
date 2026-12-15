"""Build AweBird's original Color-only diagnostic cartridges."""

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


class SramGuest(Program):
    def forward(self, opcode):
        self.emit(opcode, 0)  # rel8, patched by land()
        return len(self.code) - 1

    def land(self, at):
        distance = len(self.code) - (at + 1)
        assert 0 <= distance <= 127
        self.code[at] = distance

    def back(self, opcode, target):
        distance = target - (len(self.code) + 2)
        assert -128 <= distance < 0
        self.emit(opcode, distance & 0xFF)


def sram_diagnostic(identity):
    """A shows green once both SRAM bytes are present, red until then.

    The guest uses no stack and no interrupts, and leaves both screens off so
    that only the backdrop color is visible.
    """
    p = SramGuest()
    p.emit(0xFA)  # cli
    p.emit(0x83, 0xFB, 0x43)  # cmp bx, 0x43 (stock SPHINX Metis handoff)
    matched = p.forward(0x74)  # je
    p.emit(0xF4)
    p.land(matched)
    p.ds(0)
    p.out(0x00, 0)
    p.out(0x60, 0x80)  # Color mode, for the palette in upper RAM

    loop = len(p.code)
    p.emit(0xE4, 0x02, 0x3C, 144)  # in al, line; cmp al, 144
    p.back(0x75, loop)  # jne
    p.out(0xB5, 0x40)
    p.emit(0xE4, 0xB5, 0xA8, 0x04)  # A pressed?
    released = p.forward(0x74)
    p.ds(0x1000)
    p.emit(0xB0, 0x5A)
    p.word(0xA2, 6)
    p.emit(0xB0, 0xA5)
    p.word(0xA2, 0x1FFF)
    p.land(released)

    p.ds(0x1000)
    p.word(0xA0, 6)
    p.emit(0x3C, 0x5A)
    first_missing = p.forward(0x75)
    p.word(0xA0, 0x1FFF)
    p.emit(0x3C, 0xA5)
    last_missing = p.forward(0x75)
    p.ax(0x00F0)  # restored
    chosen = p.forward(0xEB)
    p.land(first_missing)
    p.land(last_missing)
    p.ax(0x0F00)  # empty
    p.land(chosen)
    p.emit(0x8B, 0xD8)  # mov bx, ax
    p.ds(0)
    p.emit(0x89, 0x1E, 0x00, 0xFE)  # mov [0xfe00], bx (backdrop entry)

    wait = len(p.code)
    p.emit(0xE4, 0x02, 0x3C, 144)
    p.back(0x74, wait)  # je: stay until the line leaves 144
    p.back(0xEB, loop)
    return cartridge(p, identity, color=True, sram=True)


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
    parser.add_argument("--sram", action="store_true", help="build the 8 KiB SRAM cart")
    parser.add_argument("--second-identity", action="store_true",
                        help="build a distinct SRAM cart with the same geometry")
    args = parser.parse_args()
    if args.second_identity and not args.sram:
        parser.error("--second-identity requires --sram")
    if args.sram:
        rom = sram_diagnostic(b"AWBCSRM2" if args.second_identity else b"AWBCSRM1")
    else:
        rom = diagnostic()
    args.output.write_bytes(rom)
