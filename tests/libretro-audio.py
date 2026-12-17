"""Compare authored wavetable, noise and voice output at the libretro callback."""

from pathlib import Path
import sys
import tempfile

from libretro_frontend import AvInfo, Frontend

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from wonderswan_rom import Program, cartridge


def fixture(mode, route, *, detect=False, loud=None):
    p = Program()
    p.ds(0)
    p.out(0x8F, 0x50)
    nibbles = (1, 3, 9, 15) if loud is None else (loud,) * 4
    volumes = (0, 0x21, 0x13, 0x11) if loud is None else (0xFF,) * 4
    for channel, nibble in enumerate(nibbles):
        p.out(0x88 + channel, volumes[channel])
        for offset in range(0, 16, 2):
            p.store(0x1400 + channel * 16 + offset, nibble * 0x1111)
    if mode & 0x20:
        p.out(0x89, 0xC0)
        p.out(0x94, 6)  # Full left, half right.
    if mode & 0x80:
        p.out(0x86, 0)
        p.out(0x87, 7)  # Noise clock every 256 CPU clocks.
        p.out(0x8E, 0x18)
    if detect:
        p.out(0x91, 0x81)  # Guest writes cannot assert accessory presence.
        p.emit(0xE4, 0x91, 0xA8, 0x80, 0x74, 4)  # Skip headphone route if disconnected.
        p.out(0x91, 8)
    else:
        p.out(0x91, route)
    p.out(0x90, mode)
    p.emit(0xF4)
    return cartridge(p, b"AWBDIAG1")


def capture(library, root, mode, route, *, detect=False, connected=False, loud=None):
    cart = root / "audio.ws"
    cart.write_bytes(fixture(mode, route, detect=detect, loud=loud))
    front = Frontend(library, root, False, options={
        b"awebird_headphones": b"connected" if connected else b"disconnected",
    })
    try:
        assert front.load(cart), front.messages
        front.step()
        front.step()
        samples = tuple(zip(front.sound[::2], front.sound[1::2]))
        if detect:
            front.lib.retro_reset()
            front.step()
            front.step()
            assert samples == tuple(zip(front.sound[::2], front.sound[1::2]))
        assert not front.messages
        return samples
    finally:
        front.close()


def paced(library, root, rate, calls, *, reset=False):
    """Returns the declared frame rate and every sample submitted over some calls."""
    cart = root / "paced.ws"
    cart.write_bytes(fixture(0x88, 1))  # Noise, so a lost or repeated sample shows.
    front = Frontend(library, root, False, options={b"awebird_frame_rate": rate})
    try:
        assert front.load(cart), front.messages
        info = AvInfo()
        front.lib.retro_get_system_av_info(info)

        def run():
            sound, sizes = [], set()
            for _ in range(calls):
                polled = front.polled
                front.frame = front.sound = None
                front.lib.retro_run()
                assert front.frame is not None and front.polled == polled + 1, front.messages
                sizes.add(len(front.sound) // 2)
                sound += front.sound
            return sound, sizes

        sound, sizes = run()
        if reset:
            front.lib.retro_reset()
            assert run() == (sound, sizes)
        assert not front.messages
        return info.timing.fps, sizes, sound
    finally:
        front.close()


def timer_tone(library, root, mask):
    # A timer interrupt must arrive in the third scanline before the guest enables PCM.
    p = Program()
    p.ds(0)
    p.emit(0x8E, 0xD0)  # mov ss, ax (zero)
    p.word(0xBC, 0x1000)  # mov sp, 0x1000
    vector = 0x27 * 4  # IRQ base 0x20 plus HBlank timer index 7
    p.store(vector, 0x0200)
    p.store(vector + 2, 0xF000)
    for port, value in ((0xB0, 0x20), (0xB2, mask), (0xA2, 1), (0xA4, 3)):
        p.out(port, value)
    p.emit(0xFB, 0xF4, 0xEB, 0xFD)  # sti; wait in a HLT loop
    assert p.offset <= 0x0200
    p.emit(*([0x90] * (0x0200 - p.offset)))
    # Interrupt entry takes 32 clocks from HBlank at dot 224 to the next line.
    p.emit(0xE4, 0x02, 0x3C, 3, 0x74, 1, 0xF4)  # Halt unless the scanline is 3.
    for port, value in ((0xB6, 0x80), (0x91, 8), (0x94, 5), (0x89, 0xC0), (0x90, 0x20)):
        p.out(port, value)
    p.emit(0xF4)

    cart = root / "timer-tone.ws"
    cart.write_bytes(cartridge(p, b"AWBDIAG1"))
    front = Frontend(library, root, False)
    try:
        assert front.load(cart), front.messages
        front.step()
        assert not front.messages
        return front.sound[::2]
    finally:
        front.close()


if __name__ == "__main__":
    library = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="awebird-callback-audio-") as scratch:
        root = Path(scratch)
        # Channel 1 has zero volume. Each of the other three uses its own wave and gain.
        assert set(capture(library, root, 0x0F, 1)) == {(75 * 128, 75 * 128)}
        assert set(capture(library, root, 0x0F, 8)) == {(0, 15 * 32)}
        assert set(capture(library, root, 0x0F, 0)) == {(0, 0)}
        # Four channels at full volume must stay inside the 16-bit range.
        for nibble in (0, 15):
            ((left, right),) = set(capture(library, root, 0x0F, 8, loud=nibble))
            assert -32768 < left < 32767 and left == right, (nibble, left, right)
        # Noise replaces the constant channel-4 wave with two reproducible levels.
        noise = capture(library, root, 0x88, 1)
        assert set(noise) == {(0, 0), (3840, 3840)}
        assert noise == capture(library, root, 0x88, 1)
        # Direct voice output works without the channel-2 wavetable enable bit.
        assert set(capture(library, root, 0x20, 5)) == {(9216, 9216)}
        assert set(capture(library, root, 0x20, 8)) == {(4096, 2048)}
        assert set(capture(library, root, 0x02, 1, detect=True)) == {(1152, 1152)}
        assert set(capture(library, root, 0x02, 1, detect=True, connected=True)) == {(-576, -288)}
        assert set(timer_tone(library, root, 0)) == {0}
        samples = timer_tone(library, root, 0x80)
        first = next((i for i, value in enumerate(samples) if value), -1)
        assert 11 <= first < 16, first
        assert set(samples[first:]) == {4096}

        # 60 Hz presentation is the same sample stream, cut into 800 per call.
        native_fps, native_sizes, native = paced(library, root, b"native", 53)
        fps, sizes, sound = paced(library, root, b"60 Hz", 42, reset=True)
        assert (native_fps, native_sizes) == (3072000 / 40704, {636})
        assert (fps, sizes) == (60.0, {800})
        assert sound == native[:len(sound)] and len(set(sound)) > 1
