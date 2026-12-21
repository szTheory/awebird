"""Generate a minimized type-2 (32 KiB) SRAM control cartridge."""

import argparse
from pathlib import Path

from wonderswan_rom import Program, cartridge, tile


def make_rom():
    p = Program()
    p.emit(0xFA)  # cli
    p.ds(0)
    p.emit(0x8E, 0xD0)  # mov ss, ax
    p.word(0xBC, 0x3F00)  # mov sp, 0x3f00

    # Distinct 16-bit values at offsets that collide under an 8 KiB mask and
    # diverge under 32 KiB. The last write mirrors 0x0006 through the 32 KiB mask.
    p.ds(0x1000)
    p.store(0x0006, 0x0011)
    p.store(0x1006, 0x0022)
    p.store(0x2006, 0x0033)
    p.store(0x7006, 0x0044)
    p.store(0x8006, 0x0055)  # Mirrors 0x0006 under the 32 KiB mask.

    # Read each low byte back, publish it as marker tiles 20 through 23, and
    # park it at SRAM 0x0010-0x0013 so awb_copy_sram exposes the read path.
    for column, offset in enumerate((0x0006, 0x1006, 0x2006, 0x7006)):
        p.ds(0x1000)
        p.word(0xA0, offset)  # mov ax, [offset]
        p.word(0xA2, 0x0010 + column)  # mov [read-back], al
        p.emit(0x50)  # push ax
        p.ds(0)
        p.emit(0x58)  # pop ax
        p.word(0xA2, tile(20 + column))  # mov [tile], ax

    # Map the marker tiles into the visible tile map so the frame follows them.
    p.out(0x00, 5)
    p.out(0x07, 1)
    p.out(0x14, 1)
    p.out(0x1C, 0x50)
    p.out(0x1D, 0xFC)
    p.out(0x20, 0x10)
    p.out(0x21, 0x32)
    for column in range(4):
        p.store(0x0800 + 5 * 64 + (10 + column) * 2, 20 + column)

    p.emit(0xF4, 0xEB, 0xFD)  # idle: hlt; jmp idle
    return cartridge(p, b"AWBTYP21", save_type=2, bank_boundary=0x81)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(make_rom())
