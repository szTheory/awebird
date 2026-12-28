#!/usr/bin/env python3
"""The version a player sees comes from version.txt.

  version.py core LIBRARY VERSION_FILE
  version.py surfaces ROOT

Tests read the version file and never name the current number, so a release pull
request that moves the version still passes them.
"""
import ctypes
import json
import re
import shutil
import sys
import tempfile
from pathlib import Path

INFO = "libretro/awebird_libretro.info"
MANIFEST = ".release-please-manifest.json"
WEB_BUILD = "tools/build-web.sh"
START = "# x-release-please-start-version"
END = "# x-release-please-end"
# The hardcoded string the core reported before version.txt.
OLD_VERSION = b"0.1.0-dev"


class SystemInfo(ctypes.Structure):
    _fields_ = [("library_name", ctypes.c_char_p), ("library_version", ctypes.c_char_p),
                ("valid_extensions", ctypes.c_char_p), ("need_fullpath", ctypes.c_bool),
                ("block_extract", ctypes.c_bool)]


def first_line(path):
    lines = Path(path).read_text(encoding="utf-8").splitlines()
    return lines[0] if lines else ""


def core_problems(library, version_file):
    info = SystemInfo()
    ctypes.CDLL(str(Path(library).resolve())).retro_get_system_info(ctypes.byref(info))
    reported = info.library_version.decode("utf-8", errors="replace")
    expected = first_line(version_file)
    if reported != expected:
        return [f"library_version is {reported!r}, but {Path(version_file).name} holds {expected!r}"]
    return []


def info_problems(root, version):
    lines = (root / INFO).read_text(encoding="utf-8").splitlines()
    problems = []

    def positions(key):
        return [index for index, line in enumerate(lines) if re.match(rf"\s*{key}\s*=", line)]

    names = positions("display_name")
    if len(names) != 1:
        problems.append(f"{INFO} needs exactly one display_name")
    elif "development" in lines[names[0]].lower():
        problems.append(f"{INFO} display_name still says Development")

    found = positions("display_version")
    starts = [index for index, line in enumerate(lines) if line.strip() == START]
    ends = [index for index, line in enumerate(lines) if line.strip() == END]
    if len(found) != 1:
        problems.append(f"{INFO} needs exactly one display_version")
        return problems
    if not (len(starts) == len(ends) == 1 and starts[0] < found[0] < ends[0]):
        problems.append(f"{INFO} display_version is not between the release markers")
    if lines[found[0]].strip() != f'display_version = "{version}"':
        problems.append(f"{INFO} display_version does not match version.txt ({version})")
    return problems


def surface_problems(root):
    root = Path(root)
    text = (root / "version.txt").read_text(encoding="utf-8")
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+\n?", text):
        return ["version.txt is not three dot-separated numbers"]
    version = text.strip()
    problems = info_problems(root, version)
    # release-please takes the last release from the manifest.
    if json.loads((root / MANIFEST).read_text(encoding="utf-8")).get(".") != version:
        problems.append(f"{MANIFEST} does not match version.txt ({version})")
    for path in sorted((root / "libretro").rglob("*")):
        if path.is_file() and OLD_VERSION in path.read_bytes():
            problems.append(f"{path.relative_to(root).as_posix()} holds the old development version")
    web = "\n".join(line for line in (root / WEB_BUILD).read_text(encoding="utf-8").splitlines()
                    if not line.lstrip().startswith("#"))
    if "$root/version.txt" not in web:
        problems.append(f"{WEB_BUILD} does not read version.txt")
    if re.search(r"\bgit\b.*\bdescribe\b", web):
        problems.append(f"{WEB_BUILD} still derives a version from tags")
    return problems


def check_surfaces(root):
    """The tree agrees with version.txt, and a copy that disagrees is caught."""
    root = Path(root)
    problems = surface_problems(root)
    if problems:
        return problems
    with tempfile.TemporaryDirectory() as directory:
        copy = Path(directory)
        for name in ("version.txt", MANIFEST, WEB_BUILD):
            (copy / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(root / name, copy / name)
        shutil.copytree(root / "libretro", copy / "libretro")
        if surface_problems(copy):
            return ["the unchanged copy of the checked files does not pass"]
        info = (copy / INFO).read_text(encoding="utf-8")
        (copy / INFO).write_text(re.sub(r'(?m)^display_version = ".*"$', 'display_version = "0.0.0"', info),
                                 encoding="utf-8")
        planted = surface_problems(copy)
        if len(planted) != 1 or "display_version does not match" not in planted[0]:
            return [f"a different display_version was not rejected: {planted}"]
    return []


def main(arguments):
    modes = {"core": (core_problems, 2), "surfaces": (check_surfaces, 1)}
    if not arguments or arguments[0] not in modes or len(arguments) - 1 != modes[arguments[0]][1]:
        print(__doc__, file=sys.stderr)
        return 2
    problems = modes[arguments[0]][0](*arguments[1:])
    for problem in problems:
        print(f"version: {problem}", file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
