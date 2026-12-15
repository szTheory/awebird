"""Generate a channel 1 tone whose output control comes from the native Y buttons."""
import argparse
from pathlib import Path

from wonderswan_rom import Program, cartridge


def make_rom():
    program = Program()
    program.ds(0)
    for offset in range(0, 16, 2):
        program.store(0x1400 + offset, 0xF930)  # Nibbles 0, 3, 9, 15.
    for port, value in ((0x80, 0x80), (0x81, 7), (0x88, 0xFE), (0x8F, 0x50), (0xB5, 0x10)):
        program.out(port, value)
    program.emit(0xE4, 0xB5, 0x24, 0x0F, 0xE6, 0x91)  # Read Y1-Y4, write output control.
    program.out(0x90, 1)
    program.emit(0xF4)
    return cartridge(program, b"AWBDIAG1")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.parse_args().output.write_bytes(make_rom())
