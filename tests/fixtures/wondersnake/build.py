"""Assemble a pinned Wondersnake checkout with JWasm and pack a standard ROM."""

import argparse
import hashlib
from pathlib import Path
import re
import struct
import subprocess
import tempfile


SOURCE = "56309a6aee1309494daf035975a4b276b390f175"
ROM_SHA256 = "732ed9ecc07d60917901c9a64599978c89dae0448e2fa68e1054e7f690d39015"


def build(source, assembler, output):
    with tempfile.TemporaryDirectory(prefix="awebird-wondersnake-") as temp:
        root = Path(temp)
        archive = root / "source.tar"
        subprocess.run(["git", "-C", source, "archive", "-o", archive, SOURCE], check=True)
        subprocess.run(["tar", "-xf", archive, "-C", root], check=True)

        assembly = (root / "ws.asm").read_text(encoding="ascii")
        assembly, removed = re.subn(r"(?m)^JUMPS\n", "", assembly)
        assert removed == 1
        assembly = re.sub(r"(?m)^([ \t]+include [^\n]+)$",
                          lambda line: line[0].replace("\\", "/"), assembly)
        (root / "jwasm.asm").write_text(assembly, encoding="ascii")
        subprocess.run([assembler.resolve(), "-bin", "-Fo=snake.com", "jwasm.asm"], cwd=root, check=True)

        program = (root / "snake.com").read_bytes()
        if not program or len(program) > 0x10000 - 0x100:
            raise ValueError("Expected a COM program that fits at offset 0x100")
        rom = bytearray(512 * 1024)
        rom[0x100:0x100 + len(program)] = program
        # Keep com2ws's 8000:0100 entry. Size code 2 is 512 KiB.
        struct.pack_into("<BHH", rom, len(rom) - 16, 0xEA, 0x0100, 0x8000)
        rom[-9] = 1  # Color-only
        rom[-6] = 2  # 512 KiB
        rom[-4] = 4  # horizontal, 16-bit ROM
        struct.pack_into("<H", rom, len(rom) - 2, sum(rom[:-2]) & 0xFFFF)
        digest = hashlib.sha256(rom).hexdigest()
        if digest != ROM_SHA256:
            raise ValueError(f"Unexpected cartridge SHA-256 {digest}")
        output.write_bytes(rom)
        print(digest)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("source", "assembler", "output"):
        parser.add_argument(arg, type=Path)
    build(**vars(parser.parse_args()))
