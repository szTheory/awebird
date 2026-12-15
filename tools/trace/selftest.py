"""Check trace events and compare all pointer-free machine bytes."""
import hashlib
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from wonderswan_rom import PROGRAM_SEGMENT, Program, cartridge


def fixture():
    program = Program()
    program.emit(0xFA)  # cli
    program.ds(0)
    program.emit(0x8E, 0xD0)  # mov ss, ax
    program.word(0xBC, 0x3F00)
    program.store(0x0098, 0x0180)  # IRQ vector 0x26
    program.store(0x009A, PROGRAM_SEGMENT)
    program.out(0xB0, 0x20)
    program.out(0xB2, 0x40)
    program.out(0x14, 1)
    program.out(0xC2, 0xFF)
    program.ds(0x2000)
    program.word(0xA0, 0x0100)  # read through cartridge bank window 2
    program.emit(0xE4, 0xA2)  # in al, timer control
    program.emit(0xFB, 0xF4, 0xEB, 0xFD)  # sti; halt once per vblank
    program.emit(*bytes(0x180 - program.offset))
    program.out(0xB6, 0x40)
    program.emit(0xCF)  # iret
    return cartridge(program, b"AWBDIAG1")


def fields(line):
    return dict(field.split("=", 1) for field in line.split()[3:])


def check_audio(directory, sample, trace, plain_state, traced_state):
    cart = directory / "tone.ws"
    generator = Path(__file__).resolve().parents[1] / "generate-diagnostic.py"
    subprocess.run([sys.executable, "-B", generator, cart], check=True)
    inputs = directory / "buttons.txt"
    inputs.write_text("0\n20\n0\n20\n")
    args = [cart, "-", "4", inputs]
    plain = subprocess.check_output([sample, *args], text=True).splitlines()
    traced = subprocess.check_output([trace, *args, "--audio"], text=True).splitlines()
    if plain != [line for line in traced if not line.startswith("trace ")]:
        raise SystemExit("audio tracing changed the frame results")

    rom = cart.read_bytes()
    raw_state = subprocess.check_output([plain_state], input=rom)
    instrumented = subprocess.run([traced_state], input=rom, capture_output=True, check=True)
    if raw_state != instrumented.stdout:
        raise SystemExit("audio tracing changed machine state or output")
    observations = [line for line in traced if line.startswith("trace audio ")]
    if instrumented.stderr.decode().splitlines() != observations:
        raise SystemExit("machine state comparison used a different audio trace")

    writes = [fields(line) for line in traced if line.startswith("trace audio out ")]
    expected_writes = [("80", "80"), ("81", "07"), ("88", "c5"), ("8f", "50"),
                       ("91", "08"), ("90", "01")]
    if [(row["port"], row["bus"]) for row in writes] != expected_writes:
        raise SystemExit("unexpected tone setup")
    clocks = [int(row["clock"]) for row in writes]
    if not 0 < clocks[0] < clocks[-1] < 40704 or clocks != sorted(set(clocks)):
        raise SystemExit("tone setup writes have invalid guest clocks")
    if any(row["stored"] != row["bus"] for row in writes):
        raise SystemExit("tone setup did not reach the sound registers")

    state = [fields(line) for line in traced if line.startswith("trace audio state ")]
    pcm = [fields(line) for line in traced if line.startswith("trace audio pcm ")]
    if len(state) != 4 or len(pcm) != 4:
        raise SystemExit("missing audio frame observations")
    waveform = bytes(8) + bytes([255]) * 8 + bytes(48)
    wave_digest = hashlib.sha256(waveform).hexdigest()
    for frame, (registers, samples) in enumerate(zip(state, pcm), 1):
        clock = frame * 40704
        position, counter = divmod(clock - clocks[-1], 128)
        expected_state = {"frame": str(frame), "clock": str(clock),
                          "buttons": "020" if frame % 2 == 0 else "000",
                          "mode": "01", "route": "08", "wave_base": "1400",
                          "ch1_ticks": "128", "ch1_position": str(position % 32),
                          "ch1_counter": str(counter), "ch1_enabled": "1",
                          "ch1_headphone_route": "1", "wave_sha256": wave_digest}
        if any(registers[key] != value for key, value in expected_state.items()):
            raise SystemExit(f"incorrect tone state for frame {frame}")

        expected = bytearray()
        nonzero = []
        for index in range(636):
            sample_clock = (frame - 1) * 40704 + (index + 1) * 64
            elapsed = sample_clock - clocks[-1]
            sign = 0 if elapsed <= 0 else (-1 if (elapsed // 128) % 32 < 16 else 1)
            if sign:
                nonzero.append(index)
            expected += struct.pack("<hh", sign * 11520, sign * 4800)
        if samples != {"frame": str(frame), "samples": "636", "nonzero": str(len(nonzero)),
                       "first": str(nonzero[0]), "last": str(nonzero[-1]),
                       "left": "-11520:11520", "right": "-4800:4800",
                       "sha256": hashlib.sha256(expected).hexdigest()}:
            raise SystemExit(f"incorrect tone summary for frame {frame}: {samples}")

    inputs.write_bytes(b"0\r\n20\r\n0\r\n20\r\n")
    if subprocess.check_output([trace, *args, "--audio"], text=True).splitlines() != traced:
        raise SystemExit("CRLF input changed the audio trace")

    for invalid in ("0\n", "0\n20\n0\n20\n0\n", "0\n100\n0\n20\n",
                    "-0\n20\n0\n20\n", "+0\n20\n0\n20\n", " 0\n20\n0\n20\n"):
        inputs.write_text(invalid)
        result = subprocess.run([trace, *args, "--audio"], capture_output=True)
        if result.returncode != 2 or result.stdout:
            raise SystemExit("accepted an invalid frame input schedule")


def main():
    sample, trace, plain_state, traced_state = sys.argv[1:]
    rom = fixture()
    with tempfile.TemporaryDirectory(prefix="awebird-trace-test-") as directory:
        directory = Path(directory)
        path = directory / "generated.ws"
        path.write_bytes(rom)
        args = [path, "-", "4"]
        plain = subprocess.check_output([sample, *args], text=True).splitlines()
        traced = subprocess.check_output([trace, *args], text=True).splitlines()
        if plain != [line for line in traced if not line.startswith("trace ")]:
            raise SystemExit("tracing changed the public API sample")
        check_audio(directory, sample, trace, plain_state, traced_state)
    if subprocess.check_output([plain_state], input=rom) != subprocess.check_output(
        [traced_state], input=rom, stderr=subprocess.DEVNULL
    ):
        raise SystemExit("tracing changed machine state")
    summary = [line for line in traced if line.startswith(("trace total", "trace irq source"))]
    golden = [
        "trace total steps=44 in=1 out=8 irq=4 hlt=5",
        "trace irq source=6 count=4",
    ]
    if summary != golden:
        raise SystemExit(f"unexpected generated trace: {summary}")
    for port in ("in port=a2 count=1", "out port=c2 count=1", "out port=b6 count=4"):
        if not any(line.startswith(f"trace {port} ") for line in traced):
            raise SystemExit(f"missing generated port observation: {port}")
    if not any(line.startswith("trace bank window=2 reads=1 writes=0 ") for line in traced):
        raise SystemExit("missing generated bank-window observation")
    if not any(" hlt arg=" in line for line in traced if line.startswith("trace event ")):
        raise SystemExit("missing halt in recent events")


if __name__ == "__main__":
    main()
