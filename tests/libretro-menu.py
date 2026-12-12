"""Cold-boot the authored menu through libretro and verify the visible replay."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import tempfile

from libretro_frontend import Frontend, SHOULDER_R

WIDTH, HEIGHT = 224, 144
INPUT_FRAME = 13  # One-based retro_run call number.
RUN_FRAMES = 24
METIS_SHA256 = "7a091071403e97679c8a274441403194f666c9829e95f0e7940220d1f518ad45"
# Hashes of the reviewed 224 x 144 grayscale rasters, with no row padding.
MENU_SHA256 = "64145ac061b39895f11b75b2309ae80b79141497de552f407abe7e5157e46b2c"
READY_SHA256 = "b762545f31097f96c10846437633c00c08336ffb3b87ac3d214a151aef51d32c"


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def grayscale(frame):
    width, height, pitch, raw = frame
    require((width, height) == (WIDTH, HEIGHT) and pitch >= width * 4,
            f"Unexpected video dimensions or pitch: {frame[:3]}")
    gray = bytearray()
    for y in range(height):
        row = raw[y * pitch:y * pitch + width * 4]
        for (pixel,) in struct.iter_unpack("=I", row):
            shade = pixel & 255
            require(pixel == shade * 0x010101, f"Unexpected XRGB8888 value: {pixel:#x}")
            gray.append(shade)
    return bytes(gray)


def replay(core, firmware, cart, press):
    with tempfile.TemporaryDirectory(prefix="awebird-menu-") as folder:
        root = Path(folder)
        shutil.copyfile(firmware, root / "awebird-aswan.bin")
        frontend = Frontend(core, root, False)
        frontend.options[b"awebird_boot"] = b"firmware"
        try:
            require(frontend.load(cart), frontend.messages)
            frames = []
            for frame in range(1, RUN_FRAMES + 1):
                buttons = (SHOULDER_R,) if press and frame == INPUT_FRAME else ()
                frontend.step(buttons)
                frames.append(grayscale(frontend.frame))
            require(not frontend.messages, frontend.messages)
            return frames
        finally:
            frontend.close()


def digest_file(path):
    return sha256(path.read_bytes())


def verify(core, firmware, cart, capture_dir):
    require(digest_file(firmware) == METIS_SHA256, "Expected the pinned stock Metis ASWAN firmware")
    scripted = replay(core, firmware, cart, True)
    idle = replay(core, firmware, cart, False)
    require(scripted == replay(core, firmware, cart, True), "Scripted cold boots diverged")
    require(scripted[:INPUT_FRAME - 1] == idle[:INPUT_FRAME - 1], "Boot diverged before input")
    timeline = [sha256(frame) for frame in scripted]
    require(MENU_SHA256 in timeline[:INPUT_FRAME - 1], "No complete menu before the button press")
    menu = timeline.index(MENU_SHA256) + 1
    require(all(sha256(frame) == MENU_SHA256 for frame in idle[menu - 1:]),
            "Idle session left the menu")
    # The guest selects its new tile map in VBlank, after this frame was drawn.
    ready = INPUT_FRAME + 1
    require(timeline[menu - 1:ready - 1] == [MENU_SHA256] * (ready - menu),
            "Scripted session showed an unexpected intervening scene")
    require(timeline[ready - 1:] == [READY_SHA256] * (RUN_FRAMES - ready + 1),
            "Guest A did not bring up and retain READY one frame after the press")

    report = {
        "core_sha256": digest_file(core),
        "metis_sha256": METIS_SHA256,
        "cart_sha256": digest_file(cart),
        "first_video_frame": 1,
        "first_video_raster_sha256": timeline[0],
        "first_menu_frame": menu,
        "menu_raster_sha256": MENU_SHA256,
        "guest_a_via_libretro_r_frame": INPUT_FRAME,
        "first_ready_frame": ready,
        "ready_raster_sha256": READY_SHA256,
        "frames_per_run": RUN_FRAMES,
        "idle_stayed_at_menu": True,
        "scripted_replays_match": True,
    }
    evidence = json.dumps(report, indent=2) + "\n"
    if capture_dir:
        capture_dir.mkdir(parents=True, exist_ok=True)
        for name, pixels in (("first-video", scripted[0]), ("menu", scripted[menu - 1]),
                             ("ready", scripted[ready - 1])):
            (capture_dir / f"{name}.pgm").write_bytes(f"P5\n{WIDTH} {HEIGHT}\n255\n".encode() + pixels)
        (capture_dir / "replay.json").write_text(evidence)
    print(evidence, end="")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("core", type=Path)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("cart", type=Path)
    parser.add_argument("--capture-dir", type=Path)
    args = parser.parse_args()
    verify(args.core, args.firmware, args.cart, args.capture_dir)
