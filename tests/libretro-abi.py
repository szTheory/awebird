"""Exercise the linked libretro artifact through frontend callbacks."""

import ctypes as c
import hashlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

from libretro_frontend import AvInfo, FACE_A, Frontend, SHOULDER_R, UP


def video_input(library, landscape, portrait, root):
    for rotates in (False, True):
        front = Frontend(library, root, rotates)
        for cart, initially_portrait in ((landscape, False), (portrait, True)):
            front.options[b"awebird_orientation"] = b"auto"
            assert front.load(cart), front.messages
            av = AvInfo()
            front.lib.retro_get_system_av_info(c.byref(av))
            assert av.timing.fps == 4000 / 53 and av.timing.sample_rate == 48000
            assert (av.geometry.width, av.geometry.height) == (
                (144, 224) if initially_portrait and not rotates else (224, 144))
            assert front.rotation == (1 if initially_portrait and rotates else 0)
            front.step((UP, FACE_A))
            front.expect_pixel(0, 40, 170)
            front.expect_pixel(39, 40, 170)
            front.expect_pixel(46, 40, 170)
            assert {-11520, 11520} <= set(front.sound[::2])
            front.options[b"awebird_orientation"] = b"landscape" if initially_portrait else b"portrait"
            front.changed = True
            front.step()
            front.expect_pixel(0, 40, 170)
            front.expect_pixel(39, 40, 255)
            front.expect_pixel(46, 40, 255)
            assert front.rotation == (1 if not initially_portrait and rotates else 0)
            assert front.reported_size == ((144, 224) if not initially_portrait and not rotates else (224, 144))
            front.step((UP,))
            front.expect_pixel(39, 40, 170)
            front.expect_pixel(46, 40, 255)
            front.step((FACE_A,))
            front.expect_pixel(39, 40, 255)
            front.expect_pixel(46, 40, 170)
            front.lib.retro_unload_game()
        front.close()


def save_session(library, cart, root, mode):
    front = Frontend(library, root, False)
    front.options[b"awebird_boot"] = b"firmware"
    if mode.startswith("refuse-"):
        assert not front.load(cart)
        assert any(mode[7:] in message for message in front.messages), front.messages
        front.close()
        return
    assert front.load(cart), front.messages
    for i in range(4):
        front.step((SHOULDER_R,) if i == 3 and mode == "write" else ())
    front.expect_pixel(73, 40, 255 if mode == "empty" else 170)
    if mode == "write":
        front.lib.retro_reset()
        for _ in range(4):
            front.step()
        front.expect_pixel(73, 40, 170)
    front.close()
    assert not front.messages, front.messages


def verify(library, landscape, portrait, sram, firmware):
    with tempfile.TemporaryDirectory(prefix="awebird-libretro-") as folder:
        root = Path(folder)
        video_input(library, landscape, portrait, root)
        front = Frontend(library, root, False)
        front.options[b"awebird_boot"] = b"firmware"
        assert not front.load(landscape)
        assert "awebird-aswan.bin" in front.messages[-1]
        front.close()
        if not firmware or firmware == ".":
            return
        shutil.copyfile(firmware, root / "awebird-aswan.bin")
        external = root / "unmarked-256k.ws"
        rom = bytearray(bytes(131072) + landscape.read_bytes())
        rom[0x30001:0x30008] = bytes(7)
        # Enter an authored stub at F000:0600 before the standard diagnostic.
        # This exercises the same opcode forms through Metis and the core ABI.
        boot_stub = bytes.fromhex(
            "33 c0"          # xor ax, ax
            " 8e d8"         # mov ds, ax
            " bc 00 3f"      # mov sp, 0x3f00
            " e8 05 00"      # call the subroutine after the far jump
            " ea 00 01 00 f0"  # jmp F000:0100, the original diagnostic
            " 8b 06 00 04"   # mov ax, [0x0400]
            " 9a 50 06 ff ef"  # call EFFF:0650, alias of F000:0640
            " c3"            # ret
        )
        far_subroutine = bytes.fromhex(
            "60 1e f8 83 c0 ff 1f 61"  # pusha, push ds, clc, add ax,-1, pop ds, popa
            " 8d 0e 01 00 f8 49 73 01 f1"  # lea cx,[1]; clc; dec cx; jnc skips an unsupported opcode
            " b8 01 00 d1 e0 3d 02 00"  # mov ax,1; shl ax,1; cmp ax,2
            " 76 01 f1"                  # jbe skips an unsupported opcode on success
            " ba c2 00 b8 fe ff ef"      # write FE and FF to adjacent ROM bank ports
            " 36 c7 06 24 04 34 12"  # mov word [ss:0x0424], 0x1234
            " c6 06 25 04 5a"       # mov byte [0x0425], 0x5a
            " a1 24 04"             # mov ax, [0x0424]
            " 3c 34 75 07"          # reject if AL is wrong
            " 8a c4 3c 5a 75 01"    # compare AH, reject if it is wrong
            " cb f1"                # retf or stop with an unsupported opcode
        )
        rom[0x30600:0x30600 + len(boot_stub)] = boot_stub
        rom[0x30640:0x30640 + len(far_subroutine)] = far_subroutine
        struct.pack_into("<H", rom, len(rom) - 15, 0x0600)
        rom[-6] = 1
        struct.pack_into("<H", rom, len(rom) - 2, sum(rom[:-2]) & 0xFFFF)
        external.write_bytes(rom)
        probe = Frontend(library, root, False)
        probe.options[b"awebird_boot"] = b"firmware"
        assert probe.load(external), probe.messages
        for _ in range(4):
            probe.step()
        probe.expect_pixel(0, 40, 170)
        probe.expect_pixel(8, 40, 170)
        probe.expect_pixel(9, 40, 51)
        probe.lib.retro_reset()
        for _ in range(4):
            probe.step()
        probe.expect_pixel(0, 40, 170)
        probe.close()
        def launch(mode):
            subprocess.run([sys.executable, "-B", __file__, "--sram", library, sram, root, mode],
                           check=True, timeout=20)
        launch("empty")
        launch("write")
        launch("read")
        identity = hashlib.sha256(sram.read_bytes())
        backing = root / (identity.hexdigest() + ".awb")
        original = backing.read_bytes()
        payload = original[76:]
        assert original[:12] == b"AWBSRAM1\x00\x00\x20\x00"
        assert original[12:44] == identity.digest() and original[44:76] == hashlib.sha256(payload).digest()
        assert payload[6] == 0x5A and payload[-1] == 0xA5
        corrupt = original[:-1] + b"\xFF"
        backing.write_bytes(corrupt)
        launch("refuse-checksum")
        assert backing.read_bytes() == corrupt
        backing.write_bytes(original[:12] + bytes(32) + original[44:])
        wrong = backing.read_bytes()
        launch("refuse-different cartridge")
        assert backing.read_bytes() == wrong


if __name__ == "__main__":
    if sys.argv[1] == "--sram":
        save_session(*(Path(arg) for arg in sys.argv[2:5]), sys.argv[5])
    else:
        verify(*(Path(arg) for arg in sys.argv[1:5]), sys.argv[5])
