"""Replay Wondersnake's first level with one down turn and two controls."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

from libretro_frontend import FACE_A, SHOULDER_R, Frontend


FIXTURE_SHA = "732ed9ecc07d60917901c9a64599978c89dae0448e2fa68e1054e7f690d39015"
TITLE_SHA = "2b5c35ee2ea63979ca09f15cb7fcab94894d2ce371be3e522459f7a6cb434322"
IDLE_TITLE_SHA = "98425b021cb7881a97d514992db462cbf485ff68f7e785dc7fd66ddfc05b2f1a"
SNAKE_COLOR = b"\x77\xaa\xaa"
WIDTH, HEIGHT = 224, 144
DOWN = 5
ENTRY = ((390, 401), (450, 461))
TURN = (465, 490)
CAPTURES = {370: "title", 460: "level", 475: "before_turn", 490: "after_turn"}

# The pinned Beetle reference, sampled in the center of its unobstructed level.
START = ([105, 65, 118, 70], "853a6eb7014c0a50992d07cd9cb1c78ca377795ad264e17496076b86b2eaa3c9")
BEFORE = ([105, 65, 126, 70], "665f9ca9251ed94a8362f68b833b25ce89c32c9edd508f434232abc7f8f83435")
TURNED = ([105, 65, 126, 78], "bb82c4af677f4f1840a463ee1570da2f7c2049281d43362a294a230a25f11a08")
STRAIGHT = ([105, 65, 134, 70], "35340cf21e9c9180dd4b6b6d4b915c36557648d8b07c0263f68bbe6e72524bc8")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def rgb_raster(frame):
    width, height, pitch, raw = frame
    assert (width, height) == (WIDTH, HEIGHT) and pitch >= width * 4
    return b"".join(
        (pixel & 0xFFFFFF).to_bytes(3, "big")
        for y in range(height)
        for (pixel,) in struct.iter_unpack("=I", raw[y * pitch:y * pitch + width * 4])
    )


def pixel(raster, x, y):
    offset = (y * WIDTH + x) * 3
    return raster[offset:offset + 3]


def snake(raster):
    points = [(x, y) for y in range(58, 100) for x in range(90, 160)]
    mask = bytes(pixel(raster, x, y) == SNAKE_COLOR for x, y in points)
    lit = [point for point, present in zip(points, mask) if present]
    assert lit, "The playable scene must show the snake"
    xs, ys = zip(*lit)
    return [min(xs), min(ys), max(xs), max(ys)], digest(mask)


def capture(core, rom, root, mode, reference):
    options = {b"awebird_model": b"color", b"awebird_boot": b"firmware",
               b"wswan_gfx_colors": b"24bit"}
    front = Frontend(core, root, rotates=True, options=options)
    result = {}
    try:
        assert front.load(rom) and front.rotation == 0, front.messages
        for frame in range(1, max(CAPTURES) + 1):
            buttons = set()
            if mode != "idle" and any(start <= frame <= end for start, end in ENTRY):
                buttons.add(FACE_A if reference else SHOULDER_R)
            if mode == "turn" and TURN[0] <= frame <= TURN[1]:
                buttons.add(DOWN)
            if reference:
                # Beetle's audio batch size differs from AweBird's fixed cadence.
                front.frame = None
                front.controls = buttons
                front.lib.retro_run()
                assert front.frame is not None
            else:
                front.step(buttons)
            if frame in CAPTURES:
                result[CAPTURES[frame]] = rgb_raster(front.frame)
        return result
    finally:
        front.close()


def capture_native(consumer, rom, sphinx, mode):
    commands = []
    for frame in range(1, max(CAPTURES) + 1):
        buttons = 0
        if mode != "idle" and any(start <= frame <= end for start, end in ENTRY):
            buttons |= 1 << 10  # Guest A
        if mode == "turn" and TURN[0] <= frame <= TURN[1]:
            buttons |= 1 << 6   # Guest X3
        commands.append(f"{buttons} {int(frame in CAPTURES)}\n")
    completed = subprocess.run(
        [consumer, "replay", rom, sphinx], input="".join(commands).encode(),
        stdout=subprocess.PIPE, check=True, timeout=60,
    )
    extent = WIDTH * HEIGHT * 3
    assert len(completed.stdout) == len(CAPTURES) * extent
    return {name: completed.stdout[i * extent:(i + 1) * extent]
            for i, name in enumerate(CAPTURES.values())}


def capture_libretro_runs(core, rom, sphinx, reference):
    with tempfile.TemporaryDirectory(prefix="awebird-wondersnake-replay-") as temp:
        root = Path(temp)
        if sphinx:
            shutil.copyfile(sphinx, root / "awebird-sphinx.bin")
        return [capture(core, rom, root, mode, reference)
                for mode in ("turn", "turn", "straight", "idle")]


def run(core, rom, sphinx, reference, capture_dir, native=False):
    core = core.resolve()
    cart_sha = digest(rom.read_bytes())
    assert cart_sha == FIXTURE_SHA, "Expected the pinned Wondersnake source build"
    if native:
        turned, repeated, straight, idle = (
            capture_native(core, rom, sphinx, mode)
            for mode in ("turn", "turn", "straight", "idle")
        )
    else:
        turned, repeated, straight, idle = capture_libretro_runs(core, rom, sphinx, reference)
    assert turned == repeated, "Cold-boot runs diverged"

    assert digest(turned["title"]) == TITLE_SHA, "Wondersnake title did not appear"
    assert digest(idle["after_turn"]) == IDLE_TITLE_SHA, "No-input run did not stay on the title"
    assert pixel(turned["level"], 29, 28) == b"\xff\0\0", "Expected red pickup in level 1"
    assert all(turned[key] == straight[key] for key in ("title", "level", "before_turn"))
    landmarks = {
        "Level 1": (snake(turned["level"]), START),
        "Before direction input takes effect": (snake(turned["before_turn"]), BEFORE),
        "Pressed down": (snake(turned["after_turn"]), TURNED),
        "Omitted down": (snake(straight["after_turn"]), STRAIGHT),
    }
    for name, (observed, expected) in landmarks.items():
        assert observed == expected, (name, observed, expected)

    scenes = {**turned, "straight": straight["after_turn"], "idle_title": idle["after_turn"]}
    if capture_dir:
        capture_dir.mkdir(parents=True, exist_ok=True)
        for name, raster in scenes.items():
            (capture_dir / f"{name}.ppm").write_bytes(f"P6\n{WIDTH} {HEIGHT}\n255\n".encode() + raster)
    return {
        "cart_sha256": cart_sha,
        ("consumer_sha256" if native else "core_sha256"): digest(core.read_bytes()),
        "sphinx_sha256": digest(sphinx.read_bytes()) if sphinx else None,
        "entry_frames": ENTRY, "down_frames": TURN, "capture_frames": CAPTURES,
        "rgb_sha256": {name: digest(raster) for name, raster in scenes.items()},
        "snake_bounds_and_mask": {name: observed for name, (observed, _) in landmarks.items()},
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("core", type=Path, help="Libretro core or installed native consumer")
    parser.add_argument("rom", type=Path)
    boot = parser.add_mutually_exclusive_group(required=True)
    boot.add_argument("--sphinx", type=Path, help="Stock SPHINX Metis for AweBird")
    boot.add_argument("--reference", action="store_true", help="Beetle WonderSwan cartridge startup")
    parser.add_argument("--capture-dir", type=Path)
    parser.add_argument("--native", action="store_true", help="Run the installed RGB24 consumer")
    args = parser.parse_args()
    if args.native and not args.sphinx:
        parser.error("--native requires --sphinx")
    print(json.dumps(run(**vars(args)), indent=2, sort_keys=True))
