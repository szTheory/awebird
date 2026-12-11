"""Verify the open-firmware SRAM route across independent host processes."""

import hashlib
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
from unittest.mock import patch


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def verify(runner, firmware, cart, other, driver):
    spec = importlib.util.spec_from_file_location("sram_save", driver)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)

    with tempfile.TemporaryDirectory(prefix="awebird-save-test-") as work:
        root = Path(work)
        backing = root / "progress.awb"

        def session(cartridge, path, mode, expected, success=True):
            result = subprocess.run(
                [sys.executable, str(driver), str(runner), str(firmware), str(cartridge),
                 str(path), mode],
                capture_output=True, text=True, timeout=15,
            )
            require((result.returncode == 0) == success and expected in result.stderr,
                    f"unexpected {mode} result {result.returncode}: {result.stderr}")

        session(cart, backing, "read", "Guest progress: empty")
        require(not backing.exists(), "read-only session created backing")
        session(cart, backing, "write", "Guest progress: saved")
        original = backing.read_bytes()
        payload = original[-8192:]
        expected = bytearray(8192)
        expected[6] = 0x5A
        expected[-1] = 0xA5
        require(payload == expected, "backing did not contain exactly the guest's SRAM writes")
        session(cart, backing, "read", "Guest progress: saved")
        require(backing.read_bytes() == original, "read-only session changed backing")

        session(other, backing, "write", "different cartridge", success=False)
        require(backing.read_bytes() == original, "wrong cartridge changed prior backing")

        bad_size = root / "short.awb"
        bad_size.write_bytes(original[:-1])
        session(cart, bad_size, "write", "wrong size", success=False)
        require(bad_size.read_bytes() == original[:-1], "wrong extent was overwritten")

        corrupt = root / "corrupt.awb"
        corrupt_bytes = original[:-1] + b"\xFF"
        corrupt.write_bytes(corrupt_bytes)
        session(cart, corrupt, "write", "checksum is invalid", success=False)
        require(corrupt.read_bytes() == corrupt_bytes, "bad checksum was overwritten")

        kind = root / "kind.awb"
        wrong_kind = b"EEPROM01" + original[8:]
        kind.write_bytes(wrong_kind)
        session(cart, kind, "write", "unsupported media kind", success=False)
        require(kind.read_bytes() == wrong_kind, "wrong media kind was overwritten")

        identity = hashlib.sha256(cart.read_bytes()).digest()
        before = set(root.iterdir())
        for operation in ("fsync", "replace"):
            with patch.object(module.os, operation, side_effect=OSError("injected storage failure")):
                try:
                    module.replace_backing(backing, identity, bytes(8192))
                except OSError as error:
                    require("injected storage failure" in str(error), str(error))
                else:
                    raise AssertionError(f"{operation} failure was swallowed")
            require(backing.read_bytes() == original, "failed replacement damaged valid backing")
            require(set(root.iterdir()) == before, "failed replacement left temporary files")


if __name__ == "__main__":
    sys.dont_write_bytecode = True
    verify(*(Path(arg) for arg in sys.argv[1:]))
