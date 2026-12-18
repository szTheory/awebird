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
import re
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

RESULTS = ("refused", "completed", "fault", "timeout", "harness-error")
RUNGS = ("none", "admitted", "video", "non-uniform", "audio", "responds")
REASONS = ("size", "footer", "hardware", "mapper", "save", "firmware", "frontend", "resource")

# Exact core and loader strings mapped to one closed token. Unknown text is a
# harness error and is never guessed into a corpus fact.
REFUSAL_TOKENS = {
    "cartridge footer needs sixteen bytes": "size",
    "unsupported ROM extent or cartridge size code for the selected boot route": "size",
    "Unsupported WonderSwan cartridge size": "size",
    "invalid cartridge footer flags, entry opcode or checksum": "footer",
    "cartridge requires a different hardware profile": "hardware",
    "diagnostic profile requires the standard Bandai 2001 mapper": "mapper",
    "unsupported cartridge save type for the selected boot route": "save",
    "Bandai 2001 cartridge SRAM requires exactly 8192 bytes": "save",
    "diagnostic profile requires an authored AweBird cartridge": "frontend",
    "The frontend did not accept XRGB8888 video": "frontend",
    "WonderSwan Color requires the firmware boot path": "frontend",
    "supply an authorized firmware image for the selected model": "firmware",
    "firmware must be a nonblank image of the selected model's size": "firmware",
    "Could not allocate emulator state": "resource",
    "could not allocate cartridge ROM storage": "resource",
}
FIRMWARE_PREFIX = "Place the "

STOP_PATTERN = re.compile(
    r"^(?P<status>.+) at (?P<pc>[0-9a-f]{5}) "
    r"\(opcode (?P<opcode>[0-9a-f]{2}), guest clock (?P<clock>\d+)\)$"
)

# Order in which the loader reports its first failure; the sweep documents it
# rather than re-deriving validation.
PRECEDENCE = ("size", "frontend", "firmware", "hardware", "mapper", "save", "footer",
              "frontend", "resource", "fault")

EXPLAIN = """sweep predicates:
video: a complete frame at the reported geometry with pitch at least width times four
non-uniform: at least two distinct 24-bit pixel values in one frame
audio: at least one nonzero sample and more than one distinct sample value
changing: at least two distinct video frame digests in the window
playable: owner-marked only and never assigned by this tool
sweep precedence: size, frontend, firmware, hardware, mapper, save, footer, frontend, resource, fault
"""


@dataclass
class Row:
    """One public row: counts and closed tokens only, never identity."""

    ordinal: str
    result: str
    rung: str
    frames_run: int = 0
    changing: bool = False
    reason: str = None
    fault: str = None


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


# ---------------------------------------------------------------------------
# Refusal and fault taxonomy
# ---------------------------------------------------------------------------


def refusal_token(message):
    """Map one load message to a closed reason token or ``harness-error``."""
    if message in REFUSAL_TOKENS:
        return REFUSAL_TOKENS[message]
    if message.startswith(FIRMWARE_PREFIX):
        return "firmware"
    return "harness-error"


def classify_refusal(messages):
    """Return ``(result, reason)`` for a failed load.

    Only an exact table hit becomes ``refused``; unknown text stays a harness
    error so a wording change cannot silently reclassify carts.
    """
    message = messages[-1] if messages else ""
    token = refusal_token(message)
    if token in REASONS:
        return "refused", token
    return "harness-error", None


def parse_stop(message):
    """Parse the core's stop tuple without ever printing its raw text."""
    match = STOP_PATTERN.fullmatch(message.strip()) if message else None
    if not match:
        return None
    status = match.group("status")
    token = "unsupported-opcode" if status == "unsupported V30MZ instruction" else "harness-error"
    return {"status": token, "pc": match.group("pc"), "opcode": match.group("opcode"),
            "clock": int(match.group("clock"))}


def fault_token(message):
    """The closed status token for a stop message, or ``harness-error``."""
    parsed = parse_stop(message)
    return parsed["status"] if parsed else "harness-error"


def fault_row(stop_text, rung, frames_run=0, ordinal="synthetic"):
    """A parsed stop becomes a ``fault`` row; unknown text is a harness error."""
    token = fault_token(stop_text)
    if token == "harness-error":
        return Row(ordinal, "harness-error", rung, frames_run)
    return Row(ordinal, "fault", rung, frames_run, fault=token)


def timeout_row(checkpoint_path, ordinal="synthetic"):
    """A killed arm keeps the last readable checkpoint's rung, else ``none``."""
    saved = read_row(checkpoint_path)
    rung = saved.get("rung", "none") if saved else "none"
    if rung not in RUNGS:
        rung = "none"
    frames = int(saved.get("frames_run", 0) or 0) if saved else 0
    return Row(ordinal, "timeout", rung, frames)


# ---------------------------------------------------------------------------
# Accounting, failure groups and exit status
# ---------------------------------------------------------------------------


def is_failed(row):
    """A cart fails unless it completed at the responds rung."""
    return row.rung != "responds" or row.result != "completed"


def failed_count(rows):
    return sum(1 for row in rows if is_failed(row))


def first_fault_group(row):
    """One closed group key per failed row; unknown outcomes are harness errors."""
    if row.result == "harness-error":
        return "harness-error"
    if row.result == "refused":
        token = row.reason if row.reason in REASONS else "harness-error"
        return f"refused:{token}"
    if row.result == "fault":
        token = row.fault if row.fault else "harness-error"
        return f"fault:{token}@{row.rung}"
    if row.result == "timeout":
        return f"timeout@{row.rung}"
    if row.result == "completed":
        return {
            "video": "completed@video:uniform",
            "non-uniform": "completed@non-uniform:silent",
            "audio": "completed@audio:no-input",
            "admitted": "completed@admitted:no-frame",
        }.get(row.rung, "harness-error")
    return "harness-error"


COMPLETED_GROUPS = ("completed@video:uniform", "completed@non-uniform:silent",
                    "completed@audio:no-input", "completed@admitted:no-frame")


def group_rank(group):
    """Tie-break order: REASONS, then fault, timeout, harness-error, completed."""
    if group.startswith("refused:"):
        token = group.split(":", 1)[1]
        return (0, REASONS.index(token) if token in REASONS else len(REASONS))
    if group.startswith("fault:"):
        return (1, 0)
    if group.startswith("timeout@"):
        return (2, 0)
    if group == "harness-error":
        return (3, 0)
    if group in COMPLETED_GROUPS:
        return (4, COMPLETED_GROUPS.index(group))
    return (5, 0)


def compute_groups(rows):
    """One group per failed row; the count must equal ``failed``."""
    groups = []
    for row in rows:
        if not is_failed(row):
            continue
        group = first_fault_group(row)
        groups.append(group if group else "harness-error")
    return groups


def largest_group(groups):
    """The maximum group count, with deterministic tie-breaking."""
    counts = Counter(groups)
    if not counts:
        return None, 0
    best = max(counts.values())
    chosen = min((group for group, count in counts.items() if count == best), key=group_rank)
    return chosen, best


def account_rows(rows):
    """Result counts, rung counts and the corpus all sum to the same total."""
    if len({row.ordinal for row in rows}) != len(rows):
        return False
    if any(row.result not in RESULTS for row in rows):
        return False
    if any(row.rung not in RUNGS for row in rows):
        return False
    results = Counter(row.result for row in rows)
    rungs = Counter(row.rung for row in rows)
    return sum(results.values()) == len(rows) and sum(rungs.values()) == len(rows)


def exit_status(rows):
    """Nonzero for harness errors, setup failures or broken accounting."""
    if not account_rows(rows):
        return 1
    for row in rows:
        if row.result == "harness-error":
            return 1
        if row.result == "refused" and row.reason in ("firmware", "resource"):
            return 1
    return 0


# ---------------------------------------------------------------------------
# Content predicates and the rung tracker
# ---------------------------------------------------------------------------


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


# ---------------------------------------------------------------------------
# Child process
# ---------------------------------------------------------------------------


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


def run_child_arm(args):
    """Load one cartridge and write its private checkpoint row."""
    run_dir = Path(args.run_dir)
    row_path = Path(args.row)
    ordinal = getattr(args, "ordinal", None) or row_path.stem
    if args.model not in FIRMWARE_FILES:
        print("sweep error: child needs a resolved model", file=sys.stderr)
        return 1
    row = {"ordinal": ordinal, "result": "running", "rung": "none", "frames_run": 0,
           "model": args.model, "reason": None, "fault": None, "changing": False}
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
            messages = tuple(front.messages[mark:])
            write_detail(row_path.with_suffix(".detail"), "\n".join(messages))
            result, reason = classify_refusal(messages)
            row.update(result=result, reason=reason, rung="none")
            write_row(row_path, row)
            return 0 if result == "refused" else 1
        tracker = RungTracker()
        seen = set()
        for frame_no in range(1, args.frames + 1):
            frame, sound, _polled, new_messages = front.step_raw()
            if frame is None:
                stop = new_messages[-1] if new_messages else ""
                write_detail(row_path.with_suffix(".detail"), "\n".join(tuple(new_messages)))
                faulted = fault_row(stop, tracker.rung, frame_no, ordinal)
                row.update(result=faulted.result, rung=faulted.rung, fault=faulted.fault,
                           frames_run=frame_no, changing=tracker.changing)
                write_row(row_path, row)
                return 0 if faulted.result == "fault" else 1
            if not geometry_ok(frame, front.reported_size):
                write_detail(row_path.with_suffix(".detail"), "delivered frame has bad geometry")
                row.update(result="harness-error", rung=tracker.rung, frames_run=frame_no)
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
        row.update(result="harness-error", reason=None)
        write_row(row_path, row)
        return 1
    finally:
        if front is not None:
            front.close()


# ---------------------------------------------------------------------------
# Parent process
# ---------------------------------------------------------------------------


def cart_files(carts):
    if not carts.is_dir():
        return []
    return sorted(
        (path for path in carts.iterdir()
         if path.is_file() and path.suffix.lower() in (".ws", ".wsc")),
        key=lambda path: path.name,
    )


def row_from_saved(ordinal, saved):
    result = saved.get("result", "harness-error")
    if result not in RESULTS:
        result = "harness-error"
    rung = saved.get("rung", "none")
    if rung not in RUNGS:
        rung = "none"
    return Row(ordinal, result, rung, int(saved.get("frames_run", 0) or 0),
               bool(saved.get("changing", False)), reason=saved.get("reason"),
               fault=saved.get("fault"))


def run_entry(entry, args, core, run_root, rows_dir):
    ordinal, model, link = entry
    row_path = rows_dir / f"{ordinal}.json"
    arm = arm_dir(run_root, ordinal, "idle")
    arm.mkdir(parents=True, exist_ok=True)
    os.chmod(arm, 0o700)
    command = [
        sys.executable, "-B", str(Path(__file__).resolve()), "--child",
        "--core", str(core), "--run-dir", str(arm), "--cart", str(link),
        "--row", str(row_path), "--ordinal", ordinal,
        "--frames", str(args.frames), "--boot", args.boot,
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
        return timeout_row(row_path, ordinal)
    if saved is None:
        return Row(ordinal, "harness-error", "none")
    return row_from_saved(ordinal, saved)


def profile_line(profile):
    return (f"sweep profile: boot={profile.boot} model={profile.model} "
            f"frames={profile.frames} timeout={profile.timeout:g} jobs={profile.jobs} "
            f"frame_rate={profile.frame_rate} headphones={profile.headphones} "
            f"orientation={profile.orientation}")


def result_line(rows):
    results = Counter(row.result for row in rows)
    return (f"sweep result: completed={results['completed']} refused={results['refused']} "
            f"fault={results['fault']} timeout={results['timeout']} "
            f"harness-error={results['harness-error']}")


def rung_line(rows):
    rungs = Counter(row.rung for row in rows)
    return (f"sweep rung: none={rungs['none']} admitted={rungs['admitted']} "
            f"video={rungs['video']} non-uniform={rungs['non-uniform']} "
            f"audio={rungs['audio']} responds={rungs['responds']}")


def refusal_line(rows):
    reasons = Counter(row.reason for row in rows if row.result == "refused")
    parts = " ".join(f"{token}={reasons[token]}" for token in REASONS)
    return f"sweep refusal: {parts}"


def group_line(groups):
    counts = Counter(groups)
    ordered = sorted(counts, key=group_rank)
    return "sweep group: " + " ".join(f"{group}={counts[group]}" for group in ordered)


def largest_line(groups):
    group, count = largest_group(groups)
    if group is None:
        return "sweep largest group: none (0)"
    return f"sweep largest group: {group} ({count})"


def build_summary(rows, profile):
    """Build the counts-only lines, refusing to render a broken group total."""
    groups = compute_groups(rows)
    failed = failed_count(rows)
    if len(groups) != failed:
        return None, f"sweep error: grouped {len(groups)} failed {failed}"
    lines = [
        profile_line(profile),
        f"sweep corpus: carts={len(rows)}",
        result_line(rows),
        rung_line(rows),
        refusal_line(rows),
        group_line(groups),
        f"sweep grouped={len(groups)} failed={failed}",
        largest_line(groups),
        f"sweep changing: carts={sum(1 for row in rows if row.changing)}",
        "sweep playable: owner-marked only, never counted",
    ]
    return lines, None


def render_public(rows, profile):
    """Print counts and closed tokens only; rows carry no identity field."""
    lines, error = build_summary(rows, profile)
    if error:
        print(error, file=sys.stderr)
        return False
    for line in lines:
        print(line)
    return True


def run_parent(args):
    core = Path(args.core).resolve()
    carts = Path(args.carts)
    files = cart_files(carts)
    if not files:
        print("sweep error: no cartridges", file=sys.stderr)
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

    def worker(entry):
        return run_entry(entry, args, core, run_root, rows_dir)

    with ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        rows = list(pool.map(worker, entries))
    rendered = render_public(rows, profile)
    return 0 if rendered and exit_status(rows) == 0 else 1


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
    parser.add_argument("--ordinal", help=argparse.SUPPRESS)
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
