"""Qualify an independent WonderSwan cartridge through the linked libretro core."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import tempfile

from libretro_frontend import Frontend, SHOULDER_R, monochrome_raster

WIDTH, HEIGHT = 224, 144
LAUNCH_FRAME, PLAY_FRAME, FRAMES = 20, 60, 72
METIS = "7a091071403e97679c8a274441403194f666c9829e95f0e7940220d1f518ad45"
CART = "d614d567f37a14ce9320f7d1e01b37440ab890d90f212653309d974c4ed80ff0"
LAUNCHER = "1a7cff5ccd4d105b4d165f3c1815390c119fa941d5240d0074bd9fdcbf54ea2a"
ARROW_START = "31f7567249749c193d7f15a25a5f81bde05d81c59d247dcc735b32b6c3aac646"
ARROW_MOVED = "f7b8fbebf26c23013454a2a311c4250fc4729388c461d57a5e764d203e2d2e92"


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def replay(core, firmware, cart, presses):
    with tempfile.TemporaryDirectory(prefix="awebird-chips1-replay-") as folder:
        system = Path(folder)
        shutil.copyfile(firmware, system / "awebird-aswan.bin")
        host = Frontend(core, system, False)
        host.options[b"awebird_boot"] = b"firmware"
        try:
            require(host.load(cart), host.messages)
            frames = []
            for frame in range(1, FRAMES + 1):
                host.step((SHOULDER_R,) if frame in presses else ())
                frames.append(monochrome_raster(host.frame, WIDTH, HEIGHT))
            require(not host.messages, host.messages)
            return frames
        finally:
            host.close()


def begins_stable(frames, expected_digest, after, before):
    expected = next((frame for frame in frames[after:before] if digest(frame) == expected_digest), None)
    require(expected is not None, f"Expected scene was missing between frames {after + 1} and {before}")
    first = frames.index(expected, after, before)
    require(all(frame == expected for frame in frames[first:before]), "Expected scene was unstable")
    return first + 1


def arrow(x, y):
    return {
        (y + row * 2 + dy) * WIDTH + x + column * 2 + dx
        for row, shape in enumerate(("..#..", ".###.", "#####", "..#..", "..#.."))
        for column, point in enumerate(shape) if point == "#"
        for dy in range(2) for dx in range(2)
    }


def verify(core, firmware, cart, capture_dir):
    require(digest(firmware.read_bytes()) == METIS, "Expected pinned stock Metis")
    require(digest(cart.read_bytes()) == CART, "Expected pinned Chips1 Arrow Test")
    presses = (LAUNCH_FRAME, PLAY_FRAME)
    scripted = replay(core, firmware, cart, presses)
    require(scripted == replay(core, firmware, cart, presses), "Scripted cold boots diverged")
    idle = replay(core, firmware, cart, (LAUNCH_FRAME,))
    require(scripted[:PLAY_FRAME - 1] == idle[:PLAY_FRAME - 1], "Replay diverged before the play action")
    launcher = begins_stable(scripted, LAUNCHER, 0, LAUNCH_FRAME - 1)
    start = begins_stable(scripted, ARROW_START, LAUNCH_FRAME - 1, PLAY_FRAME - 1)
    moved = begins_stable(scripted, ARROW_MOVED, PLAY_FRAME - 1, FRAMES)
    require(idle[start - 1:] == [scripted[start - 1]] * (FRAMES - start + 1),
            "The arrow moved in the matched idle run")
    before, after = scripted[start - 1], scripted[moved - 1]
    changed = {index for index, pair in enumerate(zip(before, after)) if pair[0] != pair[1]}
    require(changed == arrow(48, 40) | arrow(104, 66),
            "The arrow did not move between the two reference positions")

    report = {
        "core_sha256": digest(core.read_bytes()),
        "metis_sha256": METIS,
        "cart_sha256": CART,
        "first_video_frame": 1,
        "first_video_sha256": digest(scripted[0]),
        "first_complete_launcher_frame": launcher,
        "launcher_sha256": LAUNCHER,
        "launch_button_frame": LAUNCH_FRAME,
        "initial_arrow_frame": start,
        "initial_arrow_sha256": ARROW_START,
        "play_button_frame": PLAY_FRAME,
        "moved_arrow_frame": moved,
        "moved_arrow_sha256": ARROW_MOVED,
        "changed_pixels": len(changed),
        "matching_scripted_runs": True,
        "idle_arrow_stayed_in_place": True,
    }
    output = json.dumps(report, indent=2) + "\n"
    if capture_dir:
        capture_dir.mkdir(parents=True, exist_ok=True)
        for name, number in (("first-video", 1), ("launcher", launcher),
                             ("arrow-start", start), ("arrow-moved", moved)):
            pixels = scripted[number - 1]
            (capture_dir / f"{name}.pgm").write_bytes(f"P5\n{WIDTH} {HEIGHT}\n255\n".encode() + pixels)
        (capture_dir / "replay.json").write_text(output)
    print(output, end="")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("core", type=Path)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("cart", type=Path)
    parser.add_argument("--capture-dir", type=Path)
    args = parser.parse_args()
    verify(args.core, args.firmware, args.cart, args.capture_dir)
