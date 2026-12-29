#!/usr/bin/env python3
"""Plant faults in a release set and in a rehearsal and require each to be caught.

  release-tool.py check CORE

CORE is the built libretro core. Everything else is generated here, and no test
talks to GitHub: a stand-in in memory replaces it.
"""
import contextlib
import importlib.util
import io
import os
import sys
import tempfile
import unittest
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


class ReleaseSet(Case):
    def setUp(self):
        super().setUp()
        other = next(name for name in release.PLATFORMS.values() if name != CORE.name)
        build_leg(self.root / "legs" / "built", CORE.name, CORE.read_bytes())
        build_leg(self.root / "legs" / "synthetic", other, b"synthetic core\n" * 64)
        self.dist = self.root / "dist"
        self.assertEqual(run("assemble", self.root / "legs", self.dist), (0, []))

    def refused(self, *reasons):
        self.assertEqual(run("check", self.dist), (1, [f"release: {reason}" for reason in reasons]))

    def test_the_built_set_passes(self):
        self.assertEqual(run("check", self.dist), (0, []))
        self.assertEqual(sorted(path.name for path in self.dist.iterdir()),
                         ["SHA256SUMS", LINUX, MACOS, "release-receipt.json"])
        for name, core in ((LINUX, "awebird_libretro.so"), (MACOS, "awebird_libretro.dylib")):
            with zipfile.ZipFile(self.dist / name) as archive:
                self.assertEqual(archive.namelist(), [core, "awebird_libretro.info", "LICENSE"])

    def test_the_same_inputs_give_the_same_bytes(self):
        legs = [build_leg(self.root / name, CORE.name, CORE.read_bytes()) for name in ("one", "two")]
        zips = [next(leg.glob("*.zip")).read_bytes() for leg in legs]
        self.assertEqual(zips[0], zips[1])

    def test_a_flipped_byte_is_refused(self):
        data = bytearray((self.dist / LINUX).read_bytes())
        data[len(data) // 2] ^= 1
        (self.dist / LINUX).write_bytes(data)
        self.refused(f"checksum mismatch for {LINUX}")

    def test_a_missing_asset_is_refused(self):
        (self.dist / "release-receipt.json").unlink()
        self.refused("missing asset release-receipt.json")

    def test_an_added_asset_is_refused(self):
        (self.dist / "notes.txt").write_text("notes\n")
        self.refused("unexpected asset notes.txt")

    def test_an_emptied_asset_is_refused(self):
        (self.dist / MACOS).write_bytes(b"")
        self.refused(f"empty asset {MACOS}")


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
