"""Fail unless the generator, the Metis stub, the libretro host and CMake name the same rows.

usage: instruction-rows.py GENERATOR STUB_SOURCE LIBRETRO_HOST README [NEW_ROW ...]

The NEW_ROW arguments are the names CMake registered broken-cartridge tests for.
The README must state the row count as an English numeral in the sentence
"runs <numeral> instructions or behaviors".
The files are read as text, except the generator, whose ORDER tuple is loaded.
"""

import importlib.util
from pathlib import Path
import re
import sys

# The rows that predate the per-row broken-cartridge tests. They share one pair of tests.
LEGACY = ("cbw", "cwd", "xlat", "cmc", "stc", "sahf", "lahf", "in-ax-dx", "int3", "pushf", "popf", "int-n", "into", "rep", "lock", "trap")


# The screen holds 17 lines in each of two columns (18 tile rows, the first is blank).
MAX_ROWS = 34
NUMERALS = {25: "twenty-five", 26: "twenty-six", 27: "twenty-seven", 28: "twenty-eight", 29: "twenty-nine",
            30: "thirty", 31: "thirty-one", 32: "thirty-two", 33: "thirty-three", 34: "thirty-four"}


def quoted(text):
    return re.findall(r'"([^"]+)"', text)


def section(text, start, end, what):
    match = re.search(start + r"(.*?)" + end, text, re.S)
    if not match:
        sys.exit(f"instruction_rows: cannot find {what}")
    return match.group(1)


def number(text, pattern, what):
    match = re.search(pattern, text)
    if not match:
        sys.exit(f"instruction_rows: cannot find {what}")
    return int(match.group(1))


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    generator, stub, host, readme = (Path(argument) for argument in sys.argv[1:5])
    cmake_rows = sys.argv[5:]

    sys.path.insert(0, str(generator.parent))  # the generator imports wonderswan_rom
    spec = importlib.util.spec_from_file_location("generate_instructions", generator)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    order = tuple(module.ORDER)

    stub_text, host_text, generator_text = stub.read_text(), host.read_text(), generator.read_text()
    stub_rows = tuple(quoted(section(stub_text, r"rows\[\]\s*=\s*\{", r"\};", "the rows[] initializer in the stub")))
    host_rows = tuple(quoted(section(host_text, r"ROWS\s*=\s*\{name: position for position, name in enumerate\(", r"\)\)\}", "the ROWS tuple in the libretro host")))

    problems = []
    for owner, rows in (("Metis stub", stub_rows), ("libretro host", host_rows)):
        if rows != order:
            missing = [name for name in order if name not in rows]
            extra = [name for name in rows if name not in order]
            problems.append(f"{owner} rows differ from the generator ORDER: missing {missing}, extra {extra}, "
                            f"same set in another order: {sorted(rows) == sorted(order) and rows != order}")
    if len(order) > MAX_ROWS:
        problems.append(f"the generator ORDER has {len(order)} rows; the screen limit is {MAX_ROWS} (17 lines in each of two columns)")
    claimed = re.search(r"runs ([a-z-]+) instructions or behaviors", " ".join(readme.read_text().split()))
    if not claimed:
        problems.append("the README has no sentence 'runs <numeral> instructions or behaviors'")
    elif claimed.group(1) != NUMERALS.get(len(order)):
        problems.append(f"the README says {claimed.group(1)!r} instructions or behaviors; the generator has {len(order)} rows "
                        f"({NUMERALS.get(len(order), 'no numeral in this check')!r})")
    if len(set(order)) != len(order):
        problems.append("the generator ORDER repeats a row")
    for name in order:
        if len(name) > 8:
            problems.append(f"label {name!r} is longer than eight characters")

    if order[:len(LEGACY)] != LEGACY:
        problems.append("the first rows of ORDER are not the legacy rows in their order")
    new_rows = order[len(LEGACY):]
    if tuple(cmake_rows) != new_rows:
        problems.append(f"CMake instructions_new_rows {tuple(cmake_rows)} differ from the rows after the legacy ones {new_rows}")

    # One column rule and one status position, written the same way in all three readers.
    rule = {
        "generator": (generator_text, r"ROWS_PER_COLUMN\s*=\s*\(len\(ORDER\)\s*\+\s*1\)\s*//\s*2",
                      r"1 \+ position % ROWS_PER_COLUMN, position // ROWS_PER_COLUMN", r"1 \+ 14 \* column, 10 \+ 14 \* column"),
        "libretro host": (host_text, r"ROWS_PER_COLUMN\s*=\s*\(len\(ROWS\)\s*\+\s*1\)\s*//\s*2",
                          r"line, column = position % ROWS_PER_COLUMN, position // ROWS_PER_COLUMN",
                          r"8 \* \(1 \+ line\) \* WIDTH \+ 8 \* \(10 \+ 14 \* column\)"),
        "Metis stub": (stub_text, r"ROWS_PER_COLUMN\s*=\s*\(ROWS\s*\+\s*1\)\s*/\s*2",
                       r"line = position % ROWS_PER_COLUMN, column = position / ROWS_PER_COLUMN",
                       r"8u \* \(1 \+ line\) \* AWB_WIDTH \+ 8u \* \(10 \+ 14 \* column\)"),
    }
    for owner, (text, columns, split, position) in rule.items():
        for what, pattern in (("the ROWS_PER_COLUMN rule", columns), ("the column and line split", split), ("the status position", position)):
            if not re.search(pattern, text):
                problems.append(f"{owner} does not define {what} the shared way")

    frames = {}
    for owner, text, pattern in (("Metis stub", stub_text, r"RUN_FRAMES\s*=\s*(\d+)"), ("libretro host", host_text, r"^RUN_FRAMES\s*=\s*(\d+)")):
        match = re.search(pattern, text, re.M)
        frames[owner] = int(match.group(1)) if match else None
    if None in frames.values() or len(set(frames.values())) != 1:
        problems.append(f"RUN_FRAMES differs or is missing: {frames}")

    if problems:
        sys.exit("\n".join("instruction_rows: " + problem for problem in problems))
    print(f"instruction_rows: generator {len(order)} rows, Metis stub {len(stub_rows)}, libretro host {len(host_rows)}; "
          f"{len(cmake_rows)} new rows in CMake; {(len(order) + 1) // 2} rows in the first column")


if __name__ == "__main__":
    main()
