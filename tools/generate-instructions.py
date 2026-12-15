"""Generate an Apache-2.0 cartridge that reports one PASS or FAIL row per instruction.

The guest boots through firmware. It uses software interrupts and the trap
flag but never enables hardware interrupts. Each row runs its check, draws
the result and continues, so one wrong instruction cannot hide the rows after
it.
"""

import argparse
from pathlib import Path

from wonderswan_rom import PROGRAM_SEGMENT, Program, cartridge, tile

# Original 5x7 glyphs, stored as five low bits per row.
GLYPHS = {
    "3": (14, 17, 1, 6, 1, 17, 14),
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
    "O": (14, 17, 17, 17, 17, 17, 14),
    "S": (15, 16, 16, 14, 1, 1, 30),
    "T": (31, 4, 4, 4, 4, 4, 4),
    "U": (17, 17, 17, 17, 17, 17, 14),
    "W": (17, 17, 17, 21, 21, 27, 17),
    "X": (17, 17, 10, 4, 10, 17, 17),
    "R": (30, 17, 17, 30, 20, 18, 17),
    "E": (31, 16, 16, 30, 16, 16, 31),
    "K": (17, 18, 20, 24, 20, 18, 17),
    "V": (17, 17, 17, 17, 17, 10, 4),
}
GLYPH_TILES = {letter: index for index, letter in enumerate(GLYPHS, 1)}
SCREEN_MAP = 0x0800
REVERSED = 1 << 9  # Palette 1.
# Screen order is fixed. Rows fill two columns: row i sits in column i // ROWS_PER_COLUMN
# at line i % ROWS_PER_COLUMN, its label at tile column 1 + 14 * column (at most eight
# characters) and its status word at tile column 10 + 14 * column, on tile row 1 + line.
# Both hosts and tests/instruction-rows.py repeat this rule.
ORDER = ("cbw", "cwd", "xlat", "cmc", "stc", "sahf", "lahf", "in-ax-dx", "int3", "pushf", "popf", "int-n", "into", "rep", "lock", "trap",
         "das", "aaa", "aas", "aam", "aad", "div", "idiv", "div-err", "bound", "push-sp", "pop-rm", "enter", "ins", "outs", "alu-imm", "wait", "fpo")
ROWS_PER_COLUMN = (len(ORDER) + 1) // 2
# Scratch words below the program's stack. The software-interrupt handler fills them.
HANDLER_COUNT, HANDLER_IP, HANDLER_CS, HANDLER_FLAGS = 0x0500, 0x0504, 0x0506, 0x0508
HANDLER_AX = 0x050A  # AX as the handler found it, before the handler uses AX
BOUNDS = 0x0530  # BOUND's lower and upper words
# Scratch above the earlier rows: a word for POP r/m, a byte or word buffer for INS and OUTS, the ENTER source word.
POP_WORD, STRING_BUFFER, ENTER_BASE = 0x0540, 0x0540, 0x0580
OTHER_SEGMENT = 0x0100  # a segment distinct from DS (0): its offset 0540h is linear 1540h, free RAM
# The vector 1 handler counts its entries and keeps the stacked IP.
TRAP_COUNT, TRAP_IP = 0x0510, 0x0512

# 16-bit register numbers in ModRM order.
AX, CX, DX, BX, SP, BP, SI, DI = range(8)

# Short jumps, taken on the named condition. Flipping bit 0 inverts one.
JO, JNO, JC, JNC, JZ, JNZ, JS, JNS, JP, JNP = 0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x78, 0x79, 0x7A, 0x7B


class Row(Program):
    """A guest program whose checks branch forward to the current row's FAIL path."""

    def __init__(self):
        super().__init__()
        self.failures = []
        self.far = False  # a check longer than a short branch can span sets this
        self.far_failures = []
        self.table_patches = []
        self.wrong = False
        self.handler = 0
        self.trap_handler = 0

    def fail_if(self, condition):
        if self.wrong:
            condition ^= 1
            self.wrong = False
        if self.far:
            self.emit(condition ^ 1, 3, 0xE9, 0, 0)  # skip a near jump to the FAIL path, patched when the row ends
            self.far_failures.append(len(self.code) - 2)
            return
        self.emit(condition, 0)  # rel8, patched when the row ends
        self.failures.append(len(self.code) - 1)

    def expected(self, value, mask):
        """An expected value; the row's first expectation is inverted when it is the wrong one."""
        if self.wrong:
            value ^= mask
            self.wrong = False
        return value

    def require_al(self, value):
        self.emit(0x3C, self.expected(value, 0xFF))  # cmp al, value
        self.fail_if(JNZ)

    def require_ah(self, value):
        self.emit(0x80, 0xFC, self.expected(value, 0xFF))  # cmp ah, value
        self.fail_if(JNZ)

    def require_ax(self, value):
        self.word(0x3D, self.expected(value, 0xFFFF))  # cmp ax, value
        self.fail_if(JNZ)

    def require_dx(self, value):
        value = self.expected(value, 0xFFFF)
        self.emit(0x81, 0xFA, value & 0xFF, value >> 8)  # cmp dx, value
        self.fail_if(JNZ)

    def require_cx(self, value):
        value = self.expected(value, 0xFFFF)
        self.emit(0x81, 0xF9, value & 0xFF, value >> 8)  # cmp cx, value
        self.fail_if(JNZ)

    def require_bx(self, value):
        value = self.expected(value, 0xFFFF)
        self.emit(0x81, 0xFB, value & 0xFF, value >> 8)  # cmp bx, value
        self.fail_if(JNZ)

    def require_cl(self, value):
        self.emit(0x80, 0xF9, self.expected(value, 0xFF))  # cmp cl, value
        self.fail_if(JNZ)

    def mov_reg(self, destination, source):
        self.emit(0x89, 0xC0 | source << 3 | destination)  # mov destination, source (16-bit)

    def cmp_reg(self, left, right):
        self.emit(0x39, 0xC0 | right << 3 | left)  # cmp left, right (16-bit)

    def sub_byte(self, register, amount):
        self.emit(0x83, 0xE8 | register, amount)  # sub register, amount (sign-extended byte)

    def add_byte(self, register, amount):
        self.emit(0x83, 0xC0 | register, amount)  # add register, amount (sign-extended byte)

    def require_reg(self, register, value):
        value = self.expected(value, 0xFFFF)
        self.emit(0x81, 0xF8 | register, value & 0xFF, value >> 8)  # cmp register, value
        self.fail_if(JNZ)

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
        position = ORDER.index(name)
        row, column = 1 + position % ROWS_PER_COLUMN, position // ROWS_PER_COLUMN
        label_column, status_column = 1 + 14 * column, 10 + 14 * column
        self.write(row, label_column, name.upper().replace("-", " "))
        self.far = False
        # Each row starts from the boot stack; a row that left SP moved shows up here, not silently.
        self.emit(0x81, 0xFC, 0x00, 0x3F, JZ, 3, 0xE9, 0, 0)  # cmp sp, 3f00h; jz past; jmp FAIL (patched below)
        self.far_failures.append(len(self.code) - 2)
        check(self)
        self.write(row, status_column, "PASS")
        done = self.jump_forward(0xEB)
        for at in self.failures:
            self.land(at)
        self.failures.clear()
        # A check that stops early may leave SP or ES moved; later rows start from the boot values.
        # The far failure jumps land on the reset too, so a far row cannot leave SP moved either.
        for at in self.far_failures:
            distance = len(self.code) - (at + 2)
            self.code[at], self.code[at + 1] = distance & 0xFF, distance >> 8
        self.far_failures.clear()
        self.emit(0xBC, 0x00, 0x3F, 0x31, 0xC0, 0x8E, 0xC0)  # mov sp, 3f00h; xor ax, ax; mov es, ax
        self.write(row, status_column, "FAIL", REVERSED)
        self.land(done)


def check_cbw(p):
    p.ax(0x1280)
    p.emit(0x98)  # cbw
    p.require_ax(0xFF80)
    p.ax(0xFF7F)
    p.emit(0x98)
    p.require_ax(0x007F)


def check_cwd(p):
    p.word(0xBA, 0x1234)  # mov dx, 0x1234
    p.ax(0x8000)
    p.emit(0x99)  # cwd
    p.require_dx(0xFFFF)
    p.ax(0x7FFF)
    p.emit(0x99)
    p.require_dx(0x0000)


def check_xlat(p):
    p.word(0xBB, 0)  # mov bx, table offset, patched after the program
    p.table_patches.append(len(p.code) - 2)
    for index, wanted in ((0x00, 0xFF), (0xFF, 0x00), (0x80, 0x7F)):
        p.emit(0xB0, index, 0x2E, 0xD7)  # mov al, index; cs: xlat
        p.require_al(wanted)


def check_cmc(p):
    p.emit(0xF8, 0xF5)  # clc; cmc
    p.fail_if(JNC)
    p.emit(0xF5)  # cmc
    p.fail_if(JC)


def check_stc(p):
    p.emit(0xF8, 0xF9)  # clc; stc
    p.fail_if(JNC)


def check_sahf(p):
    p.emit(0xB0, 0x7F, 0x04, 0x01)  # mov al, 7f; add al, 1 sets OF
    p.emit(0xB4, 0xD5, 0x9E)  # mov ah, d5; sahf
    for condition in (JNC, JNZ, JNS, JNP, JNO):
        p.fail_if(condition)
    p.emit(0xB4, 0x00, 0x9E)  # mov ah, 0; sahf
    for condition in (JC, JZ, JS, JP, JNO):  # OF is not part of AH
        p.fail_if(condition)


def check_lahf(p):
    p.emit(0xB4, 0xD5, 0x9E, 0x9F)  # mov ah, d5; sahf; lahf
    p.require_ah(0xD7)
    p.emit(0xB4, 0x00, 0x9E, 0x9F)
    p.require_ah(0x02)


def check_in_ax_dx(p):
    p.out(0x12, 0x5A)  # screen 2 scroll, and screen 2 stays off
    p.out(0x13, 0xA5)
    p.word(0xBA, 0x0012)  # mov dx, 0x12
    p.ax(0)
    p.emit(0xED)  # in ax, dx
    p.require_ax(0xA55A)


def check_int3(p):
    p.store(HANDLER_COUNT, 0)
    p.emit(0xCC)  # int3
    require_entry(p, p.offset)  # the handler must see the address of the byte after INT3


def require_entry(p, resume):
    """One handler entry whose stacked IP is resume, with CS and the flag image intact."""
    p.word(0xA1, HANDLER_COUNT)  # mov ax, [count]
    p.require_ax(1)
    p.word(0xA1, HANDLER_IP)
    p.require_ax(resume)
    p.word(0xA1, HANDLER_CS)
    p.require_ax(PROGRAM_SEGMENT)
    p.word(0xA1, HANDLER_FLAGS)
    p.word(0x25, 0xF002)  # and ax, f002
    p.require_ax(0xF002)


def check_int_n(p):
    p.store(0x21 * 4, p.handler)  # vector 21h: handler offset, then its segment
    p.store(0x21 * 4 + 2, PROGRAM_SEGMENT)
    p.store(HANDLER_COUNT, 0)
    p.emit(0xCD, 0x21)  # int 21h
    require_entry(p, p.offset)  # the stacked IP follows the immediate byte


def check_into(p):
    p.store(4 * 4, p.handler)  # vector 4: handler offset, then its segment
    p.store(4 * 4 + 2, PROGRAM_SEGMENT)
    p.store(HANDLER_COUNT, 0)
    p.emit(0x31, 0xC0, 0xCE)  # xor ax, ax clears OF; into does nothing
    p.word(0xA1, HANDLER_COUNT)
    p.require_ax(0)
    p.emit(0xB0, 0x7F, 0x04, 0x01, 0xCE)  # mov al, 7f; add al, 1 sets OF; into enters vector 4
    require_entry(p, p.offset)


def check_rep(p):
    p.word(0xB9, 5)  # mov cx, 5
    p.emit(0xF3, 0xB0, 0x12)  # rep mov al, 12h: the prefix is ignored
    p.require_al(0x12)
    p.require_cx(5)
    p.emit(0xF2, 0xB0, 0x34)  # repne mov al, 34h
    p.require_al(0x34)
    p.require_cx(5)


def check_lock(p):
    p.store(0x0520, 0x1111)
    p.ax(0x2222)
    p.emit(0xF0, 0x87, 0x06, 0x20, 0x05)  # lock xchg [0520h], ax
    p.require_ax(0x1111)
    p.word(0xA1, 0x0520)
    p.require_ax(0x2222)


def check_trap(p):
    p.store(1 * 4, p.trap_handler)  # vector 1: handler offset, then its segment
    p.store(1 * 4 + 2, PROGRAM_SEGMENT)
    p.store(TRAP_COUNT, 0)
    p.store(TRAP_IP, 0)
    p.emit(0x9C, 0x58, 0x80, 0xCC, 0x01, 0x50, 0x9D)  # pushf; pop ax; or ah, 1; push ax; popf sets TF
    p.emit(0x90)  # nop: the trap is taken after this instruction, not after popf
    resume = p.offset
    p.emit(0x90)  # nop: the handler's iret returns here
    p.emit(0x6A, 0x00, 0x9D)  # push 0; popf: TF cannot survive a failed row
    p.word(0xA1, TRAP_COUNT)
    p.require_ax(1)
    p.word(0xA1, TRAP_IP)
    p.require_ax(resume)


def check_pushf(p):
    p.emit(0x31, 0xC0, 0xF9)  # xor ax, ax; stc: CF, PF and ZF set, IF TF DF OF clear
    p.emit(0x9C, 0x58)  # pushf; pop ax
    p.require_ax(0xF047)


def check_popf(p):
    p.word(0x68, 0x08FF)  # push 0x08ff
    p.emit(0x9D, 0x9C, 0x58)  # popf; pushf; pop ax
    p.require_ax(0xF8D7)  # bits 3 and 5 drop, bit 1 and 15-12 come from the image
    p.word(0x68, 0x0000)
    p.emit(0x9D, 0x9C, 0x58)
    p.require_ax(0xF002)


def check_das(p):
    # hand/das-9a-af: AL 9Ah with AF set and CF clear gives AL 34h, CF and AF set, OF set.
    p.emit(0xB4, 0x10, 0x9E)  # mov ah, 10h; sahf: AF set, CF PF ZF SF clear
    p.emit(0xB0, 0x9A, 0x2F)  # mov al, 9ah; das
    p.fail_if(JNO)  # OF is set by this input
    p.emit(0x9F)  # lahf, before a compare rewrites the flags
    p.require_al(0x34)
    p.require_ah(0x13)


def check_adjust(p, start, instruction, result, flags):
    """Run an ASCII adjust or its relatives, keep AX in BX and the flag byte in CL, then compare both."""
    p.ax(start)
    p.emit(*instruction)
    p.emit(0x89, 0xC3, 0x9F, 0x88, 0xE1)  # mov bx, ax; lahf; mov cl, ah: none of them touch the flags
    p.require_bx(result)
    p.require_cl(flags)


def check_aaa(p):
    check_adjust(p, 0x000A, (0x37,), 0x0100, 0x57)  # hand/aaa-0a, F057


def check_aas(p):
    check_adjust(p, 0x050A, (0x3F,), 0x0404, 0x57)  # hand/aas-0a, F057


def check_aam(p):
    check_adjust(p, 0x003C, (0xD4, 0x10), 0x030C, 0x06)  # hand/aam-16, F006


def check_aad(p):
    check_adjust(p, 0x0230, (0xD5, 0x10), 0x0050, 0x06)  # hand/aad-16, F006


def require_handler_ax(p, value):
    """AX as the handler found it on entry."""
    p.word(0xA1, HANDLER_AX)
    p.require_ax(value)


def check_div(p):
    p.ax(0x0064)
    p.emit(0xB3, 0x07, 0xF6, 0xF3)  # mov bl, 7; div bl
    p.require_ax(0x020E)  # hand/div-b-rem: 100 / 7 is 14 remainder 2
    p.word(0xBB, 0x0003)
    p.word(0xBA, 0x0001)
    p.ax(0x0000)
    p.emit(0xF7, 0xF3)  # div bx: 10000h / 3
    p.require_ax(0x5555)  # hand/div-w-rem
    p.require_dx(0x0001)


def check_idiv(p):
    p.ax(0xFFF9)
    p.emit(0xB3, 0x02, 0xF6, 0xFB)  # mov bl, 2; idiv bl
    p.require_ax(0xFFFD)  # hand/idiv-b-m7-by-2: quotient -3 remainder -1
    p.word(0xBB, 0x0002)
    p.word(0xBA, 0xFFFF)
    p.ax(0xFFF9)
    p.emit(0xF7, 0xFB)  # idiv bx
    p.require_ax(0xFFFD)  # hand/idiv-w-m7-by-2
    p.require_dx(0xFFFF)


def check_div_err(p):
    p.far = True
    p.store(0 * 4, p.handler)  # vector 0: handler offset, then its segment
    p.store(0 * 4 + 2, PROGRAM_SEGMENT)
    for start, instruction in (
            (0x1234, (0xB3, 0x00, 0xF6, 0xF3)),  # hand/fault-div-b-zero: mov bl, 0; div bl
            (0x0100, (0xB3, 0x01, 0xF6, 0xF3)),  # hand/fault-div-b-100: mov bl, 1; div bl, quotient too large
            (0x1234, (0xD4, 0x00))):  # hand/aam-0: aam 0
        p.store(HANDLER_COUNT, 0)
        p.ax(start)
        p.emit(*instruction)
        require_entry(p, p.offset)  # one entry; the stacked IP follows the instruction
        require_handler_ax(p, start)  # AX was not touched on the way in


def check_bound(p):
    p.far = True
    p.store(5 * 4, p.handler)  # vector 5: handler offset, then its segment
    p.store(5 * 4 + 2, PROGRAM_SEGMENT)
    p.store(BOUNDS, 0x0001)
    p.store(BOUNDS + 2, 0x000A)
    p.store(HANDLER_COUNT, 0)
    p.ax(0x0005)
    p.emit(0x62, 0x06, BOUNDS & 0xFF, BOUNDS >> 8)  # bound ax, [bounds]: in range, no entry
    p.emit(0x89, 0xC1)  # mov cx, ax
    p.word(0xA1, HANDLER_COUNT)
    p.require_ax(0)  # hand/bound-in-range
    p.require_cx(0x0005)
    p.store(HANDLER_COUNT, 0)
    p.ax(0x000B)
    p.emit(0x62, 0x06, BOUNDS & 0xFF, BOUNDS >> 8)  # above the upper bound: vector 5
    require_entry(p, p.offset)  # hand/bound-above: the stacked IP follows the BOUND
    require_handler_ax(p, 0x000B)


def check_push_sp(p):
    # hand/push-sp and hand/push-sp-ff: both encodings store SP - 2, the value after the decrement.
    p.mov_reg(BX, SP)
    p.emit(0x54, 0x58)  # push sp; pop ax
    p.sub_byte(BX, 2)
    p.cmp_reg(AX, BX)
    p.fail_if(JNZ)
    p.add_byte(BX, 2)
    p.emit(0xFF, 0xF4, 0x58)  # push sp through FF /6; pop ax
    p.sub_byte(BX, 2)
    p.cmp_reg(AX, BX)
    p.fail_if(JNZ)
    p.add_byte(BX, 2)
    p.cmp_reg(BX, SP)  # the stack is as it was
    p.fail_if(JNZ)


def check_pop_rm(p):
    p.store(POP_WORD, 0)
    p.word(0xBD, POP_WORD)  # mov bp, scratch
    p.mov_reg(BX, SP)
    p.ax(0x1234)
    p.emit(0x50)  # push ax
    p.emit(0x8F, 0x46, 0x00)  # pop word [bp+0], stored through SS (hand/pop-rm-bp-disp)
    p.word(0xA1, POP_WORD)
    p.require_ax(0x1234)
    p.cmp_reg(BX, SP)  # SP rose by two, back to where it was
    p.fail_if(JNZ)
    p.word(0x68, 0x3A00)  # push 3a00h
    p.emit(0x8F, 0xC4)  # pop sp, as raw bytes (hand/pop-sp-8f)
    p.require_reg(SP, 0x3A00)  # the popped word, not the incremented SP
    p.mov_reg(SP, BX)


def check_enter(p):
    p.far = True
    p.mov_reg(DX, SP)  # DX keeps the SP before ENTER
    for level in (0, 32):  # hand/enter-0; only the lower five bits of the level count, so 32 is level 0 (hand/enter-32)
        p.word(0xBD, 0x0AAA)
        p.emit(0xC8, 0x08, 0x00, level)
        p.emit(0x8B, 0x46, 0x00)  # mov ax, [bp+0]: the saved BP
        p.require_ax(0x0AAA)
        p.mov_reg(BX, DX)
        p.sub_byte(BX, 2)
        p.cmp_reg(BP, BX)  # BP is the frame pointer, SP - 2
        p.fail_if(JNZ)
        p.sub_byte(BX, 8)
        p.cmp_reg(SP, BX)  # SP dropped a further 8
        p.fail_if(JNZ)
        p.mov_reg(SP, DX)
    p.store(ENTER_BASE - 2, 0x7777)  # hand/enter-2: one word is copied from SS:BP-2
    p.word(0xBD, ENTER_BASE)
    p.emit(0xC8, 0x00, 0x00, 0x02)  # enter 0, 2
    p.emit(0x8B, 0x46, 0x00)  # mov ax, [bp+0]: BP as it was
    p.require_ax(ENTER_BASE)
    p.emit(0x8B, 0x46, 0xFE)  # mov ax, [bp-2]: the copied word
    p.require_ax(0x7777)
    p.emit(0x8B, 0x46, 0xFC)  # mov ax, [bp-4]: the frame pointer
    p.cmp_reg(AX, BP)
    p.fail_if(JNZ)
    p.mov_reg(BX, DX)
    p.sub_byte(BX, 2)
    p.cmp_reg(BP, BX)
    p.fail_if(JNZ)
    p.sub_byte(BX, 4)
    p.cmp_reg(SP, BX)
    p.fail_if(JNZ)
    p.mov_reg(SP, DX)


def check_ins(p):
    # The ports of the IN AX,DX row: 12h holds 5Ah and 13h holds A5Ah's high byte.
    p.store(STRING_BUFFER, 0)
    p.store(STRING_BUFFER + 2, 0)
    p.out(0x12, 0x5A)
    p.out(0x13, 0xA5)
    p.word(0xBF, STRING_BUFFER)  # mov di, buffer
    p.word(0xB9, 2)  # mov cx, 2
    p.word(0xBA, 0x0012)  # mov dx, 12h
    p.emit(0xF3, 0x6D)  # rep insw: ports 12h and 13h are read once for each word (hand/ins-w, seq/rep-insb)
    p.require_cx(0)
    p.require_reg(DI, STRING_BUFFER + 4)
    p.word(0xA1, STRING_BUFFER)
    p.require_ax(0xA55A)
    p.word(0xA1, STRING_BUFFER + 2)
    p.require_ax(0xA55A)


def check_outs(p):
    for offset, decoy in enumerate((0x7777, 0x7777)):  # DS:buffer holds 77h, which is not what ES:buffer holds
        p.store(STRING_BUFFER + 2 * offset, decoy)
    p.ax(OTHER_SEGMENT)
    p.emit(0x8E, 0xC0)  # mov es, ax
    for offset, value in enumerate((0x11, 0x22, 0x33)):
        p.emit(0x26, 0xC6, 0x06, (STRING_BUFFER + offset) & 0xFF, (STRING_BUFFER + offset) >> 8, value)  # mov byte es:[buffer+n], value
    p.word(0xBE, STRING_BUFFER)  # mov si, buffer
    p.word(0xB9, 3)  # mov cx, 3
    p.word(0xBA, 0x0012)  # mov dx, 12h
    p.emit(0xF3, 0x26, 0x6E)  # rep es: outsb (hand/outs-override, seq/rep-outsw)
    p.emit(0xEC)  # in al, dx: the port holds the last byte written
    p.require_al(0x33)
    p.require_cx(0)
    p.require_reg(SI, STRING_BUFFER + 3)
    p.emit(0x31, 0xC0, 0x8E, 0xC0)  # xor ax, ax; mov es, ax


def check_alu_imm(p):
    p.ax(0x0100)
    p.emit(0x82, 0xC0, 0x80)  # 82 add al, 80h (hand/grp82-add-80)
    p.require_ax(0x0180)  # 83 would sign-extend the immediate and leave AX 0080h
    p.ax(0x0180)
    p.emit(0x82, 0xF8, 0x80)  # 82 cmp al, 80h: equal
    p.fail_if(JNZ)


def check_wait(p):
    p.word(0xBB, 0x1111)
    p.emit(0x9B)  # wait (hand/wait)
    p.word(0xB9, 0x2222)
    p.emit(0x9B)
    p.require_bx(0x1111)
    p.require_cx(0x2222)


def check_fpo(p):
    p.far = True
    p.mov_reg(SI, SP)
    p.word(0xBD, ENTER_BASE)  # BP for the memory operands
    p.ax(0x1234)
    p.word(0xBB, 0x5678)
    p.word(0xB9, 0x9ABC)
    p.word(0xBA, 0xDEF0)
    p.emit(0xD8, 0x46, 0x40)  # mod 1, one displacement byte; 40h would be INC AX if run (hand/fpo1-d8-mod1)
    p.emit(0xD9, 0x86, 0x34, 0x12)  # mod 2, two displacement bytes; 34h 12h would be XOR AL,12h (hand/fpo1-d9-mod2)
    p.emit(0xDB, 0x07)  # mod 0, no displacement; 07h would be POP ES (hand/fpo1-db-mod0)
    p.emit(0xDC, 0xC1)  # mod 3, the ModRM byte only (hand/fpo1-reg-dc)
    p.require_ax(0x1234)
    p.require_bx(0x5678)
    p.require_cx(0x9ABC)
    p.require_dx(0xDEF0)
    p.cmp_reg(SI, SP)
    p.fail_if(JNZ)


CHECKS = {
    "cbw": check_cbw, "cwd": check_cwd, "xlat": check_xlat, "cmc": check_cmc,
    "stc": check_stc, "sahf": check_sahf, "lahf": check_lahf, "in-ax-dx": check_in_ax_dx,
    "int3": check_int3, "pushf": check_pushf, "popf": check_popf, "int-n": check_int_n,
    "into": check_into, "rep": check_rep, "lock": check_lock, "trap": check_trap,
    "das": check_das, "aaa": check_aaa, "aas": check_aas, "aam": check_aam, "aad": check_aad,
    "div": check_div, "idiv": check_idiv, "div-err": check_div_err, "bound": check_bound,
    "push-sp": check_push_sp, "pop-rm": check_pop_rm, "enter": check_enter, "ins": check_ins, "outs": check_outs,
    "alu-imm": check_alu_imm, "wait": check_wait, "fpo": check_fpo,
}


def make_rom(wrong_row=None):
    p = Row()
    p.emit(0xE9, 0, 0)  # jmp over the handler block, patched below
    handler = p.handler = p.offset
    # Shared software-interrupt handler: keep AX, count the entry, copy the stacked
    # IP, CS and flags through BP (SS-relative), return.
    p.word(0xA3, HANDLER_AX)  # mov [ax], ax: keep AX as the instruction left it
    p.emit(0xFF, 0x06, HANDLER_COUNT & 0xFF, HANDLER_COUNT >> 8)  # inc word [count]
    p.emit(0x89, 0xE5)  # mov bp, sp
    for stacked, target in ((0, HANDLER_IP), (2, HANDLER_CS), (4, HANDLER_FLAGS)):
        p.emit(0x8B, 0x46, stacked)  # mov ax, [bp + stacked]
        p.word(0xA3, target)  # mov [target], ax
    p.emit(0xCF)  # iret
    # Vector 1 handler: count the entry, keep the stacked IP, clear TF in the
    # stacked flags so the iret does not trap again, return.
    p.trap_handler = p.offset
    p.emit(0xFF, 0x06, TRAP_COUNT & 0xFF, TRAP_COUNT >> 8)  # inc word [count]
    p.emit(0x89, 0xE5, 0x8B, 0x46, 0x00)  # mov bp, sp; mov ax, [bp]
    p.word(0xA3, TRAP_IP)  # mov [ip], ax
    p.emit(0x81, 0x66, 0x04, 0xFF, 0xFE)  # and word [bp + 4], feffh
    p.emit(0xCF)  # iret
    skip = len(p.code) - 3
    p.code[1], p.code[2] = skip & 0xFF, skip >> 8
    p.emit(0xFA)  # cli
    p.ds(0)
    p.emit(0x8E, 0xC0, 0x8E, 0xD0)  # mov es, ax; mov ss, ax
    p.word(0xBC, 0x3F00)  # mov sp, 0x3f00
    p.out(0x00, 0)
    p.emit(0xFC)  # cld
    p.store(3 * 4, handler)  # vector 3: handler offset, then its segment
    p.store(3 * 4 + 2, PROGRAM_SEGMENT)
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
        p.wrong = name == wrong_row
        p.report(name, CHECKS[name])
        assert not p.wrong, name + " has no expectation to invert"

    p.out(0x00, 1)
    p.emit(0xEB, 0xFE)  # jmp to itself, interrupts off
    table = p.offset  # XLAT reads table[i] = 255 - i through a CS: override
    p.emit(*(255 - i for i in range(256)))
    for at in p.table_patches:
        p.code[at], p.code[at + 1] = table & 0xFF, table >> 8
    return cartridge(p, b"AWBINSN1")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--expect-wrong", metavar="ROW", choices=sorted(CHECKS),
                        help="invert the first expectation of one row")
    args = parser.parse_args()
    args.output.write_bytes(make_rom(args.expect_wrong))
