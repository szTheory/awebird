"""Generate an Apache-2.0 cartridge that reports one PASS or FAIL row per instruction.

The guest boots through firmware and uses no interrupts. Each row runs its
check, draws the result and continues, so one wrong instruction cannot hide
the rows after it.
"""

import argparse
from pathlib import Path

from wonderswan_rom import Program, cartridge, tile

# Original 5x7 glyphs, stored as five low bits per row.
GLYPHS = {
    "A": (14, 17, 17, 31, 17, 17, 17),
    "B": (30, 17, 17, 30, 17, 17, 30),
    "C": (14, 17, 16, 16, 16, 17, 14),
    "D": (30, 17, 17, 17, 17, 17, 30),
    "F": (31, 16, 16, 30, 16, 16, 16),
    "H": (17, 17, 17, 31, 17, 17, 17),
    "I": (31, 4, 4, 4, 4, 4, 31),
    "L": (16, 16, 16, 16, 16, 16, 31),
    "M": (17, 27, 21, 21, 17, 17, 17),
    "N": (17, 25, 25, 21, 19, 19, 17),
    "P": (30, 17, 17, 30, 16, 16, 16),
    "S": (15, 16, 16, 14, 1, 1, 30),
    "T": (31, 4, 4, 4, 4, 4, 4),
    "W": (17, 17, 17, 21, 21, 27, 17),
    "X": (17, 17, 10, 4, 10, 17, 17),
}
GLYPH_TILES = {letter: index for index, letter in enumerate(GLYPHS, 1)}
SCREEN_MAP = 0x0800
LABEL_COLUMN, STATUS_COLUMN = 2, 16
REVERSED = 1 << 9  # Palette 1.
# Screen order is fixed. Both hosts read row i at tile row 1 + 2 * i.
ORDER = ("cbw", "cwd", "xlat", "cmc", "stc", "sahf", "lahf", "in-ax-dx")

# Short jumps, taken on the named condition. Flipping bit 0 inverts one.
JC, JNC, JNZ = 0x72, 0x73, 0x75


class Row(Program):
    """A guest program whose checks branch forward to the current row's FAIL path."""

    def __init__(self):
        super().__init__()
        self.failures = []
        self.wrong = False

    def fail_if(self, condition):
        if self.wrong:
            condition ^= 1
            self.wrong = False
        self.emit(condition, 0)  # rel8, patched when the row ends
        self.failures.append(len(self.code) - 1)

    def jump_forward(self, opcode):
        self.emit(opcode, 0)
        return len(self.code) - 1

    def land(self, at):
        distance = len(self.code) - (at + 1)
        assert 0 <= distance <= 127
        self.code[at] = distance

    def write(self, row, column, text, attributes=0):
        for offset, letter in enumerate(text):
            if letter != " ":
                address = SCREEN_MAP + row * 64 + (column + offset) * 2
                self.store(address, attributes | GLYPH_TILES[letter])

    def report(self, name, check):
        row = 1 + 2 * ORDER.index(name)
        self.write(row, LABEL_COLUMN, name.upper().replace("-", " "))
        check(self)
        self.write(row, STATUS_COLUMN, "PASS")
        done = self.jump_forward(0xEB)
        for at in self.failures:
            self.land(at)
        self.failures.clear()
        self.write(row, STATUS_COLUMN, "FAIL", REVERSED)
        self.land(done)


def check_cmc(p):
    p.emit(0xF8, 0xF5)  # clc; cmc
    p.fail_if(JNC)
    p.emit(0xF5)  # cmc
    p.fail_if(JC)


CHECKS = {"cmc": check_cmc}


def make_rom(wrong_row=None):
    p = Row()
    p.emit(0xFA)  # cli
    p.ds(0)
    p.emit(0x8E, 0xC0, 0x8E, 0xD0)  # mov es, ax; mov ss, ax
    p.word(0xBC, 0x3F00)  # mov sp, 0x3f00
    p.out(0x00, 0)
    p.emit(0xFC)  # cld
    p.ax(0)
    p.word(0xBF, SCREEN_MAP)  # mov di, 0x0800
    p.word(0xB9, 1024)  # mov cx, 1024 words of one tile map
    p.emit(0xF3, 0xAB)  # rep stosw

    for row in range(8):
        p.store(tile(0, row), 0)
        for letter, rows in GLYPHS.items():
            bits = rows[row] << 2 if row < 7 else 0
            p.store(tile(GLYPH_TILES[letter], row), bits)

    for port, value in {
        0x01: 0, 0x07: SCREEN_MAP // 0x800, 0x10: 0, 0x11: 0,
        0x14: 1, 0x1C: 0xF0, 0x20: 0x10, 0x22: 0x01,
    }.items():
        p.out(port, value)

    for name in ORDER:
        if name in CHECKS:
            p.wrong = name == wrong_row
            p.report(name, CHECKS[name])
            assert not p.wrong, name + " has no expectation to invert"

    p.out(0x00, 1)
    p.emit(0xEB, 0xFE)  # jmp to itself, interrupts off
    return cartridge(p, b"AWBINSN1")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--expect-wrong", metavar="ROW", choices=sorted(CHECKS),
                        help="invert the first expectation of one row")
    args = parser.parse_args()
    args.output.write_bytes(make_rom(args.expect_wrong))
