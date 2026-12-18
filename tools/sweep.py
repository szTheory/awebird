"""Sweep cartridges through the shipping libretro core.

The parent enumerates cartridges, anonymises each as ``cart-NNNN``, spawns one
child process per arm and renders a counts-only ladder. The child loads one
cartridge through the shared ctypes frontend and writes a private checkpoint
row after each rung upgrade. The parent never loads the core.

Public output carries counts and closed tokens only: no cartridge name, path,
size, digest or raw core message is printed.
"""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from datetime import datetime, timezone
import importlib.util
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys

TESTS = Path(__file__).resolve().parents[1] / "tests"
sys.path.insert(0, str(TESTS))

from libretro_frontend import Frontend  # noqa: E402


def load_replay_module():
    """Reuse the replay suite's digests instead of reimplementing them."""
    spec = importlib.util.spec_from_file_location("libretro_replay", TESTS / "libretro-replay.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


_replay = load_replay_module()
video_digest = _replay.video_digest
audio_digest = _replay.audio_digest

FIRMWARE_FILES = {"original": "awebird-aswan.bin", "color": "awebird-sphinx.bin"}
RUNGS = ("none", "admitted", "video", "non-uniform", "audio", "responds")

EXPLAIN = """sweep predicates:
video: a complete frame at the reported geometry with pitch at least width times four
non-uniform: at least two distinct 24-bit pixel values in one frame
audio: at least one nonzero sample and more than one distinct sample value
changing: at least two distinct video frame digests in the window
playable: owner-marked only and never assigned by this tool
"""


@dataclass
class Row:
    """One public row: counts and closed tokens only, never identity."""

    ordinal: str
    result: str
    rung: str
    frames_run: int = 0
    changing: bool = False


@dataclass
class Profile:
    boot: str
    model: str
    frames: int
    timeout: float
    jobs: int
    frame_rate: str
    headphones: str
    orientation: str


def resolve_model(requested, data):
    """Turn ``auto`` into the model named by footer[7] (rom[-9])."""
    if requested in ("original", "color"):
        return requested
    return "color" if len(data) >= 16 and data[-9] == 1 else "original"


def arm_dir(run_root, ordinal, arm):
    return Path(run_root) / "run" / f"{ordinal}-{arm}"


class ChildResult:
    def __init__(self, timed_out, returncode, pid, stdout, stderr):
        self.timed_out = timed_out
        self.returncode = returncode
        self.pid = pid
        self.stdout = stdout
        self.stderr = stderr


def run_child(command, timeout, cwd=None):
    """Run one child in its own session; kill the group on timeout."""
    proc = subprocess.Popen(
        command,
        start_new_session=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        cwd=cwd,
    )
    timed_out = False
    try:
        out, err = proc.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        timed_out = True
        try:
            os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
        except ProcessLookupError:
            pass
        out, err = proc.communicate()
    return ChildResult(timed_out, proc.returncode, proc.pid, out, err)


def write_row(path, row):
    """Replace the row atomically so a killed child leaves a readable checkpoint."""
    path = Path(path)
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_text(json.dumps(row, sort_keys=True) + "\n")
    os.chmod(temporary, 0o600)
    os.replace(temporary, path)


def write_detail(path, text):
    """Keep raw core text private; it never reaches stdout."""
    path = Path(path)
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_text(text)
    os.chmod(temporary, 0o600)
    os.replace(temporary, path)


def read_row(path):
    try:
        return json.loads(Path(path).read_text())
    except (OSError, ValueError):
        return None


def geometry_ok(frame, reported_size):
    """True only for a complete frame at the reported size and a valid pitch."""
    width, height, pitch, _raw = frame
    return (reported_size is not None and (width, height) == tuple(reported_size)
            and pitch >= width * 4)


def frame_nonzero(frame):
    """True when any visible pixel is nonzero; pitch padding and alpha are ignored."""
    width, height, pitch, raw = frame
    if pitch < width * 4:
        return False
    for y in range(height):
        row = raw[y * pitch:y * pitch + width * 4]
        for x in range(0, len(row), 4):
            if row[x] or row[x + 1] or row[x + 2]:
                return True
    return False


def frame_non_uniform(frame):
    """True when one frame holds at least two distinct 24-bit pixel values."""
    width, height, pitch, raw = frame
    if pitch < width * 4:
        return False
    first = None
    for y in range(height):
        row = raw[y * pitch:y * pitch + width * 4]
        for x in range(0, len(row), 4):
            pixel = row[x] | (row[x + 1] << 8) | (row[x + 2] << 16)
            if first is None:
                first = pixel
            elif pixel != first:
                return True
    return False


def audio_has_content(sound):
    """True only for a nonzero batch with more than one distinct sample."""
    return bool(sound) and any(sound) and len(set(sound)) > 1


def changing(digests):
    """True when the window holds at least two distinct frame digests."""
    return len(set(digests)) >= 2


class RungTracker:
    """Cumulative highest rung; never awards responds or playable."""

    def __init__(self):
        self.rung = "admitted"
        self.non_uniform = False
        self.audio = False
        self.changing = False

    def _upgrade(self, rung):
        if RUNGS.index(rung) > RUNGS.index(self.rung):
            self.rung = rung
            return True
        return False

    def observe(self, frame, sound, reported_size):
        changed = False
        if geometry_ok(frame, reported_size):
            changed |= self._upgrade("video")
        if not self.non_uniform and frame_non_uniform(frame):
            self.non_uniform = True
            changed |= self._upgrade("non-uniform")
        if not self.audio and audio_has_content(sound):
            self.audio = True
            changed |= self._upgrade("audio")
        return changed


def run_child_arm(args):
    """Load one cartridge and write its private checkpoint row."""
    run_dir = Path(args.run_dir)
    row_path = Path(args.row)
    ordinal = row_path.stem
    if args.model not in FIRMWARE_FILES:
        print("sweep error: child needs a resolved model", file=sys.stderr)
        return 1
    row = {"ordinal": ordinal, "result": "running", "rung": "none", "frames_run": 0,
           "model": args.model}
    front = None
    try:
        if args.firmware:
            shutil.copyfile(args.firmware, run_dir / FIRMWARE_FILES[args.model])
        options = {
            b"awebird_boot": args.boot.encode(),
            b"awebird_model": args.model.encode(),
            b"awebird_frame_rate": args.frame_rate.encode(),
            b"awebird_headphones": args.headphones.encode(),
            b"awebird_orientation": args.orientation.encode(),
        }
        front = Frontend(args.core, run_dir, False, options=options)
        mark = len(front.messages)
        if not front.load(Path(args.cart)):
            write_detail(row_path.with_suffix(".detail"), "\n".join(front.messages[mark:]))
            row["result"] = "harness-error"
            write_row(row_path, row)
            return 1
        tracker = RungTracker()
        seen = set()
        for frame_no in range(1, args.frames + 1):
            frame, sound, _polled, new_messages = front.step_raw()
            if frame is None:
                write_detail(row_path.with_suffix(".detail"), "\n".join(tuple(new_messages)))
                row["result"] = "harness-error"
                write_row(row_path, row)
                return 1
            if not geometry_ok(frame, front.reported_size):
                write_detail(row_path.with_suffix(".detail"), "delivered frame has bad geometry")
                row["result"] = "harness-error"
                write_row(row_path, row)
                return 1
            seen.add(video_digest(frame))
            changed = tracker.observe(frame, sound, front.reported_size)
            if not tracker.changing and changing(seen):
                tracker.changing = True
                changed = True
            if changed:
                row.update(result="running", rung=tracker.rung, frames_run=frame_no,
                           changing=tracker.changing)
                write_row(row_path, row)
            row["frames_run"] = frame_no
        row.update(result="completed", rung=tracker.rung, frames_run=args.frames,
                   changing=tracker.changing)
        write_row(row_path, row)
        return 0
    except Exception as error:  # keep the raw text private
        write_detail(row_path.with_suffix(".detail"), f"{type(error).__name__}: {error}")
        row["result"] = "harness-error"
        write_row(row_path, row)
        return 1
    finally:
        if front is not None:
            front.close()


def cart_files(carts):
    if not carts.is_dir():
        return []
    return sorted(
        (path for path in carts.iterdir()
         if path.is_file() and path.suffix.lower() in (".ws", ".wsc")),
        key=lambda path: path.name,
    )


def run_parent(args):
    core = Path(args.core).resolve()
    carts = Path(args.carts)
    files = cart_files(carts)
    if not files:
        print("sweep error: no cartridges found", file=sys.stderr)
        return 1
    if not core.is_file():
        print("sweep error: core not found", file=sys.stderr)
        return 1
    if args.boot == "firmware" and (not args.firmware or not Path(args.firmware).is_file()):
        print("sweep error: firmware not found", file=sys.stderr)
        return 1
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
    out = Path(args.out) if args.out else Path(".local/sweep") / stamp
    run_root = out / "work" / stamp
    rows_dir = out / "rows"
    for directory in (out, out / "work", run_root, run_root / "run", rows_dir):
        directory.mkdir(parents=True, exist_ok=True)
        os.chmod(directory, 0o700)
    entries = []
    for index, path in enumerate(files, 1):
        ordinal = f"cart-{index:04d}"
        try:
            model = resolve_model(args.model, path.read_bytes())
        except OSError:
            # Let the child report the unreadable cart privately.
            model = "original"
        link = run_root / f"{ordinal}.ws"
        if link.is_symlink() or link.exists():
            link.unlink()
        link.symlink_to(path.resolve())
        entries.append((ordinal, model, link))
    profile = Profile(args.boot, args.model, args.frames, args.timeout, args.jobs,
                      args.frame_rate, args.headphones, args.orientation)

    def run_entry(entry):
        ordinal, model, link = entry
        row_path = rows_dir / f"{ordinal}.json"
        arm = arm_dir(run_root, ordinal, "idle")
        arm.mkdir(parents=True, exist_ok=True)
        os.chmod(arm, 0o700)
        command = [
            sys.executable, "-B", str(Path(__file__).resolve()), "--child",
            "--core", str(core), "--run-dir", str(arm), "--cart", str(link),
            "--row", str(row_path), "--frames", str(args.frames), "--boot", args.boot,
            "--model", model, "--frame-rate", args.frame_rate,
            "--headphones", args.headphones, "--orientation", args.orientation,
        ]
        if args.boot == "firmware":
            command += ["--firmware", str(Path(args.firmware).resolve())]
        try:
            result = run_child(command, args.timeout)
        finally:
            shutil.rmtree(arm, ignore_errors=True)
        saved = read_row(row_path)
        if result.timed_out:
            return Row(ordinal, "timeout",
                       saved.get("rung", "none") if saved else "none",
                       saved.get("frames_run", 0) if saved else 0,
                       bool(saved.get("changing", False)) if saved else False)
        if saved is None:
            return Row(ordinal, "harness-error", "none")
        return Row(ordinal, saved.get("result", "harness-error"),
                   saved.get("rung", "none"), saved.get("frames_run", 0),
                   bool(saved.get("changing", False)))

    with ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        rows = list(pool.map(run_entry, entries))
    render_public(rows, profile)
    return 1 if any(row.result == "harness-error" for row in rows) else 0


def render_public(rows, profile):
    """Print counts and closed tokens only; rows carry no identity field."""
    results = Counter(row.result for row in rows)
    rungs = Counter(row.rung for row in rows)
    print(f"sweep profile: boot={profile.boot} model={profile.model} frames={profile.frames} "
          f"timeout={profile.timeout:g} jobs={profile.jobs} frame_rate={profile.frame_rate} "
          f"headphones={profile.headphones} orientation={profile.orientation}")
    print(f"sweep corpus: carts={len(rows)}")
    print(f"sweep result: completed={results['completed']} refused={results['refused']} "
          f"fault={results['fault']} timeout={results['timeout']} "
          f"harness-error={results['harness-error']}")
    print(f"sweep rung: none={rungs['none']} admitted={rungs['admitted']} "
          f"video={rungs['video']} non-uniform={rungs['non-uniform']} "
          f"audio={rungs['audio']} responds={rungs['responds']}")
    print(f"sweep changing: carts={sum(1 for row in rows if row.changing)}")
    print("sweep playable: owner-marked only, never counted")


def print_explain():
    print(EXPLAIN, end="")


def parse_arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--carts", type=Path, help="directory of cartridges")
    parser.add_argument("--core", type=Path, help="libretro core library")
    parser.add_argument("--boot", choices=("direct", "firmware"), default="direct")
    parser.add_argument("--model", choices=("auto", "original", "color"), default="auto")
    parser.add_argument("--out", type=Path, help="output root")
    parser.add_argument("--frames", type=int, default=1200)
    parser.add_argument("--timeout", type=float, default=120)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--frame-rate", choices=("native", "60 Hz"), default="native")
    parser.add_argument("--headphones", choices=("connected", "disconnected"),
                        default="disconnected")
    parser.add_argument("--orientation", choices=("auto", "landscape", "portrait"),
                        default="auto")
    parser.add_argument("--firmware", type=Path, help="firmware image for the selected model")
    parser.add_argument("--explain", action="store_true",
                        help="print the rung predicates and exit")
    parser.add_argument("--child", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--run-dir", type=Path, help=argparse.SUPPRESS)
    parser.add_argument("--cart", type=Path, help=argparse.SUPPRESS)
    parser.add_argument("--row", type=Path, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.explain:
        return args
    if args.child:
        missing = [name for name in ("core", "run_dir", "cart", "row")
                   if getattr(args, name) is None]
        if missing:
            parser.error("--child needs " + ", ".join(
                "--" + name.replace("_", "-") for name in missing))
    else:
        if args.carts is None or args.core is None:
            parser.error("--carts and --core are required")
        if args.boot == "firmware" and args.firmware is None:
            parser.error("--boot firmware needs --firmware")
    return args


def main():
    os.umask(0o077)
    try:
        args = parse_arguments()
        if args.explain:
            print_explain()
            return 0
        if args.child:
            return run_child_arm(args)
        return run_parent(args)
    except SystemExit:
        raise
    except Exception as error:
        print(f"sweep error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
