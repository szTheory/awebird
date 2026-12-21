"""Minimal callback frontend for the linked libretro core tests."""

import ctypes as c
import struct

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


def monochrome_raster(frame, width, height):
    actual_width, actual_height, pitch, raw = frame
    if (actual_width, actual_height) != (width, height) or pitch < width * 4:
        raise AssertionError(f"Unexpected video dimensions or pitch: {frame[:3]}")
    gray = bytearray()
    for y in range(height):
        row = raw[y * pitch:y * pitch + width * 4]
        for (pixel,) in struct.iter_unpack("=I", row):
            shade = pixel & 255
            if (pixel & 0xFFFFFF) != shade * 0x010101:
                raise AssertionError(f"Unexpected XRGB8888 color: {pixel:#x}")
            gray.append(shade)
    return bytes(gray)


class Frontend:
    def __init__(self, library, root, rotates, *, options=None):
        self.lib = c.CDLL(str(library))
        self.location = bytes(root)
        self.rotates = rotates
        self.rotation = 0
        self.options = {b"awebird_boot": b"direct", b"awebird_orientation": b"auto"}
        if options:
            self.options.update(options)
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

    def step_raw(self, buttons=()):
        """Run one frame without asserting what the core delivered.

        Returns (frame, sound, polled_delta, new_messages) so a tolerant
        caller can classify a refusal, a short batch or a stop.
        """
        self.frame = self.sound = None
        self.controls = set(buttons)
        before = self.polled
        mark = len(self.messages)
        self.lib.retro_run()
        return self.frame, self.sound, self.polled - before, tuple(self.messages[mark:])

    def step(self, buttons=()):
        frame, sound, polled, _new = self.step_raw(buttons)
        assert frame is not None and sound is not None, self.messages
        assert len(sound) == 1272 and polled == 1

    def expect_pixel(self, x, y, gray):
        width, height, pitch, raw = self.frame
        assert (width, height) == self.reported_size
        if width == 144:
            x, y = y, 223 - x
        actual = struct.unpack_from("=I", raw, y * pitch + x * 4)[0]
        assert actual == gray * 0x010101, (x, y, actual, gray)

    def close(self):
        self.lib.retro_deinit()
