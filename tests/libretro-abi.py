"""Exercise the linked libretro artifact through frontend callbacks."""

import ctypes as c
import hashlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

SET_ROTATION, SET_MESSAGE, GET_SYSTEM_DIRECTORY, SET_PIXEL_FORMAT = 1, 6, 9, 10
GET_VARIABLE, SET_VARIABLES, GET_VARIABLE_UPDATE, GET_SAVE_DIRECTORY, SET_GEOMETRY = 15, 16, 17, 31, 37
UP, FACE_A, SHOULDER_R = 4, 8, 11


class Game(c.Structure):
    _fields_ = [("path", c.c_char_p), ("data", c.c_void_p), ("size", c.c_size_t), ("meta", c.c_char_p)]


class Variable(c.Structure):
    _fields_ = [("key", c.c_char_p), ("value", c.c_char_p)]


class Message(c.Structure):
    _fields_ = [("text", c.c_char_p), ("frames", c.c_uint)]


class Geometry(c.Structure):
    _fields_ = [(key, c.c_uint) for key in ("width", "height", "max_width", "max_height")] + [
        ("aspect", c.c_float)]


class Timing(c.Structure):
    _fields_ = [("fps", c.c_double), ("sample_rate", c.c_double)]


class AvInfo(c.Structure):
    _fields_ = [("geometry", Geometry), ("timing", Timing)]


def value(address, kind):
    return c.cast(address, c.POINTER(kind)).contents


class Frontend:
    def __init__(self, library, root, rotates):
        self.lib = c.CDLL(str(library))
        self.location = bytes(root)
        self.rotates = rotates
        self.rotation = 0
        self.options = {b"awebird_boot": b"direct", b"awebird_orientation": b"auto"}
        self.changed = False
        self.controls = set()
        self.messages = []
        self.frame = None
        self.sound = None
        self.reported_size = None
        self.polled = 0
        self.bind("retro_set_environment", c.c_bool, (c.c_uint, c.c_void_p), self.environment)
        self.bind("retro_set_video_refresh", None,
                  (c.c_void_p, c.c_uint, c.c_uint, c.c_size_t), self.receive_frame)
        self.bind("retro_set_audio_sample_batch", c.c_size_t,
                  (c.POINTER(c.c_int16), c.c_size_t), self.receive_audio)
        self.bind("retro_set_input_poll", None, (), self.poll)
        self.bind("retro_set_input_state", c.c_int16, (c.c_uint,) * 4, self.input)
        self.lib.retro_load_game.argtypes = [c.POINTER(Game)]
        self.lib.retro_load_game.restype = c.c_bool
        self.lib.retro_get_system_av_info.argtypes = [c.POINTER(AvInfo)]
        assert self.lib.retro_api_version() == 1
        self.lib.retro_init()

    def bind(self, name, result, args, callback):
        wrapped = c.CFUNCTYPE(result, *args)(callback)
        setattr(self, name, wrapped)
        function = getattr(self.lib, name)
        function.argtypes = [type(wrapped)]
        function.restype = None
        function(wrapped)

    def environment(self, command, data):
        if command == SET_PIXEL_FORMAT:
            return value(data, c.c_int).value == 1  # XRGB8888
        if command == SET_ROTATION:
            if self.rotates:
                self.rotation = value(data, c.c_uint).value
            return self.rotates
        if command == SET_GEOMETRY:
            geometry = value(data, Geometry)
            self.reported_size = (geometry.width, geometry.height)
            return True
        if command == SET_VARIABLES:
            return True
        if command == GET_VARIABLE_UPDATE:
            value(data, c.c_bool).value = self.changed
            self.changed = False
            return True
        if command == GET_VARIABLE:
            variable = value(data, Variable)
            variable.value = self.options.get(variable.key)
            return variable.value is not None
        if command in (GET_SYSTEM_DIRECTORY, GET_SAVE_DIRECTORY):
            value(data, c.c_char_p).value = self.location
            return True
        if command == SET_MESSAGE:
            self.messages.append(value(data, Message).text.decode())
            return True
        return False

    def receive_frame(self, pixels, width, height, pitch):
        raw = c.string_at(pixels, pitch * height)
        self.frame = (width, height, pitch, raw)

    def receive_audio(self, pcm, frames):
        self.sound = tuple(pcm[:frames * 2])
        return frames

    def poll(self):
        self.polled += 1

    def input(self, port, device, index, button):
        return int(port == 0 and device == 1 and index == 0 and button in self.controls)

    def load(self, cart):
        data = cart.read_bytes()
        span = c.create_string_buffer(data)
        game = Game(bytes(cart), c.cast(span, c.c_void_p), len(data), None)
        return self.lib.retro_load_game(c.byref(game))

    def step(self, buttons=()):
        self.frame = self.sound = None
        self.controls = set(buttons)
        before = self.polled
        self.lib.retro_run()
        assert self.frame is not None and self.sound is not None, self.messages
        assert len(self.sound) == 1272 and self.polled == before + 1

    def expect_pixel(self, x, y, gray):
        width, height, pitch, raw = self.frame
        assert (width, height) == self.reported_size
        if width == 144:
            x, y = y, 223 - x
        actual = struct.unpack_from("=I", raw, y * pitch + x * 4)[0]
        assert actual == gray * 0x010101, (x, y, actual, gray)

    def close(self):
        self.lib.retro_deinit()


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
            " 8d 0e 01 00 f8 49 73 01 62"  # lea cx,[1]; clc; dec cx; jnc skips BOUND
            " b8 01 00 d1 e0 3d 02 00"  # mov ax,1; shl ax,1; cmp ax,2
            " 76 01 62"                  # jbe skips an unsupported opcode on success
            " ba c2 00 b8 fe ff ef"      # write FE and FF to adjacent ROM bank ports
            " 36 c7 06 24 04 34 12"  # mov word [ss:0x0424], 0x1234
            " c6 06 25 04 5a"       # mov byte [0x0425], 0x5a
            " a1 24 04"             # mov ax, [0x0424]
            " 3c 34 75 07"          # reject if AL is wrong
            " 8a c4 3c 5a 75 01"    # compare AH, reject if it is wrong
            " cb 62"                # retf or stop with an unsupported opcode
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
            subprocess.run([sys.executable, __file__, "--sram", library, sram, root, mode],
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
