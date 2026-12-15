"""Boot the instruction cartridge through libretro and read one result per row."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import sys
import tempfile

from libretro_frontend import Frontend, monochrome_raster

WIDTH, HEIGHT = 224, 144
RUN_FRAMES = 24
METIS_SHA256 = "7a091071403e97679c8a274441403194f666c9829e95f0e7940220d1f518ad45"
# Screen order and the two-column layout are fixed by tools/generate-instructions.py.
ROWS = {name: position for position, name in enumerate(
    ("cbw", "cwd", "xlat", "cmc", "stc", "sahf", "lahf", "in-ax-dx", "int3", "pushf", "popf", "int-n", "into", "rep", "lock", "trap",
     "das", "aaa", "aas", "aam", "aad",
     "div", "idiv", "div-err", "bound",
     "push-sp", "pop-rm", "enter", "ins", "outs", "alu-imm", "wait", "fpo"))}
ROWS_PER_COLUMN = (len(ROWS) + 1) // 2


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def digest_file(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def boot(core, firmware, cart):
    with tempfile.TemporaryDirectory(prefix="awebird-instructions-") as folder:
        root = Path(folder)
        shutil.copyfile(firmware, root / "awebird-aswan.bin")
        frontend = Frontend(core, root, False, options={b"awebird_boot": b"firmware"})
        try:
            require(frontend.load(cart), frontend.messages)
            for _ in range(RUN_FRAMES):
                frontend.step()
            require(not frontend.messages, frontend.messages)
            return monochrome_raster(frontend.frame, WIDTH, HEIGHT)
        finally:
            frontend.close()


def read_row(pixels, position):
    """PASS is drawn in palette 0 and FAIL in the reversed palette 1."""
    line, column = position % ROWS_PER_COLUMN, position // ROWS_PER_COLUMN
    at = 8 * (1 + line) * WIDTH + 8 * (10 + 14 * column)
    return {(255, 0): "PASS", (0, 255): "FAIL"}.get((pixels[at], pixels[at + 1]), "nothing")


def check_rows(pixels, broken_row=None):
    """Every row must pass, except broken_row, which must fail."""
    statuses = {name: read_row(pixels, position) for name, position in ROWS.items()}
    problems = []
    for name, actual in statuses.items():
        wanted = "FAIL" if name == broken_row else "PASS"
        if actual != wanted:
            problems.append(f"libretro_instructions: row {name} expected {wanted} got {actual}")
    return statuses, problems


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("core", "firmware", "cart", "broken_cart"):
        parser.add_argument(name, type=Path)
    parser.add_argument("broken_row", choices=sorted(ROWS))
    parser.add_argument("--capture-dir", type=Path)
    parser.add_argument("--commit")
    args = parser.parse_args()
    if bool(args.capture_dir) != bool(args.commit):
        parser.error("--capture-dir and --commit go together")

    require(digest_file(args.firmware) == METIS_SHA256,
            "Expected the pinned stock Metis ASWAN firmware")
    good = boot(args.core, args.firmware, args.cart)
    statuses, problems = check_rows(good)
    broken = boot(args.core, args.firmware, args.broken_cart)
    problems += check_rows(broken, args.broken_row)[1]
    if problems:
        sys.exit("\n".join(problems))

    if args.capture_dir:
        report = {
            "host": "libretro",
            "commit": args.commit,
            "core_sha256": digest_file(args.core),
            "firmware_sha256": METIS_SHA256,
            "cart_sha256": digest_file(args.cart),
            "frame_sha256": hashlib.sha256(good).hexdigest(),
            "rows": statuses,
        }
        args.capture_dir.mkdir(parents=True, exist_ok=True)
        (args.capture_dir / "libretro.pgm").write_bytes(
            f"P5\n{WIDTH} {HEIGHT}\n255\n".encode() + good)
        (args.capture_dir / "libretro.json").write_text(json.dumps(report, indent=2) + "\n")
    for name, status in statuses.items():
        broken_status = "FAIL" if name == args.broken_row else "PASS"
        print(f"libretro_instructions: row {name} {status}; broken cart {broken_status}")


if __name__ == "__main__":
    main()
