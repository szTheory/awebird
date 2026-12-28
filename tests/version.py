#!/usr/bin/env python3
"""The version a player sees comes from version.txt.

  version.py core LIBRARY VERSION_FILE

Tests read the version file and never name the current number, so a release pull
request that moves the version still passes them.
"""
import ctypes
import sys
from pathlib import Path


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


def main(arguments):
    modes = {"core": (core_problems, 2)}
    if not arguments or arguments[0] not in modes or len(arguments) - 1 != modes[arguments[0]][1]:
        print(__doc__, file=sys.stderr)
        return 2
    problems = modes[arguments[0]][0](*arguments[1:])
    for problem in problems:
        print(f"version: {problem}", file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
