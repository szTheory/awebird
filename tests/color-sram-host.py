"""Bind Color SRAM backing to its identity across fresh consumer processes.

This host exists only for the relocated Color test. Its backing record is
private to this test: it is neither a supported nor a stable save format, and
it is unrelated to the files written by tools/sram-save.py.

Arguments: CONSUMER CART OTHER_CART SPHINX WORKDIR
"""

import fcntl
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from unittest.mock import patch

MAGIC = b"AWBTEST1"
PREFIX = struct.Struct(">8sI")
HEADER_LIMIT = 1024
SRAM_SIZE = 8192
CART_SIZE = 128 * 1024

PROFILE_ID = "awebird-wonderswan-color-sram-cartridge-v1"
CONFIGURATION_ID = "awebird-color-sram-cartridge"
MEDIA_KIND = "awebird-cartridge-sram-v1"

# The payload digest is compared after these, against the payload itself.
IDENTITY_FIELDS = ("cart_sha256", "profile_id", "configuration_id", "media_kind", "extent")


class Refusal(Exception):
    """The backing may not be used with this cartridge and configuration."""


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def read_bounded(path, limit):
    with path.open("rb") as source:
        return source.read(limit + 1)


def expected_identity(image):
    return {
        "cart_sha256": hashlib.sha256(image).hexdigest(),
        "profile_id": PROFILE_ID,
        "configuration_id": CONFIGURATION_ID,
        "media_kind": MEDIA_KIND,
        "extent": SRAM_SIZE,
    }


def encode_record(header, payload):
    text = json.dumps(header, sort_keys=True, separators=(",", ":")).encode("ascii")
    return PREFIX.pack(MAGIC, len(text)) + text + payload


def encode_backing(identity, payload):
    require(len(payload) == SRAM_SIZE, "SRAM must contain exactly 8192 bytes")
    header = dict(identity, payload_sha256=hashlib.sha256(payload).hexdigest())
    return encode_record(header, payload)


def load_backing(path, identity):
    """Return the bound payload, None without a backing file, or refuse it."""
    try:
        data = read_bounded(path, PREFIX.size + HEADER_LIMIT + SRAM_SIZE)
    except FileNotFoundError:
        return None
    if len(data) < PREFIX.size:
        raise Refusal("backing has the wrong length")
    magic, header_size = PREFIX.unpack_from(data)
    if magic != MAGIC:
        raise Refusal("backing has the wrong magic")
    if header_size > HEADER_LIMIT or len(data) != PREFIX.size + header_size + SRAM_SIZE:
        raise Refusal("backing has the wrong length")
    payload = data[PREFIX.size + header_size:]
    try:
        header = json.loads(data[PREFIX.size:PREFIX.size + header_size].decode("ascii"))
    except ValueError:
        raise Refusal("backing header is invalid") from None
    if not isinstance(header, dict) or set(header) != {*identity, "payload_sha256"}:
        raise Refusal("backing header is invalid")
    expected = dict(identity, payload_sha256=hashlib.sha256(payload).hexdigest())
    for field in (*IDENTITY_FIELDS, "payload_sha256"):
        if type(header[field]) is not type(expected[field]) or header[field] != expected[field]:
            raise Refusal(f"backing identity mismatch: {field}")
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


def lock_path(backing):
    return backing.with_name(f".{backing.name}.lock")


def run_consumer(consumer, mode, cart, sphinx, save=None):
    command = [str(consumer), mode, str(cart), str(sphinx)]
    if save is not None:
        command.append(str(save))
    result = subprocess.run(command, capture_output=True, text=True, timeout=30)
    if result.returncode != 0:
        raise RuntimeError(f"consumer {mode} failed ({result.returncode}):\n{result.stderr}")
    reported = dict(line.split("=", 1) for line in result.stdout.splitlines())
    expected = {
        "profile_id": PROFILE_ID,
        "configuration_id": CONFIGURATION_ID,
        "media_kind": MEDIA_KIND,
        "extent": str(SRAM_SIZE),
        "guest_generation": "2" if mode == "sram-write" else "0",
    }
    require(reported == expected, f"consumer {mode} reported {reported}, expected {expected}")


def session(consumer, cart, sphinx, backing, mode, call=run_consumer):
    """One locked load, validate, consumer run and replace. Mode is read or write."""
    with tempfile.TemporaryDirectory(dir=backing.parent, prefix="session-") as work:
        # Run against the exact bytes whose identity is validated and bound.
        image = read_bounded(cart, CART_SIZE)
        require(len(image) == CART_SIZE, "cartridge must contain exactly 131072 bytes")
        identity = expected_identity(image)
        captured = Path(work) / "cart.wsc"
        captured.write_bytes(image)
        save = Path(work) / "sram.bin"

        with lock_path(backing).open("ab") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            previous = load_backing(backing, identity)
            if mode == "write":
                call(consumer, "sram-write", captured, sphinx, save)
                payload = read_bounded(save, SRAM_SIZE)
                replace_backing(backing, identity, payload)
                return payload
            if previous is None:
                call(consumer, "sram-empty", captured, sphinx)
            else:
                save.write_bytes(previous)
                call(consumer, "sram-read", captured, sphinx, save)
            return previous


def expect_refusal(consumer, cart, sphinx, backing, mode, message, label):
    original = backing.read_bytes()
    entries = set(backing.parent.iterdir())

    def forbidden(*_):
        raise AssertionError(f"{label}: the consumer ran for a backing that must be refused")

    try:
        session(consumer, cart, sphinx, backing, mode, call=forbidden)
    except Refusal as error:
        require(str(error) == message, f"{label}: unexpected refusal: {error}")
    else:
        raise AssertionError(f"{label}: the backing was accepted")
    require(backing.read_bytes() == original, f"{label}: the refused backing changed")
    added = set(backing.parent.iterdir()) - entries - {lock_path(backing)}
    require(not added, f"{label}: refusal left files behind: {added}")


def verify(consumer, cart, other, sphinx, root):
    backing = root / "progress.awbtest"

    require(session(consumer, cart, sphinx, backing, "read") is None,
            "a missing backing produced a payload")
    require(not backing.exists(), "read session created backing")

    progress = bytearray(SRAM_SIZE)
    progress[6] = 0x5A
    progress[-1] = 0xA5
    progress = bytes(progress)
    require(session(consumer, cart, sphinx, backing, "write") == progress,
            "export did not contain exactly the guest's SRAM writes")
    identity = expected_identity(cart.read_bytes())
    original = backing.read_bytes()
    require(original == encode_backing(identity, progress), "backing is not bound to its identity")

    require(session(consumer, cart, sphinx, backing, "read") == progress,
            "read session did not restore from the bound record")
    require(backing.read_bytes() == original, "read session changed backing")

    for mode in ("read", "write"):
        expect_refusal(consumer, other, sphinx, backing, mode,
                       "backing identity mismatch: cart_sha256", f"foreign-cartridge {mode}")
    own = root / "foreign-cartridge.awbtest"
    try:
        restored = session(consumer, other, sphinx, own, "read")
    except (Refusal, RuntimeError, AssertionError) as error:
        raise AssertionError(f"foreign-cartridge boot with its own backing: {error}") from None
    require(restored is None and not own.exists(),
            "foreign-cartridge boot with its own backing was not empty")

    header = dict(identity, payload_sha256=hashlib.sha256(progress).hexdigest())
    altered = {
        "profile_id": "awebird-wonderswan-color-cartridge-v1",
        "configuration_id": "awebird-color-cartridge",
        "media_kind": "awebird-cartridge-eeprom-v1",
        "extent": SRAM_SIZE // 2,
    }
    tampered = [
        (field, encode_record(dict(header, **{field: value}), progress),
         f"backing identity mismatch: {field}")
        for field, value in altered.items()
    ]
    tampered += [
        ("payload", original[:-1] + bytes([original[-1] ^ 1]),
         "backing identity mismatch: payload_sha256"),
        ("short", original[:-1], "backing has the wrong length"),
        ("magic", b"AWBSRAM1" + original[len(MAGIC):], "backing has the wrong magic"),
    ]
    for name, data, message in tampered:
        copy = root / f"{name}.awbtest"
        copy.write_bytes(data)
        expect_refusal(consumer, cart, sphinx, copy, "write", message, name)

    before = set(root.iterdir())
    for operation in ("fsync", "replace"):
        with patch.object(os, operation, side_effect=OSError("injected storage failure")):
            try:
                replace_backing(backing, identity, bytes(SRAM_SIZE))
            except OSError as error:
                require("injected storage failure" in str(error), str(error))
            else:
                raise AssertionError(f"{operation} failure was swallowed")
        require(backing.read_bytes() == original, f"failed {operation} damaged valid backing")
        require(set(root.iterdir()) == before, f"failed {operation} left temporary files")

    probed = []

    def probe(*_):
        with lock_path(backing).open("ab") as second:
            try:
                fcntl.flock(second, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                probed.append(True)
            else:
                raise AssertionError("the session ran the consumer without holding the lock")

    session(consumer, cart, sphinx, backing, "read", call=probe)
    require(probed == [True], "the lock probe did not run")


def main(arguments):
    if len(arguments) != 5:
        print(__doc__, file=sys.stderr)
        return 2
    consumer, cart, other, sphinx, workdir = (Path(value).resolve() for value in arguments)
    try:
        with tempfile.TemporaryDirectory(dir=workdir, prefix="color-sram-") as root:
            verify(consumer, cart, other, sphinx, Path(root))
    except (AssertionError, OSError, Refusal, RuntimeError, ValueError,
            subprocess.TimeoutExpired) as error:
        print(f"Color SRAM host failed: {error}", file=sys.stderr)
        return 1
    print("Color SRAM restore and backing isolation passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
