"""Generate an original cartridge that waits for the disconnected UART."""
import argparse
from pathlib import Path

from wonderswan_rom import Program, cartridge


def make_rom():
    program = Program()
    program.ds(0)
    program.out(0xB3, 0x80)
    for value in (0x12, 0x34):
        # IN AL,B3; TEST AL,4; JZ back to IN.
        program.emit(0xE4, 0xB3, 0xA8, 0x04, 0x74, 0xFA)
        program.out(0xB1, value)
    program.store(0x0500, 0x1234)
    program.emit(0xF4)
    return cartridge(program, b"AWBDIAG1")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.parse_args().output.write_bytes(make_rom())
