"""Cold-boot the authored Color diagnostic with stock Metis SPHINX."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import tempfile

from libretro_frontend import Frontend


WIDTH, HEIGHT = 224, 144
BACKGROUND = 0x112233
COLORS = (0x224466, 0xFF0000, 0x00FF00, 0x0000FF)


def expect_scene(front, rotated=False):
    width, height, pitch, raw = front.frame
    assert (width, height) == ((HEIGHT, WIDTH) if rotated else (WIDTH, HEIGHT))
    assert pitch >= width * 4
    for y in range(HEIGHT):
        for x in range(WIDTH):
            sx, sy = (y, WIDTH - 1 - x) if rotated else (x, y)
            actual = struct.unpack_from("=I", raw, sy * pitch + sx * 4)[0]
            # The two bitplanes in even rows encode [0,1,3,2] twice.
            # Odd rows invert both bits. Pixels outside the tile use palette 0.
            expected = COLORS[(0, 1, 3, 2)[x % 4] ^ (3 if y % 2 else 0)] \
                if x < 8 and y < 8 else BACKGROUND
            assert actual == expected, (x, y, hex(actual), hex(expected))
    return hashlib.sha256(raw).hexdigest()


def run(core, aswan, sphinx, cart):
    with tempfile.TemporaryDirectory(prefix="awebird-color-") as temp:
        root = Path(temp)
        shutil.copyfile(aswan, root / "awebird-aswan.bin")
        front = Frontend(core, root, rotates=False)
        try:
            front.options[b"awebird_boot"] = b"firmware"
            assert not front.load(cart)
            assert "requires a different hardware profile" in front.messages[-1]

            front.options[b"awebird_model"] = b"color"
            assert not front.load(cart)
            assert "awebird-sphinx.bin" in front.messages[-1]
            shutil.copyfile(aswan, root / "awebird-sphinx.bin")
            assert not front.load(cart)
            assert "8 KiB" in front.messages[-1]
            shutil.copyfile(sphinx, root / "awebird-sphinx.bin")
            front.options[b"awebird_boot"] = b"direct"
            assert not front.load(cart)
            assert "requires the firmware boot path" in front.messages[-1]

            front.options[b"awebird_boot"] = b"firmware"
            assert front.load(cart), front.messages
            for _ in range(4):
                front.step()
            first = expect_scene(front)
            front.lib.retro_reset()
            for _ in range(4):
                front.step()
            assert expect_scene(front) == first
            front.options[b"awebird_orientation"] = b"portrait"
            front.changed = True
            front.step()
            rotated = expect_scene(front, rotated=True)
            front.lib.retro_unload_game()
            front.options[b"awebird_model"] = b"original"
            assert not front.load(cart)
            assert "requires a different hardware profile" in front.messages[-1]
            return {"scene": first, "rotated_scene": rotated}
        finally:
            front.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("core", "aswan", "sphinx", "cart"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    print(json.dumps(run(**vars(args)), sort_keys=True))
