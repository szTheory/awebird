"""Check trace events and compare all pointer-free machine bytes."""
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


def main():
    sample, trace, plain_state, traced_state = sys.argv[1:]
    rom = fixture()
    with tempfile.TemporaryDirectory(prefix="awebird-trace-test-") as directory:
        path = Path(directory) / "generated.ws"
        path.write_bytes(rom)
        args = [path, "-", "4"]
        plain = subprocess.check_output([sample, *args], text=True).splitlines()
        traced = subprocess.check_output([trace, *args], text=True).splitlines()
        if plain != [line for line in traced if not line.startswith("trace ")]:
            raise SystemExit("tracing changed the public API sample")
    if subprocess.check_output([plain_state], input=rom) != subprocess.check_output(
        [traced_state], input=rom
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
