#!/usr/bin/env python3
"""Curate tests/fixtures/v20 from a local copy of SingleStepTests/v20.

Run by hand with python3 -I. CI never runs this tool and never downloads the
corpus. The input files are data: only gzip and json read them. Every input
digest is compared with the committed list before anything is written, and the
output depends only on the inputs."""

import argparse
import gzip
import hashlib
import json
from pathlib import Path
import re

PIN = "ac81c1125c0450da88b5bb420f015584afee58c9"
BUDGET = 2_000_000
STRING_RAM_LIMIT = 24
ENTER_LEVEL_LIMIT = 3
ENTER_KEPT_LEVEL = 31

# The first matching class wins.
CLASSES = (
    ("undocumented-file",
     "the whole file is an undocumented opcode or group form (decision D1)"),
    ("v20-rep-prefix", "prefix 64 or 65 is the V20 REPC or REPNC"),
    ("accepted-fpo1-register",
     "D8-DF with mod=11 executes by decision D2 and is not a documented cell"),
    ("undocumented-reg-field",
     "8C reg 4-7, 8E reg 1 and 4-7, C6 and C7 reg 1-7 are undocumented (decision D1)"),
    ("accepted-d4d5-immediate",
     "D4 and D5 with a second byte other than 0A execute by decision D2 and are "
     "not a documented cell"),
    ("shift-count-above-31", "the V20 does not mask the shift count"),
    ("shift-count-0",
     "for /4 /5 /7 the V20 leaves the flags and the V30MZ sets SF, ZF and PF"),
    ("daa-af-high",
     "DAA or DAS with AF=1, CF=0 and AL 9A-9F: the V20 skips the 60 adjust"),
    ("idiv-min-by-zero",
     "signed divide of the most negative value by zero: the V30MZ returns a result"),
    ("budget-string-ram",
     "string case with more than 24 RAM entries, left out for the size budget"),
    ("budget-enter-level",
     "PREPARE with a level above 3, except one level-31 case, left out for the "
     "size budget"),
)

REGISTERS = ("ax", "cx", "dx", "bx", "sp", "bp", "si", "di",
             "cs", "ds", "es", "ss", "ip", "flags")
SEGMENT_PREFIXES = {0x26: "es", 0x2E: "cs", 0x36: "ss", 0x3E: "ds"}
PREFIXES = {0x26, 0x2E, 0x36, 0x3E, 0x64, 0x65, 0xF0, 0xF2, 0xF3}

CF, AF, OF = 0x0001, 0x0010, 0x0800
FLAG_BITS = 0x0FD5


def opcodes(text):
    """Expands "00-03 27" into opcode numbers."""
    found = []
    for part in text.split():
        first, _, last = part.partition("-")
        found.extend(range(int(first, 16), int(last or first, 16) + 1))
    return found


def documented_cells():
    """The cells of NEC A13761EJ1V1UM00 Table A-1, as (opcode, sub-opcode or
    None, "reg", "mem" or None). Returns the cells, the opcodes that take a
    ModRM byte and the opcodes whose reg field is a sub-opcode."""
    plain = ("04-07 0C-0E 14-17 1C-1F 24-25 27 2C-2D 2F 34-35 37 3C-3D 3F "
             "40-61 68 6A 6C-7F 90-BF C2-C3 C8-CF D4-D5 D7 E0-EF F4-F5 F8-FD")
    both, mem = ("reg", "mem"), ("mem",)
    every = range(8)
    modrm_rows = (
        ("00-03 08-0B 10-13 18-1B 20-23 28-2B 30-33 38-3B", None, both),
        ("62", None, mem),
        ("69 6B 84-8B", None, both),
        ("80-83", every, both),
        ("8C", (0, 1, 2, 3), both),
        ("8D", None, mem),
        ("8E", (0, 2, 3), both),
        ("8F C6-C7", (0,), both),
        ("C0-C1 D0-D3", (0, 1, 2, 3, 4, 5, 7), both),
        ("C4-C5", None, mem),
        ("D8-DF", every, mem),
        ("F6-F7", (0, 2, 3, 4, 5, 6, 7), both),
        ("FE", (0, 1), both),
        ("FF", (0, 1, 2, 4, 6), both),
        ("FF", (3, 5), mem),
    )
    cells = {(opcode, None, None) for opcode in opcodes(plain)}
    modrm, subbed = set(), set()
    for text, subs, forms in modrm_rows:
        for opcode in opcodes(text):
            modrm.add(opcode)
            if subs is not None:
                subbed.add(opcode)
            cells.update((opcode, sub, form)
                         for sub in (subs if subs is not None else (None,))
                         for form in forms)
    if len(cells) != 532:
        raise SystemExit(f"documented table has {len(cells)} cells, expected 532")
    return cells, modrm, subbed


DOCUMENTED, MODRM, SUBBED = documented_cells()
# No case in the corpus can fill these: 8F holds memory forms only, and there
# is no file for 9B or F4.
EXEMPT = {(0x8F, 0, "reg"), (0x9B, None, None), (0xF4, None, None)}


def cell_name(cell):
    opcode, sub, form = cell
    return f"{opcode:02X}" + ("" if sub is None else f" /{sub}") + (
        "" if form is None else f" {form}")


def in_range(value, limit):
    return type(value) is int and 0 <= value < limit


def check_case(case, stem):
    """Stops on any value that could not be written out as a small integer."""
    def require(condition, what):
        if not condition:
            raise SystemExit(f"bad {what} in {stem}/{case.get('idx')!r:.20}")

    require(in_range(case.get("idx"), 1 << 31), "idx")
    require(case["bytes"] and all(in_range(b, 0x100) for b in case["bytes"]), "bytes")
    require(set(case["initial"]["regs"]) == set(REGISTERS), "initial register set")
    require(set(case["final"]["regs"]) <= set(REGISTERS), "final register set")
    for state in ("initial", "final"):
        require(all(in_range(v, 0x10000) for v in case[state]["regs"].values()), "register")
        require(all(in_range(a, 0x100000) and in_range(v, 0x100)
                    for a, v in case[state]["ram"]), "ram entry")


class Decoded:
    def __init__(self, case, stem):
        code = case["bytes"]
        at = 0
        while at < len(code) - 1 and code[at] in PREFIXES:
            at += 1
        self.prefixes = code[:at]
        self.opcode = code[at]
        self.mod = self.reg = self.rm = None
        self.disp = 0
        if self.opcode in MODRM:
            if at + 1 >= len(code):
                raise SystemExit(f"no ModRM byte in {stem}/{case['idx']}")
            modrm = code[at + 1]
            self.mod, self.reg, self.rm = modrm >> 6, (modrm >> 3) & 7, modrm & 7
            if self.mod == 1:
                self.disp = code[at + 2] - (0x100 if code[at + 2] & 0x80 else 0)
            elif self.mod == 2 or (self.mod == 0 and self.rm == 6):
                self.disp = code[at + 2] | (code[at + 3] << 8)
        self.second = code[at + 1] if at + 1 < len(code) else None

    def cell(self):
        sub = self.reg if self.opcode in SUBBED else None
        form = None if self.mod is None else "reg" if self.mod == 3 else "mem"
        return (self.opcode, sub, form)


def operand(case, found, width):
    """The r/m source operand before the step."""
    regs = case["initial"]["regs"]
    if found.mod == 3:
        if width == 2:
            return regs[REGISTERS[found.rm]]
        word = regs[REGISTERS[found.rm & 3]]
        return word >> 8 if found.rm & 4 else word & 0xFF
    bases = (("bx", "si"), ("bx", "di"), ("bp", "si"), ("bp", "di"),
             ("si",), ("di",), ("bp",), ("bx",))
    if found.mod == 0 and found.rm == 6:
        names = ()
    else:
        names = bases[found.rm]
    segment = "ss" if "bp" in names else "ds"
    for prefix in found.prefixes:
        segment = SEGMENT_PREFIXES.get(prefix, segment)
    offset = sum(regs[name] for name in names) + found.disp
    ram = dict(case["initial"]["ram"])
    value = 0
    for i in range(width):
        value |= ram[((regs[segment] << 4) + ((offset + i) & 0xFFFF)) & 0xFFFFF] << (8 * i)
    return value


def shift_count(case, found):
    if found.opcode in (0xC0, 0xC1):
        return case["bytes"][-1]
    if found.opcode in (0xD2, 0xD3):
        return case["initial"]["regs"]["cx"] & 0xFF
    return 1 if found.opcode in (0xD0, 0xD1) else None


def is_string(opcode):
    return 0x6C <= opcode <= 0x6F or 0xA4 <= opcode <= 0xA7 or 0xAA <= opcode <= 0xAF


def excluded_class(case, found):
    """Classes 2 to 10. Class 1 is decided by file and class 11 needs to know
    which level-31 case is kept."""
    regs = case["initial"]["regs"]
    opcode, reg = found.opcode, found.reg
    if any(prefix in (0x64, 0x65) for prefix in found.prefixes):
        return "v20-rep-prefix"
    if 0xD8 <= opcode <= 0xDF and found.mod == 3:
        return "accepted-fpo1-register"
    if ((opcode == 0x8C and reg >= 4) or (opcode == 0x8E and reg in (1, 4, 5, 6, 7))
            or (opcode in (0xC6, 0xC7) and reg != 0)):
        return "undocumented-reg-field"
    if opcode in (0xD4, 0xD5) and found.second != 0x0A:
        return "accepted-d4d5-immediate"
    count = shift_count(case, found)
    if count is not None and count > 31:
        return "shift-count-above-31"
    if count == 0 and reg in (4, 5, 7):
        return "shift-count-0"
    if (opcode in (0x27, 0x2F) and regs["flags"] & AF and not regs["flags"] & CF
            and 0x9A <= regs["ax"] & 0xFF <= 0x9F):
        return "daa-af-high"
    if reg == 7 and ((opcode == 0xF6 and regs["ax"] == 0x8000
                      and operand(case, found, 1) == 0)
                     or (opcode == 0xF7 and regs["dx"] == 0x8000 and regs["ax"] == 0
                         and operand(case, found, 2) == 0)):
        return "idiv-min-by-zero"
    # Entries listed before the step plus the changed ones listed after it.
    ram_entries = len(case["initial"]["ram"]) + len(case["final"]["ram"])
    if is_string(opcode) and ram_entries > STRING_RAM_LIMIT:
        return "budget-string-ram"
    return None


def features(case, found):
    """The buckets a case fills."""
    before, after = case["initial"]["regs"], case["final"]["regs"]
    following = (before["ip"] + len(case["bytes"])) & 0xFFFF
    buckets = [
        ("prefix", any(prefix in SEGMENT_PREFIXES for prefix in found.prefixes)),
        ("mod", found.mod),
        ("taken", after.get("ip", before["ip"]) != following
         or after.get("cs", before["cs"]) != before["cs"]),
        ("flags", "flags" in after),
        ("memory", bool(case["final"]["ram"])),
    ]
    count = shift_count(case, found)
    if count is not None:
        width = 16 if found.opcode & 1 else 8
        buckets.append(("count", "0" if count == 0 else "1" if count == 1
                        else "middle" if count < width else "wide"))
    return set(buckets)


def must_include(cell):
    """Predicates that each need one selected case."""
    opcode, sub, form = cell
    if cell == (0xFF, 6, "reg"):
        return [lambda case, found: found.rm == 4]
    if opcode == 0x27:
        return [lambda case, found, af=af: bool(case["initial"]["regs"]["flags"] & AF) == af
                for af in (True, False)]
    if opcode in (0xF5, 0xF8, 0xF9):
        return [lambda case, found, cf=cf: bool(case["initial"]["regs"]["flags"] & CF) == cf
                for cf in (True, False)]
    if opcode == 0xC8:
        return [lambda case, found: case["bytes"][-1] == ENTER_KEPT_LEVEL]
    return []


def select(cell, admitted):
    """admitted holds (case, decoded) in idx order."""
    limit = 2 if 0xD8 <= cell[0] <= 0xDF else 8
    chosen, covered = {}, set()

    def take(index):
        chosen[index] = admitted[index]
        covered.update(features(*admitted[index]))

    for wanted in must_include(cell):
        index = next((i for i, item in enumerate(admitted) if wanted(*item)), None)
        if index is None:
            raise SystemExit(f"must-include case missing for cell {cell_name(cell)}")
        take(index)
    for index, item in enumerate(admitted):
        if len(chosen) >= limit:
            break
        if index not in chosen and not features(*item) <= covered:
            take(index)
    for index in range(len(admitted)):
        if len(chosen) >= limit:
            break
        if index not in chosen:
            take(index)
    return list(chosen.values())


# Flag bits the corpus metadata ignores but the project compares, one rule per row
# with its reason. A row applies to the opcodes and sub-opcodes it names (None
# means every reg value) and, when min_count is set, to a shift or rotate count at
# or above it. The mask register in tests/cpu-manifest.h lists every bit that is
# still ignored and must agree with this table.
COMPARE_RULES = (
    ("27 2F", None, OF, 0,
     "the V20 DAA and DAS OF follows the combined adjustment (22-RESEARCH, V20 data)"),
    ("08-0D 20-25 30-35 84-85 A8-A9", None, AF, 0,
     "AND, OR, XOR and TEST clear AF; the V20 data agrees"),
    ("F6-F7", (0,), AF, 0, "TEST clears AF; the V20 data agrees"),
    ("80-83", (1, 4, 6), AF, 0, "OR, AND and XOR clear AF; the V20 data agrees"),
    ("C0-C1 D0-D3", (4, 5, 7), OF | AF, 1,
     "shift OF and AF follow the V30MZ rule at every count from 1; the V20 data agrees"),
    ("C0-C1 D0-D3", (4, 5, 7), CF, 1,
     "CF is the last bit shifted out at every nonzero count (WSCpuTest)"),
    ("C0-C1 D0-D3", (0, 1, 2, 3), OF, 1,
     "rotate OF follows the formula at every nonzero count; at count zero the V20 "
     "leaves OF and the V30MZ rule is held by a hand vector"),
)
RULES = tuple((frozenset(opcodes(text)), subs, bits, minimum, why)
              for text, subs, bits, minimum, why in COMPARE_RULES)


def flags_mask(metadata, case, found):
    entry = metadata["opcodes"][f"{found.opcode:02X}"]
    if "reg" in entry:
        entry = entry["reg"][str(found.reg)]
    mask = entry.get("flags-mask", 0xFFFF)
    if type(mask) is not int:
        raise SystemExit("bad flags-mask in metadata")
    mask &= FLAG_BITS
    count = shift_count(case, found)
    for opcodes_, subs, bits, minimum, _ in RULES:
        if found.opcode not in opcodes_ or (subs is not None and found.reg not in subs):
            continue
        if minimum and not (count and count >= minimum):
            continue
        mask |= bits
    return mask


def flags_word_address(case, found, name):
    """Where the instruction stored the flags, or 0."""
    before, after = case["initial"]["regs"], case["final"]["regs"]
    sp = before["sp"]
    interrupted = after.get("sp", sp) == (sp - 6) & 0xFFFF
    pushed = found.opcode in (0x9C, 0xCC, 0xCD) or (interrupted and (
        found.opcode == 0xCE or found.opcode == 0x62
        or (found.opcode in (0xF6, 0xF7) and found.reg in (6, 7))))
    if not pushed:
        return 0
    offset = (sp - 2) & 0xFFFF
    address = ((before["ss"] << 4) + offset) & 0xFFFFF
    # The harness reads the word at two adjacent linear addresses.
    if offset == 0xFFFF or address == 0:
        raise SystemExit(f"{name}: stored flags word cannot be expressed")
    return address


def port_accesses(case, name):
    """The corpus records port accesses only in the bus cycles."""
    rows = case["cycles"]
    found = []
    for i, row in enumerate(rows):
        if not row[0] & 1 or row[7] not in ("IOR", "IOW"):
            continue
        for later in rows[i + 1:]:
            if later[0] & 1:
                raise SystemExit(f"{name}: port cycle without T3")
            if later[8] == "T3":
                break
        else:
            raise SystemExit(f"{name}: port cycle without T3")
        address, value = row[1], later[6]
        if not (in_range(address, 0x100000) and in_range(value, 0x100)):
            raise SystemExit(f"{name}: bad port cycle")
        found.append((int(row[7] == "IOW"), address & 0xFF, value))
    return found


def c_list(type_name, items):
    if not items:
        return "NULL,0"
    return f"(const {type_name}[]){{{','.join(items)}}},{len(items)}"


def render(metadata, stem, case, found):
    name = f"{stem}/{case['idx']}"
    before = case["initial"]["regs"]
    after = dict(before, **case["final"]["regs"])
    ram = dict(case["initial"]["ram"])
    at = ((before["cs"] << 4) + before["ip"]) & 0xFFFFF
    if ram.get(at) != case["bytes"][0]:
        raise SystemExit(f"{name}: instruction is not at CS:IP")
    states = ["{%s}" % ",".join(f"0x{regs[r]:x}" for r in REGISTERS)
              for regs in (before, after)]
    memory = [c_list("flat_byte", [f"{{0x{a:x},0x{v:x}}}" for a, v in case[state]["ram"]])
              for state in ("initial", "final")]
    ports = c_list("flat_port_access",
                   [f"{{{w},0x{p:x},0x{v:x}}}" for w, p, v in port_accesses(case, name)])
    return (f'{{"{name}",0x{flags_mask(metadata, case, found):x},{states[0]},{states[1]},'
            f"{memory[0]},{memory[1]},{ports},"
            f"0x{flags_word_address(case, found, name):x},0,0}},")


def read_digests(path):
    digests = {}
    for line in path.read_text(encoding="ascii").splitlines():
        match = re.fullmatch(r"([0-9a-f]{64})  (v1_native/[0-9A-Za-z.]+)", line)
        if not match or match[2] in digests:
            raise SystemExit(f"bad input digest line: {line!r:.100}")
        digests[match[2]] = match[1]
    return digests


def undocumented_file(stem):
    return (stem.startswith("0F") or stem in ("63", "66", "67", "D6", "F6.1", "F7.1", "FF.7")
            or re.fullmatch(r"(C[01]|D[0-3])\.6", stem) is not None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("corpus", type=Path, help="the v1_native directory")
    parser.add_argument("metadata", type=Path)
    parser.add_argument("--inputs", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--tally", type=Path, required=True)
    parser.add_argument("--write-inputs", action="store_true",
                        help="record the input digests instead of checking them")
    args = parser.parse_args()

    files = sorted(args.corpus.glob("*.json.gz"), key=lambda path: path.name)
    sources = {f"v1_native/{path.name}": path for path in files}
    sources[f"v1_native/{args.metadata.name}"] = args.metadata
    for path in files:
        if not re.fullmatch(r"[0-9A-F]{2}([0-9A-F]{2})?(\.[0-7])?\.json\.gz", path.name):
            raise SystemExit(f"unexpected input file name {path.name!r:.100}")
    expected = None
    if not args.write_inputs:
        expected = read_digests(args.inputs)
        for name in sorted(set(expected) ^ set(sources)):
            state = "missing" if name in expected else "extra"
            raise SystemExit(f"{state} input: {name}")
    digests = {}

    def read(name):
        data = sources[name].read_bytes()
        digests[name] = hashlib.sha256(data).hexdigest()
        if expected is not None and digests[name] != expected[name]:
            raise SystemExit(f"input digest differs: {name}")
        return data

    metadata = json.loads(read(f"v1_native/{args.metadata.name}"))

    lines, tally, chosen_counts = [], [], []
    totals = dict.fromkeys(("total", "admitted", "selected", *(c for c, _ in CLASSES)), 0)
    filled = set()
    for path in files:
        name = f"v1_native/{path.name}"
        stem = path.name.removesuffix(".json.gz")
        cases = json.loads(gzip.decompress(read(name)))
        for case in cases:
            check_case(case, stem)
        cases.sort(key=lambda case: case["idx"])
        if len({case["idx"] for case in cases}) != len(cases):
            raise SystemExit(f"repeated idx in {stem}")

        counts = dict.fromkeys(totals, 0)
        counts["total"] = len(cases)
        cells = {}
        kept_level = False
        for case in cases:
            if undocumented_file(stem):
                counts["undocumented-file"] += 1
                continue
            found = Decoded(case, stem)
            excluded = excluded_class(case, found)
            if not excluded and found.opcode == 0xC8 and case["bytes"][-1] > ENTER_LEVEL_LIMIT:
                if kept_level or case["bytes"][-1] != ENTER_KEPT_LEVEL:
                    excluded = "budget-enter-level"
                else:
                    kept_level = True
            if excluded:
                counts[excluded] += 1
                continue
            cell = found.cell()
            if cell not in DOCUMENTED:
                raise SystemExit(f"unclassified case {stem}/{case['idx']}")
            counts["admitted"] += 1
            cells.setdefault(cell, []).append((case, found))

        if counts["total"] != counts["admitted"] + sum(counts[c] for c, _ in CLASSES):
            raise SystemExit(f"tally does not add up for {name}")
        selected = []
        for cell, admitted in cells.items():
            filled.add(cell)
            selected.extend(select(cell, admitted))
        if selected:
            if not re.fullmatch(r"[0-9A-F]{2}(\.[0-7])?", stem):
                raise SystemExit(f"file stem cannot name a vector: {stem}")
            selected.sort(key=lambda item: item[0]["idx"])
            lines.extend(render(metadata, stem, case, found) for case, found in selected)
            chosen_counts.append(f"{stem}:{len(selected)}")
        counts["selected"] = len(selected)
        for key in totals:
            totals[key] += counts[key]
        tally.append(name + " " + " ".join(f"{key}={counts[key]}" for key in counts))

    for cell in sorted(DOCUMENTED - EXEMPT - filled, key=cell_name):
        raise SystemExit(f"documented cell has no case: {cell_name(cell)}")

    header = (f"/* Generated by tools/curate-cpu-vectors.py from SingleStepTests/v20 at\n"
              f" * {PIN[:12]}. MIT license: see LICENSE and README.md. */\n")
    output = header + "\n".join(lines) + "\n"
    if len(output) > BUDGET:
        raise SystemExit(f"output is {len(output)} bytes, over the budget of {BUDGET}")
    report = [f"# {name}: {reason}" for name, reason in CLASSES]
    report += tally
    report.append("TOTAL " + " ".join(f"{key}={value}" for key, value in totals.items()))

    if args.write_inputs:
        args.inputs.write_text(
            "".join(f"{digests[name]}  {name}\n" for name in sorted(digests)), encoding="ascii")
    args.out.write_text(output, encoding="ascii")
    args.tally.write_text("\n".join(report) + "\n", encoding="ascii")

    for key, value in totals.items():
        print(f"{key}: {value}")
    print("selected per source: " + " ".join(chosen_counts))
    print(f"vectors: {len(lines)}, output bytes: {len(output)}")


if __name__ == "__main__":
    main()
