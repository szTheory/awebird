"""Round-trip a 32 KiB type-2 SRAM save through the libretro backing path."""

import hashlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

from libretro_frontend import Frontend


HEADER_SIZE = 76
EXTENT = 32768
# Distinct values the type-2 cart writes; 0x0006 mirrors 0x8006 under 32 KiB.
MARKERS = ((0x0006, 0x55), (0x1006, 0x22), (0x2006, 0x33), (0x7006, 0x44))


def backing_path(root, cart):
    return root / (hashlib.sha256(cart.read_bytes()).hexdigest() + ".awb")


def launch(library, firmware, cart, root, mode):
    subprocess.run([sys.executable, "-B", __file__, "--mode", mode, str(library),
                    str(firmware), str(cart), str(root)], check=True, timeout=60)


def run_mode(library, firmware, cart, root, mode):
    front = Frontend(library, root, False)
    try:
        front.options[b"awebird_boot"] = b"firmware"
        if mode == "wrong-extent":
            assert not front.load(cart)
            assert any("wrong extent" in message for message in front.messages), front.messages
            return
        if mode == "empty":
            assert not backing_path(root, cart).exists()
        assert front.load(cart), front.messages
        for _ in range(8):
            front.step()
        if mode == "reset":
            front.lib.retro_reset()
            for _ in range(4):
                front.step()
        assert not front.messages, front.messages
    finally:
        front.close()


def verify(library, firmware, cart):
    with tempfile.TemporaryDirectory(prefix="awebird-type2-") as folder:
        root = Path(folder)
        shutil.copyfile(firmware, root / "awebird-aswan.bin")

        # A first load with no backing at all.
        empty = root / "empty"
        empty.mkdir()
        shutil.copyfile(firmware, empty / "awebird-aswan.bin")
        launch(library, firmware, cart, empty, "empty")

        launch(library, firmware, cart, root, "write")
        backing = backing_path(root, cart)
        original = backing.read_bytes()
        assert len(original) == HEADER_SIZE + EXTENT, len(original)
        assert original[:8] == b"AWBSRAM1"
        assert original[8:12] == b"\x00\x00\x80\x00", original[8:12]
        payload = original[HEADER_SIZE:]
        for offset, expected in MARKERS:
            assert payload[offset] == expected, (offset, payload[offset], expected)

        # Seed a sentinel at an offset the guest never writes. The read and
        # reset arms only prove the 32 KiB payload was imported and preserved
        # if this byte survives; a fresh zeroed save drops it and rewrites the
        # file, so neither arm can pass vacuously.
        identity = hashlib.sha256(cart.read_bytes()).digest()
        seeded = bytearray(payload)
        seeded[0x7FFF] = 0xA5
        seeded_backing = struct.pack(">8sI32s32s", b"AWBSRAM1", EXTENT, identity,
                                     hashlib.sha256(seeded).digest()) + bytes(seeded)
        backing.write_bytes(seeded_backing)

        launch(library, firmware, cart, root, "read")
        assert backing.read_bytes() == seeded_backing
        assert backing.read_bytes()[HEADER_SIZE + 0x7FFF] == 0xA5

        launch(library, firmware, cart, root, "reset")
        assert backing.read_bytes() == seeded_backing
        assert backing.read_bytes()[HEADER_SIZE + 0x7FFF] == 0xA5

        # A valid 8 KiB backing for the same cart must be refused and preserved.
        wrong = root / "wrong"
        wrong.mkdir()
        shutil.copyfile(firmware, wrong / "awebird-aswan.bin")
        small = bytes(8192)
        refused = struct.pack(">8sI32s32s", b"AWBSRAM1", 8192, identity,
                              hashlib.sha256(small).digest()) + small
        target = backing_path(wrong, cart)
        target.write_bytes(refused)
        launch(library, firmware, cart, wrong, "wrong-extent")
        assert target.read_bytes() == refused


if __name__ == "__main__":
    if sys.argv[1] == "--mode":
        run_mode(Path(sys.argv[3]), Path(sys.argv[4]), Path(sys.argv[5]), Path(sys.argv[6]),
                 sys.argv[2])
    else:
        verify(*(Path(arg) for arg in sys.argv[1:4]))
