"""Generate an original uniform, silent, direct-boot WonderSwan fixture."""

import argparse
from pathlib import Path

from wonderswan_rom import Program, cartridge, tile


def make_rom():
    p = Program()
    p.emit(0xFA)  # cli
    p.ds(0)
    p.emit(0x8E, 0xD0)  # mov ss, ax
    p.word(0xBC, 0x3F00)  # mov sp, 0x3f00
    p.out(0x00, 1)  # enable screen 1 so the tile map is actually rendered
    p.emit(0xFC)  # cld
    p.ax(0)
    p.word(0xBF, 0x0800)  # mov di, 0x0800
    p.word(0xB9, 2048)  # mov cx, 2048 words across both 2 KiB tile maps
    p.emit(0xF3, 0xAB)  # rep stosw

    for row in range(8):
        p.store(tile(0, row), 0xFFFF)

    for port, value in {
        0x01: 0, 0x07: 1, 0x10: 0, 0x11: 0, 0x14: 1,
        0x1C: 0xF0, 0x20: 0x10, 0x22: 0x01, 0xB0: 0x20, 0xB6: 0xFF,
    }.items():
        p.out(port, value)
    # No sti and no VBlank interrupt: the fixture idles after one frame.
    p.emit(0xF4, 0xEB, 0xFD)  # idle: hlt; jmp idle
    return cartridge(p, b"AWBDIAG1")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.parse_args().output.write_bytes(make_rom())
