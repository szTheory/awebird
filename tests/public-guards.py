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
    "bare-home": "/".join(["cd ", "Users", "someone"]),
    "file-url": "file://" + "/".join(["", "home", "someone"]),
    "windows-home": "\\".join(["C:", "Users", "someone"]),
}
ALLOWED = (
    "/".join(["https:", "", "example.com", "home", "page"]),
    "/".join(["", "home", "runner", "work"]),
    "/".join(["docs", "home", "index"]),
)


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


def commit(directory, text, message):
    (directory / "note.txt").write_text(text + "\n")
    expect("git add", run(directory, "git", "add", "note.txt"), 0)
    expect("git commit", run(directory, "git", "-c", "user.name=t", "-c", "user.email=t@example.invalid",
                             "-c", "commit.gpgsign=false", "-c", "core.hooksPath=.nohooks",
                             "commit", "-q", "-m", message), 0)


def pushed_modes():
    """The pre-push hook checks outgoing commits; CI checks the tree's history."""
    outgoing = (sys.executable, "-B", "tools/check-public-content.py", "--outgoing",
                "HEAD", "0" * 40, "origin")
    history = ("sh", "tools/check-public-tree.sh", "--history", "HEAD")
    for label, text, message in (("outgoing content", PLANTED["macos-home"], "note"),
                                 ("outgoing message", "ordinary text", PLANTED["digest"])):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            repository(directory)
            commit(directory, "first", "first")
            expect(f"{label} clean control", run(directory, *outgoing), 0)
            commit(directory, text, message)
            expect(label, run(directory, *outgoing), 1)
    with tempfile.TemporaryDirectory() as temporary:
        directory = Path(temporary)
        repository(directory)
        commit(directory, "first", "first")
        expect("history clean control", run(directory, *history), 0)
        (directory / ".local").mkdir()
        (directory / ".local" / "note").write_text("private\n")
        expect("git add", run(directory, "git", "add", "-f", ".local"), 0)
        commit(directory, "second", "second")
        expect("git rm", run(directory, "git", "rm", "-q", "-r", "--cached", ".local"), 0)
        commit(directory, "third", "third")
        expect("history", run(directory, *history), 1)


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
    for text in ALLOWED:
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            repository(directory)
            (directory / "note.txt").write_text(text + "\n")
            run(directory, "git", "add", "note.txt")
            expect(f"allowed {text}", run(directory, *content), 0)
    pushed_modes()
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
