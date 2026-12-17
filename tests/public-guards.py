#!/usr/bin/env python3
"""Plant one failure in each public-content guard and require it to be caught."""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# Assembled here so this file does not trip the guards it tests.
PLANTED = {
    "digest": "0f" * 32,
    "dump": "0000: " + "dead beef " * 2,
    "macos-home": "/".join(["", "Users", "someone", "cart"]),
    "linux-home": "/".join(["", "home", "someone", "cart"]),
}


def run(cwd, *command):
    return subprocess.run(command, cwd=cwd, capture_output=True, text=True, check=False).returncode


def expect(label, actual, wanted):
    if actual != wanted:
        raise SystemExit(f"public_guards: {label}: exit {actual}, expected {wanted}")


def repository(directory):
    expect("git init", run(directory, "git", "init", "-q"), 0)
    (directory / "tools").mkdir()
    for name in ("check-public-tree.sh", "check-public-content.py"):
        shutil.copy(ROOT / "tools" / name, directory / "tools" / name)


def main():
    content = (sys.executable, "-B", "tools/check-public-content.py", "--index")
    tree = ("sh", "tools/check-public-tree.sh", "--index")
    for label, text in PLANTED.items():
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            repository(directory)
            (directory / "note.txt").write_text("ordinary text\n")
            run(directory, "git", "add", "note.txt")
            expect(f"{label} clean control", run(directory, *content), 0)
            (directory / "note.txt").write_text(text + "\n")
            run(directory, "git", "add", "note.txt")
            expect(label, run(directory, *content), 1)
    for reserved in (".planning", ".local", ".gsd"):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            repository(directory)
            expect(f"{reserved} clean control", run(directory, *tree), 0)
            (directory / reserved).mkdir()
            (directory / reserved / "note").write_text("private\n")
            run(directory, "git", "add", "-f", reserved)
            expect(reserved, run(directory, *tree), 1)


if __name__ == "__main__":
    main()
