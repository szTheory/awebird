"""Run the authored SRAM cartridge with content-bound backing on macOS/Linux."""

import argparse
import fcntl
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

MEDIA_KIND = b"AWBSRAM1"
SRAM_SIZE = 8192
ROM_SIZE = 128 * 1024
HEADER = struct.Struct(">8sI32s32s")


def sha256(data):
    return hashlib.sha256(data).digest()


def read_bounded(path, size):
    with path.open("rb") as source:
        return source.read(size + 1)


def encode_backing(identity, payload):
    if len(payload) != SRAM_SIZE:
        raise ValueError("SRAM must contain exactly 8192 bytes")
    return HEADER.pack(MEDIA_KIND, SRAM_SIZE, identity, sha256(payload)) + payload


def load_backing(path, identity):
    try:
        data = read_bounded(path, HEADER.size + SRAM_SIZE)
    except FileNotFoundError:
        return None
    if len(data) != HEADER.size + SRAM_SIZE:
        raise ValueError("backing file has the wrong size")
    kind, extent, cart, checksum = HEADER.unpack_from(data)
    if kind != MEDIA_KIND or extent != SRAM_SIZE:
        raise ValueError("backing has an unsupported media kind or extent")
    if cart != identity:
        raise ValueError("backing belongs to a different cartridge")
    payload = data[HEADER.size:]
    if sha256(payload) != checksum:
        raise ValueError("backing payload checksum is invalid")
    return payload


def replace_backing(path, identity, payload):
    data = encode_backing(identity, payload)
    stage = tempfile.NamedTemporaryFile(dir=path.parent, prefix=f".{path.name}.", delete=False)
    temporary = Path(stage.name)
    try:
        with stage:
            stage.write(data)
            stage.flush()
            os.fsync(stage.fileno())
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)
    if load_backing(path, identity) != payload:
        raise OSError("reopened backing differs from the staged payload")


def run_session(runner, cart, firmware, backing, mode):
    # Run against the exact byte string whose identity we validate and bind.
    with tempfile.TemporaryDirectory(prefix="awebird-cart-") as work:
        image = read_bounded(cart, ROM_SIZE)
        if len(image) != ROM_SIZE:
            raise ValueError("cartridge must contain exactly 131072 bytes")
        identity = sha256(image)
        captured = Path(work) / "cart.ws"
        captured.write_bytes(image)

        lock_path = backing.with_name(f".{backing.name}.lock")
        with lock_path.open("ab") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            previous = load_backing(backing, identity)
            call = subprocess.run(
                [str(runner), str(captured), str(firmware), mode],
                input=previous if previous is not None else b"",
                stdout=subprocess.PIPE,
                check=True,
            )
            if len(call.stdout) != SRAM_SIZE:
                raise ValueError("machine returned a wrong-sized SRAM span")
            if mode == "write" and call.stdout != previous:
                replace_backing(backing, identity, call.stdout)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("cartridge", type=Path)
    parser.add_argument("backing", type=Path)
    parser.add_argument("mode", choices=("read", "write"))
    args = parser.parse_args()
    try:
        run_session(args.runner.resolve(), args.cartridge, args.firmware, args.backing, args.mode)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"SRAM session refused: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
