#!/usr/bin/env python3
"""Plant faults in a release set and in a rehearsal and require each to be caught.

  release-tool.py check CORE

CORE is the built libretro core, used only to prove that a packaged core loads.
The release sets the content rules judge hold synthetic cores built here, so the
result does not depend on the host's deployment target or glibc. No test talks
to GitHub: a stand-in in memory replaces it.
"""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import warnings
import zipfile
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
_SPEC = importlib.util.spec_from_file_location("release", ROOT / "tools" / "release.py")
release = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(release)

CORE = None  # the built core, from the command line
LINUX = "awebird-libretro-linux-x86_64.zip"
MACOS = "awebird-libretro-macos-arm64.zip"
RUN = {
    "GITHUB_REPOSITORY": "o/r",
    "GITHUB_SERVER_URL": "https://example.invalid",
    "GITHUB_SHA": "a" * 40,
    "GITHUB_RUN_ID": "1234",
    "GITHUB_RUN_ATTEMPT": "1",
    "GITHUB_REF_TYPE": "branch",
    "GITHUB_REF_NAME": "topic",
}


def run(*arguments):
    """Run one command as the workflow would; return its status and error lines."""
    error = io.StringIO()
    with contextlib.redirect_stderr(error), contextlib.redirect_stdout(io.StringIO()):
        status = release.main([str(argument) for argument in arguments])
    return status, error.getvalue().splitlines()


def build_leg(directory, core_name, core):
    """Package CORE bytes as a build would, and return the leg directory."""
    build = Path(directory) / "build"
    compiler = build / "CMakeFiles" / "0" / "CMakeCCompiler.cmake"
    compiler.parent.mkdir(parents=True)
    compiler.write_text('set(CMAKE_C_COMPILER_ID "TestCC")\nset(CMAKE_C_COMPILER_VERSION "1.0")\n')
    (build / core_name).write_bytes(core)
    leg = Path(directory) / "leg"
    status, errors = run("package", build, leg)
    assert status == 0, errors
    return leg


class Case(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        environment = mock.patch.dict(os.environ, RUN)
        environment.start()
        self.addCleanup(environment.stop)


LINUX_CORE = "awebird_libretro.so"
MACOS_CORE = "awebird_libretro.dylib"
INFO = "awebird_libretro.info"
RECEIPT = "release-receipt.json"
SUMS = "SHA256SUMS"
CORE_LIMIT = 229376
VERSION = (ROOT / "version.txt").read_text(encoding="utf-8").strip()


def elf(glibc=("2.2.5", "2.33"), machine=62, size=4096):
    """A 64-bit little-endian ELF header and the version names a loader needs."""
    header = (b"\x7fELF\x02\x01\x01".ljust(16, b"\0") + struct.pack("<HHI", 3, machine, 1)).ljust(64, b"\0")
    names = b"".join(b"\0GLIBC_" + version.encode() for version in glibc) + b"\0"
    return (header + names).ljust(size, b"\0")


def macho(minos=(11, 0), size=4096):
    """A 64-bit arm64 Mach-O header with one LC_BUILD_VERSION command."""
    command = b""
    if minos:
        version = minos[0] << 16 | minos[1] << 8
        command = struct.pack("<6I", 0x32, 24, 1, version, version, 0)
    header = struct.pack("<8I", 0xFEEDFACF, 0x0100000C, 0, 6, 1 if command else 0, len(command), 0, 0)
    return (header + command).ljust(size, b"\0")


def firmware(size):
    """Stands in for a firmware image; the tests hand the scanner its digest.

    The bytes do not repeat, so no window of one size matches the other.
    """
    return b"".join(hashlib.sha256(b"%d:%d" % (size, block)).digest() for block in range(size // 32))


def pinned(name, size):
    return (name, size, hashlib.sha256(firmware(size)).hexdigest())


IMAGES = [pinned("Metis ASWAN", 4096), pinned("Metis SPHINX", 8192)]


def put(data, offset, piece):
    return data[:offset] + piece + data[offset + len(piece):]


def members(path):
    with zipfile.ZipFile(path) as archive:
        return [(entry.filename, archive.read(entry)) for entry in archive.infolist()]


def rewrite(path, entries):
    with warnings.catch_warnings(), zipfile.ZipFile(path, "w") as archive:
        warnings.simplefilter("ignore")  # one row writes a name twice on purpose
        for name, data in entries:
            archive.writestr(zipfile.ZipInfo(name), data)


def checksum(dist):
    lines = (f"{hashlib.sha256((dist / name).read_bytes()).hexdigest()}  {name}\n"
             for name in (LINUX, MACOS, RECEIPT))
    (dist / SUMS).write_text("".join(lines))


def edit_receipt(dist, change):
    receipt = json.loads((dist / RECEIPT).read_text())
    change(receipt)
    (dist / RECEIPT).write_text(json.dumps(receipt))
    checksum(dist)


def reseal(dist):
    """Make the receipt and checksums agree with the zips again."""
    def change(receipt):
        for core in receipt["cores"]:
            path = dist / core["zip"]
            data = path.read_bytes()
            receipt["assets"][core["zip"]] = {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
            core["members"] = {name: hashlib.sha256(body).hexdigest() for name, body in members(path)}
    edit_receipt(dist, change)


def replace(name, member, data):
    """Plant: give one zip member other bytes, or drop it when data is None."""
    def plant(dist):
        entries = [(key, data if key == member else body) for key, body in members(dist / name)]
        rewrite(dist / name, [entry for entry in entries if entry[1] is not None])
        reseal(dist)
    return plant


def append(name, member, data):
    def plant(dist):
        rewrite(dist / name, members(dist / name) + [(member, data)])
        reseal(dist)
    return plant


def linux(data):
    return replace(LINUX, LINUX_CORE, data)


def macos(data):
    return replace(MACOS, MACOS_CORE, data)


def with_line(text):
    def plant(dist):
        (dist / SUMS).write_text(text((dist / SUMS).read_text()))
    return plant


def tree_file(name):
    return (ROOT / name).read_bytes()


HOSTED = "/".join(["", "home", "runner", "work", "core.c"]).encode()
PERSONAL = "/".join(["", "Users", "someone", "awebird", "core.c"]).encode()

# Each row plants one fault in a passing set and names every reason it must give.
# An empty list is a row that must pass.
CHECKSUM_ROWS = {
    "a line missing": (with_line(lambda text: "".join(text.splitlines(True)[:-1])),
                       ["SHA256SUMS does not list exactly the other three assets"]),
    "a line added": (with_line(lambda text: text + "0" * 64 + "  notes.txt\n"),
                     ["SHA256SUMS does not list exactly the other three assets"]),
}
MEMBER_ROWS = {
    "an extra firmware image": (append(LINUX, "awebird-aswan.bin", firmware(4096)),
                                [f"{LINUX}: unexpected member awebird-aswan.bin"]),
    "an extra cartridge": (append(MACOS, "cart.ws", bytes(512)), [f"{MACOS}: unexpected member cart.ws"]),
    "a directory entry": (append(LINUX, "extra/", b""), [f"{LINUX}: unexpected directory extra/"]),
    "a duplicate member": (append(MACOS, "LICENSE", tree_file("LICENSE")), [f"{MACOS}: duplicate member LICENSE"]),
    "a missing member": (replace(LINUX, "LICENSE", None), [f"{LINUX}: missing member LICENSE"]),
}
TREE_ROWS = {
    "a changed info file": (replace(MACOS, INFO, tree_file("libretro/" + INFO) + b"# added\n"),
                            [f"{MACOS}: {INFO} differs from the source tree"]),
    "a changed license": (replace(LINUX, "LICENSE", b"changed\n"), [f"{LINUX}: LICENSE differs from the source tree"]),
}
PLATFORM_ROWS = {
    "an ELF core in the macOS zip": (macos(elf()), [f"{MACOS}: {MACOS_CORE} is not an arm64 Mach-O core"]),
    "an ELF core for another processor": (linux(elf(machine=183)), [f"{LINUX}: {LINUX_CORE} is not an x86-64 ELF core"]),
    "a truncated ELF header": (linux(elf()[:32]), [f"{LINUX}: {LINUX_CORE} is not an x86-64 ELF core"]),
    "a truncated Mach-O header": (macos(macho()[:16]), [f"{MACOS}: {MACOS_CORE} is not an arm64 Mach-O core"]),
}
FLOOR_ROWS = {
    "glibc 2.33": (linux(elf(glibc=("2.33",))), []),
    "glibc 2.34": (linux(elf(glibc=("2.2.5", "2.34"))), [f"{LINUX}: {LINUX_CORE} needs glibc 2.34, above 2.33"]),
    "no glibc version": (linux(elf(glibc=())), [f"{LINUX}: {LINUX_CORE} names no glibc version"]),
    "macOS 11.0": (macos(macho(minos=(11, 0))), []),
    "macOS 26.0": (macos(macho(minos=(26, 0))), [f"{MACOS}: {MACOS_CORE} declares minimum macOS 26.0, not 11.0"]),
    "macOS 10.15": (macos(macho(minos=(10, 15))), [f"{MACOS}: {MACOS_CORE} declares minimum macOS 10.15, not 11.0"]),
    "no macOS minimum": (macos(macho(minos=None)), [f"{MACOS}: {MACOS_CORE} declares no minimum macOS"]),
}
SIZE_ROWS = {
    "exactly 224 KiB": (linux(elf(size=CORE_LIMIT)), []),
    "one byte more": (linux(elf(size=CORE_LIMIT + 1)),
                      [f"{LINUX}: {LINUX_CORE} is {CORE_LIMIT + 1} bytes, above {CORE_LIMIT}"]),
}
FIRMWARE_ROWS = {
    "a 4 KiB image at an odd offset": (linux(put(elf(size=16384), 1001, firmware(4096))),
                                       [f"{LINUX}: {LINUX_CORE} holds the Metis ASWAN firmware image"]),
    "an 8 KiB image at an odd offset": (macos(put(macho(size=16384), 333, firmware(8192))),
                                        [f"{MACOS}: {MACOS_CORE} holds the Metis SPHINX firmware image"]),
}
HOME_ROWS = {
    "a personal home path": (linux(put(elf(), 2001, PERSONAL)), [f"{LINUX}: {LINUX_CORE} holds a personal home path"]),
    "the hosted runner home": (linux(put(elf(), 2001, HOSTED)), []),
}
RECEIPT_ROWS = {
    "a zip digest": (lambda dist: edit_receipt(dist, lambda r: r["assets"][LINUX].update(sha256="0" * 64)),
                     [f"{RECEIPT}: the size or digest of {LINUX} does not match"]),
    "a zip size": (lambda dist: edit_receipt(dist, lambda r: r["assets"][MACOS].update(size=1)),
                   [f"{RECEIPT}: the size or digest of {MACOS} does not match"]),
    "a member digest": (lambda dist: edit_receipt(dist, lambda r: r["cores"][0]["members"].update(LICENSE="0" * 64)),
                        [f"{RECEIPT}: the member digests of {LINUX} do not match"]),
    "another version": (lambda dist: edit_receipt(dist, lambda r: r.update(version="0.0.0")),
                        [f"{RECEIPT}: the version is not {VERSION}"]),
}


class ReleaseSet(Case):
    def setUp(self):
        super().setUp()
        build_leg(self.root / "legs" / "linux", LINUX_CORE, elf())
        build_leg(self.root / "legs" / "macos", MACOS_CORE, macho())
        self.pristine = self.root / "pristine"
        self.assertEqual(run("assemble", self.root / "legs", self.pristine), (0, []))
        self.dist = self.root / "dist"
        self.reset()

    def reset(self):
        shutil.rmtree(self.dist, ignore_errors=True)
        shutil.copytree(self.pristine, self.dist)

    def reasons(self, tree=ROOT):
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                release.check(self.dist, tree, IMAGES)
        except release.Refusal as refusal:
            return list(refusal.reasons)
        return []

    def observed(self, plant):
        self.reset()
        plant(self.dist)
        return self.reasons()

    def rows(self, table):
        for name, (plant, expected) in table.items():
            with self.subTest(name):
                self.assertEqual(self.observed(plant), expected)

    def refused(self, *reasons):
        self.assertEqual(run("check", self.dist), (1, [f"release: {reason}" for reason in reasons]))

    def test_the_synthetic_set_passes(self):
        # The command line reads the pins from CMakeLists.txt.
        self.assertEqual(run("check", self.dist), (0, []))
        self.assertEqual(sorted(path.name for path in self.dist.iterdir()), [SUMS, LINUX, MACOS, RECEIPT])
        for name, core in ((LINUX, LINUX_CORE), (MACOS, MACOS_CORE)):
            self.assertEqual([entry for entry, _ in members(self.dist / name)], [core, INFO, "LICENSE"])

    def test_a_flipped_byte_is_refused(self):
        data = bytearray((self.dist / LINUX).read_bytes())
        data[len(data) // 2] ^= 1
        (self.dist / LINUX).write_bytes(data)
        self.refused(f"checksum mismatch for {LINUX}")

    def test_a_missing_asset_is_refused(self):
        (self.dist / RECEIPT).unlink()
        self.refused(f"missing asset {RECEIPT}")

    def test_an_added_asset_is_refused(self):
        (self.dist / "notes.txt").write_text("notes\n")
        self.refused("unexpected asset notes.txt")

    def test_an_emptied_asset_is_refused(self):
        (self.dist / MACOS).write_bytes(b"")
        self.refused(f"empty asset {MACOS}")

    def test_checksum_lines(self):
        self.rows(CHECKSUM_ROWS)

    def test_zip_members(self):
        self.rows(MEMBER_ROWS)

    def test_members_match_the_tree(self):
        self.rows(TREE_ROWS)

    def test_the_info_version_matches_version_txt(self):
        tree = self.root / "tree"
        for name in ("version.txt", "CMakeLists.txt", "LICENSE", "libretro/" + INFO, "tools/check-public-content.py"):
            (tree / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / name, tree / name)
        other = tree_file("libretro/" + INFO).replace(f'"{VERSION}"'.encode(), b'"0.0.0"')
        (tree / "libretro" / INFO).write_bytes(other)
        for name in (LINUX, MACOS):
            replace(name, INFO, other)(self.dist)
        self.assertEqual(self.reasons(tree), [f"{INFO} display_version is not {VERSION}"])

    def test_core_platforms(self):
        self.rows(PLATFORM_ROWS)

    def test_loader_floors(self):
        self.rows(FLOOR_ROWS)

    def test_core_size(self):
        self.rows(SIZE_ROWS)

    def test_firmware_images(self):
        self.rows(FIRMWARE_ROWS)

    def test_home_paths(self):
        self.rows(HOME_ROWS)

    def test_receipt(self):
        self.rows(RECEIPT_ROWS)

    # The rows above must notice a rule that reports nothing.
    def test_a_silent_firmware_scan_is_noticed(self):
        with mock.patch.object(release, "holds_image", return_value=False):
            for name, (plant, expected) in FIRMWARE_ROWS.items():
                with self.subTest(name):
                    self.assertNotEqual(self.observed(plant), expected)

    def test_a_silent_member_rule_is_noticed(self):
        with mock.patch.object(release, "member_problems", return_value=[]):
            for name, (plant, expected) in MEMBER_ROWS.items():
                with self.subTest(name):
                    self.assertNotEqual(self.observed(plant), expected)


class FirmwarePins(Case):
    def test_the_pins_come_from_cmake_lists(self):
        self.assertEqual([(name, size) for name, size, _ in release.pinned_images(ROOT)],
                         [("Metis ASWAN", 4096), ("Metis SPHINX", 8192)])

    def test_a_missing_pin_is_refused(self):
        (self.root / "CMakeLists.txt").write_text("project(AweBird)\n")
        with self.assertRaisesRegex(release.Refusal, "does not pin the Metis ASWAN firmware"):
            release.pinned_images(self.root)


class BuiltCore(Case):
    def test_the_same_inputs_give_the_same_bytes(self):
        legs = [build_leg(self.root / name, CORE.name, CORE.read_bytes()) for name in ("one", "two")]
        zips = [next(leg.glob("*.zip")).read_bytes() for leg in legs]
        self.assertEqual(zips[0], zips[1])

    def test_the_packaged_core_loads(self):
        leg = build_leg(self.root / "built", CORE.name, CORE.read_bytes())
        with zipfile.ZipFile(next(leg.glob("*.zip"))) as archive:
            archive.extractall(self.root / "unzipped")
        core = self.root / "unzipped" / CORE.name
        carts = []
        for name, flags in (("land", []), ("port", ["--portrait"]), ("sram", ["--sram"])):
            carts.append(self.root / f"{name}.ws")
            subprocess.run([sys.executable, "-B", ROOT / "tools" / "generate-diagnostic.py", carts[-1], *flags],
                           check=True, timeout=60)

        def probe(library, script, *arguments):
            return subprocess.run([sys.executable, "-B", ROOT / "tests" / script, *library, *arguments],
                                  capture_output=True, text=True, timeout=120)

        # No firmware: the core is loaded and driven with direct boot only.
        abi = probe([core], "libretro-abi.py", *carts, "")
        self.assertEqual(abi.returncode, 0, abi.stderr)
        version = probe(["core", core], "version.py", ROOT / "version.txt")
        self.assertEqual(version.returncode, 0, version.stderr)
        broken = self.root / CORE.name
        broken.write_bytes(core.read_bytes()[:core.stat().st_size // 2])
        self.assertNotEqual(probe(["core", broken], "version.py", ROOT / "version.txt").returncode, 0)


class GitHub:
    """A stand-in for release.gh that keeps releases and tags in memory."""

    def __init__(self, releases, tags, latest):
        self.releases, self.tags, self.latest = dict(releases), list(tags), latest
        self.writes = []

    def __call__(self, method, path, fields=None, upload=None, paginate=False):
        path = path.split("?")[0].removeprefix("repos/o/r/")
        if method != "GET":
            self.writes.append((method, path))
        if (method, path) == ("GET", "releases"):
            return [{"id": key, "tag_name": tag} for key, tag in self.releases.items()]
        if (method, path) == ("GET", "releases/latest"):
            return {"tag_name": self.latest}
        if method == "GET" and path.startswith("git/matching-refs/tags/"):
            prefix = path.removeprefix("git/matching-refs/tags/")
            return [{"ref": f"refs/tags/{tag}"} for tag in self.tags if tag.startswith(prefix)]
        if method == "DELETE" and path.startswith("releases/"):
            del self.releases[int(path.removeprefix("releases/"))]
            return None
        if method == "DELETE" and path.startswith("git/refs/tags/"):
            self.tags.remove(path.removeprefix("git/refs/tags/"))
            return None
        raise AssertionError(f"unexpected call: {method} {path}")


class Rehearsal(Case):
    def github(self, latest="v1.13"):
        stand_in = GitHub(
            {1: "v1.13", 2: "rehearsal-1234-1", 3: "rehearsal-12345-1"},
            ["v1.13", "v1.13.0", "rehearsal-1234-1", "rehearsal-1234-2", "rehearsal-12345-1"],
            latest)
        replaced = mock.patch.object(release, "gh", stand_in)
        replaced.start()
        self.addCleanup(replaced.stop)
        return stand_in

    def test_cleanup_removes_only_this_run(self):
        github = self.github()
        with mock.patch.dict(os.environ, {"LATEST_BEFORE": "v1.13"}):
            self.assertEqual(run("cleanup"), (0, []))
        self.assertEqual(github.releases, {1: "v1.13", 3: "rehearsal-12345-1"})
        self.assertEqual(github.tags, ["v1.13", "v1.13.0", "rehearsal-12345-1"])

    def test_cleanup_reports_a_moved_latest(self):
        self.github(latest="v1.12")
        with mock.patch.dict(os.environ, {"LATEST_BEFORE": "v1.13"}):
            self.assertEqual(run("cleanup"), (1, ["release: Latest moved from v1.13 to v1.12"]))

    def test_cleanup_reports_a_rehearsal_as_latest(self):
        self.github(latest="rehearsal-12345-1")
        self.assertEqual(run("cleanup"), (1, ["release: Latest is the rehearsal rehearsal-12345-1"]))

    def test_a_tag_run_writes_nothing(self):
        github = self.github()
        with mock.patch.dict(os.environ, {"GITHUB_REF_TYPE": "tag", "GITHUB_REF_NAME": "v1.13"}):
            for command in ("open", "cleanup"):
                status, errors = run(command)
                self.assertEqual((status, len(errors)), (1, 1), errors)
        self.assertEqual(github.writes, [])


HOST = {"linux": "linux-x86_64", "darwin": "macos-arm64"}.get(sys.platform)


class Downloads(Case):
    """verify against a stand-in GitHub: the release, its public downloads and gh."""

    TAG = "rehearsal-1234-1"

    def setUp(self):
        super().setUp()
        self.build_set(CORE.read_bytes())
        self.latest, self.gh_version = "v1.13", b"gh version 2.97.0 (2026-01-01)\n"
        self.accepts_anything, self.asked = False, []
        # The host's core is the built one, whose floor and size follow this
        # host. ReleaseSet judges those rules on synthetic cores.
        for replaced in (mock.patch.object(release, "gh", self.api),
                         mock.patch.object(release, "fetch", self.download),
                         mock.patch.object(release, "gh_cli", self.cli),
                         mock.patch.object(release, "core_problems", return_value=([], "not judged here")),
                         mock.patch.dict(os.environ, {"RELEASE_TAG": self.TAG, "LATEST_BEFORE": "v1.13",
                                                      "GITHUB_REF": "refs/heads/topic"})):
            replaced.start()
            self.addCleanup(replaced.stop)

    def build_set(self, host_core):
        """A release set whose HOST core is HOST_CORE, served as it was built."""
        cores = {"linux-x86_64": (LINUX_CORE, elf()), "macos-arm64": (MACOS_CORE, macho())}
        cores[HOST] = (cores[HOST][0], host_core)
        legs = Path(tempfile.mkdtemp(dir=self.root))
        for platform, (name, data) in cores.items():
            build_leg(legs / platform, name, data)
        self.dist = legs / "dist"
        self.assertEqual(run("assemble", legs, self.dist), (0, []))
        self.served = {path.name: path.read_bytes() for path in self.dist.iterdir()}
        self.names = list(self.served)
        self.attested = {hashlib.sha256(data).hexdigest() for data in self.served.values()}

    def api(self, method, path, fields=None, upload=None, paginate=False):
        replies = {"repos/o/r/releases/latest": {"tag_name": self.latest},
                   f"repos/o/r/releases/tags/{self.TAG}": {"assets": [{"name": name} for name in self.names]}}
        self.assertEqual(method, "GET")
        return replies[path]

    def download(self, url):
        name = url.rsplit("/", 1)[1]
        self.assertEqual(url, f"https://example.invalid/o/r/releases/download/{self.TAG}/{name}")
        return self.served[name]

    def cli(self, *arguments):
        if arguments == ("--version",):
            return subprocess.CompletedProcess(arguments, 0, self.gh_version, b"")
        self.assertEqual(arguments[:2], ("attestation", "verify"))
        path = Path(arguments[2])
        self.asked.append((path.name, [str(argument) for argument in arguments[3:]]))
        known = self.accepts_anything or hashlib.sha256(path.read_bytes()).hexdigest() in self.attested
        return subprocess.CompletedProcess(arguments, 0 if known else 1, b"", b"" if known else b"HTTP 404")

    def verify(self):
        out, error = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(error):
            status = release.main(["verify", str(self.dist)])
        steps = [line for line in out.getvalue().splitlines() if line.startswith("release: ")]
        return status, steps, error.getvalue().splitlines()

    def refused(self, reason):
        status, steps, errors = self.verify()
        self.assertEqual((status, errors), (1, [f"release: {reason}"]))
        return steps

    def test_matching_downloads_pass(self):
        status, steps, errors = self.verify()
        self.assertEqual((status, errors), (0, []))
        names = [LINUX, MACOS, RECEIPT, SUMS]
        self.assertEqual(steps, [f"release: attestation verified {name}" for name in names]
                         + ["release: tampered copy refused", "release: core loads"])
        # Every asset is bound to this workflow, ref and commit; so is the copy.
        flags = ["--repo", "o/r", "--signer-workflow", "o/r/.github/workflows/release.yml",
                 "--source-ref", "refs/heads/topic", "--source-digest", "a" * 40, "--deny-self-hosted-runners"]
        self.assertEqual([asked for _, asked in self.asked], [flags] * 5)
        self.assertEqual([name for name, _ in self.asked][:4], names)

    def test_a_differing_byte_is_refused(self):
        self.served[LINUX] = self.served[LINUX][:-1] + b"\xff"
        self.refused(f"the downloaded {LINUX} differs from the built one")

    def test_a_missing_asset_is_refused(self):
        self.names.remove(RECEIPT)
        self.refused(f"the release for {self.TAG} holds {', '.join(sorted(self.names))}, not the four assets")

    def test_an_extra_asset_is_refused(self):
        self.names.append("notes.txt")
        self.refused(f"the release for {self.TAG} holds {', '.join(sorted(self.names))}, not the four assets")

    def test_a_moved_latest_is_refused(self):
        self.latest = "v1.12"
        self.refused("Latest moved from v1.13 to v1.12")

    def test_an_old_or_unreadable_gh_is_refused_before_any_attestation_check(self):
        rows = {b"gh version 2.96.9 (2025-01-01)\n": "gh 2.96.9 is older than 2.97.0",
                b"gh version 1.999.0\n": "gh 1.999.0 is older than 2.97.0",
                b"gh version DEV\n": "cannot read the gh version; attestations need 2.97.0 or newer",
                b"": "cannot read the gh version; attestations need 2.97.0 or newer"}
        for version, reason in rows.items():
            with self.subTest(version):
                self.gh_version = version
                self.refused(reason)
                self.assertEqual(self.asked, [])

    def test_an_asset_without_an_attestation_is_refused(self):
        self.attested.remove(hashlib.sha256(self.served[MACOS]).hexdigest())
        steps = self.refused(f"no attestation from this workflow, ref and commit verifies {MACOS}: HTTP 404")
        self.assertEqual(steps, [f"release: attestation verified {LINUX}"])

    def test_an_accepted_modified_copy_fails_the_run(self):
        self.accepts_anything = True
        steps = self.refused(f"gh accepted a modified copy of awebird-libretro-{HOST}.zip")
        self.assertNotIn("release: tampered copy refused", steps)
        self.assertNotIn("release: core loads", steps)

    def test_a_downloaded_core_that_does_not_load_fails_the_run(self):
        self.build_set(CORE.read_bytes()[:CORE.stat().st_size // 2])
        status, steps, errors = self.verify()
        self.assertEqual((status, len(errors)), (1, 1), errors)
        self.assertTrue(errors[0].startswith("release: tests/libretro-abi.py failed"), errors)
        self.assertNotIn("release: core loads", steps)


def main(arguments):
    global CORE
    if len(arguments) != 2 or arguments[0] != "check":
        print(__doc__, file=sys.stderr)
        return 2
    CORE = Path(arguments[1]).resolve()
    result = unittest.main(argv=[sys.argv[0]], exit=False).result
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
