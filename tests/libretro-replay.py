"""Capture or compare video, audio and save digests through the libretro core.

The script names in the committed baseline are the set that must run, so a
replay that was skipped counts as a failure.
"""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile

from libretro_frontend import FACE_A, SHOULDER_R, UP, Frontend


DOWN = 5
FIRMWARE_FILES = {"aswan": "awebird-aswan.bin", "sphinx": "awebird-sphinx.bin"}
OPEN_CARTS = {"chips1-arrow.ws": "chips1", "wondersnake.wsc": "wondersnake"}
EXTRA_OPTIONS = {"wondersnake": {b"wswan_gfx_colors": b"24bit"}}
DEFINITION = ("name", "set", "cart", "model", "boot", "frames", "input", "after")


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def script(name, group, cart, frames, presses=(), *, model="original", boot="firmware", after=None):
    """presses holds (first frame, last frame, button ids), counted from one."""
    return {"name": name, "set": group, "cart": cart, "model": model, "boot": boot,
            "frames": frames,
            "input": [[first, last, list(buttons)] for first, last, buttons in presses],
            "after": after}


R = (SHOULDER_R,)
UP_A = (UP, FACE_A)

# A script with "after" starts from the save directory that script left behind,
# so it must come later in this table.
SCRIPTS = (
    script("diag-landscape-direct", "generated", "awebird-landscape.ws", 30,
           [(5, 9, UP_A)], boot="direct"),
    script("diag-portrait-direct", "generated", "awebird-portrait.ws", 30,
           [(5, 9, UP_A)], boot="direct"),
    script("diag-landscape-metis", "generated", "awebird-landscape.ws", 30, [(8, 11, UP_A)]),
    script("sram-write", "generated", "awebird-sram.ws", 8, [(4, 4, R)]),
    script("sram-restore", "generated", "awebird-sram.ws", 8, after="sram-write"),
    script("sram-portrait-write", "generated", "awebird-sram-portrait.ws", 8, [(4, 4, R)]),
    script("sram-portrait-restore", "generated", "awebird-sram-portrait.ws", 8,
           after="sram-portrait-write"),
    script("menu", "generated", "awebird-menu.ws", 24, [(13, 13, R)]),
    script("color", "generated", "awebird-color.wsc", 30, model="color"),
    script("color-sram-write", "generated", "awebird-color-sram.wsc", 30, [(10, 19, R)],
           model="color"),
    script("color-sram-restore", "generated", "awebird-color-sram.wsc", 30, model="color",
           after="color-sram-write"),
    script("color-sram-other", "generated", "awebird-color-sram-other.wsc", 30, model="color"),
    script("chips1", "open", "chips1-arrow.ws", 72, [(20, 20, R), (60, 60, R)]),
    script("wondersnake", "open", "wondersnake.wsc", 490,
           [(390, 401, R), (450, 461, R), (465, 490, (DOWN,))], model="color"),
)


def video_digest(frame):
    """Visible pixels only: no pitch padding, and the unused top byte cleared."""
    width, height, pitch, raw = frame
    require(pitch >= width * 4, f"short video pitch: {frame[:3]}")
    hashed = hashlib.sha256(struct.pack("<II", width, height))
    for y in range(height):
        row = bytearray(raw[y * pitch:y * pitch + width * 4])
        row[3::4] = bytes(width)
        hashed.update(row)
    return hashed.hexdigest()[:16]


def audio_digest(sound):
    return digest(struct.pack(f"<{len(sound)}h", *sound))[:16]


def add_run(runs, value):
    if runs and runs[-1][1] == value:
        runs[-1][0] += 1
    else:
        runs.append([1, value])


def expand(runs):
    return [value for count, value in runs for _ in range(count)]


def first_difference(expected, actual):
    """The first differing frame, counted from one, or None."""
    expected, actual = expand(expected), expand(actual)
    for frame, (before, after) in enumerate(zip(expected, actual), 1):
        if before != after:
            return frame
    if len(expected) != len(actual):
        return min(len(expected), len(actual)) + 1
    return None


def run_script(core, firmware, cart, definition, directory):
    """Returns the video runs, the audio runs and the save digest."""
    for name, path in firmware.items():
        shutil.copyfile(path, directory / FIRMWARE_FILES[name])
    options = {b"awebird_boot": definition["boot"].encode(),
               b"awebird_model": definition["model"].encode()}
    options.update(EXTRA_OPTIONS.get(definition["name"], {}))
    front = Frontend(core, directory, False, options=options)
    video, audio = [], []
    try:
        require(front.load(cart), front.messages)
        for frame in range(1, definition["frames"] + 1):
            front.step({button for first, last, buttons in definition["input"]
                        if first <= frame <= last for button in buttons})
            add_run(video, video_digest(front.frame))
            add_run(audio, audio_digest(front.sound))
        front.lib.retro_unload_game()
        require(not front.messages, front.messages)
    finally:
        front.close()
    # Looked up by name: the core also leaves a lock file beside the save.
    save = directory / (digest(cart.read_bytes()) + ".awb")
    return video, audio, digest(save.read_bytes()) if save.exists() else "none"


def cart_path(args, definition):
    option = OPEN_CARTS.get(definition["cart"])
    if option:
        return getattr(args, option)
    return args.carts / definition["cart"] if args.carts else None


def run_all(args, firmware, selected, root):
    """Maps each name that ran to its results; the rest did not run."""
    results = {}
    for definition in selected:
        name, after = definition["name"], definition["after"]
        cart = cart_path(args, definition)
        if cart is None or not cart.is_file() or (after and after not in results):
            continue
        directory = root / (after or name)
        directory.mkdir(exist_ok=True)
        try:
            video, audio, save = run_script(args.core, firmware, cart, definition, directory)
        except (AssertionError, OSError, RuntimeError, ValueError) as error:
            print(f"{name}: {error}", file=sys.stderr)
            continue
        results[name] = {"cart_sha256": digest(cart.read_bytes()), "video": video,
                         "audio": audio, "save_sha256": save}
    return results


def record(definition, result):
    merged = dict(definition, **result)
    order = DEFINITION[:3] + ("cart_sha256",) + DEFINITION[3:] + ("video", "audio", "save_sha256")
    return {key: merged[key] for key in order}


def capture(args, firmware_digests, results):
    missing = [definition["name"] for definition in SCRIPTS if definition["name"] not in results]
    for name in missing:
        print(f"replay missing: {name} did not run", file=sys.stderr)
    if missing:
        return 1
    document = {
        "baseline_commit": args.commit,
        "firmware": firmware_digests,
        "corrections": [],
        "scripts": [record(definition, results[definition["name"]]) for definition in SCRIPTS],
    }
    args.capture.write_text(json.dumps(document, indent=1) + "\n")
    print(f"replay: captured {len(SCRIPTS)} scripts from {args.commit}")
    return 0


STREAMS = ("video", "audio", "save")
STREAM_KEYS = {"video": "video", "audio": "audio", "save": "save_sha256"}


def stream_differs(expected, result, stream):
    """The first differing frame for video and audio, a bool for save, else a falsy value."""
    key = STREAM_KEYS[stream]
    if stream == "save":
        return result[key] != expected[key]
    return first_difference(expected[key], result[key])


def stream_problem(name, stream, frame):
    if stream == "save":
        return f"replay mismatch: {name}: save bytes differ"
    return f"replay mismatch: {name}: {stream} differs first at frame {frame}"


def compare(expected, definition, result, corrections, applied):
    """One message for each way this script differs from its baseline entry.

    A difference is accepted only when a correction names this script and
    stream and its candidate equals the run exactly."""
    name = expected["name"]
    if result["cart_sha256"] != expected["cart_sha256"]:
        return [f"replay mismatch: {name}: cartridge differs from baseline"]
    problems = []
    if any(definition[key] != expected[key] for key in DEFINITION):
        problems.append(f"replay mismatch: {name}: script definition differs from baseline")
    for stream in STREAMS:
        difference = stream_differs(expected, result, stream)
        if not difference:
            continue
        correction = corrections.get((name, stream))
        if correction is None:
            problems.append(stream_problem(name, stream, difference))
        elif correction["candidate"] != result[STREAM_KEYS[stream]]:
            problems.append(f"replay mismatch: {name}: {stream} differs from baseline "
                            "and the correction candidate does not match")
        else:
            applied.append((name, stream))
            print(f"replay corrected: {name}: {stream}: {correction['reason']}")
    return problems


def index_corrections(baseline_scripts, corrections):
    """Maps (script, stream) to its correction, plus a message for each malformed entry."""
    indexed, problems = {}, []
    names = {entry["name"] for entry in baseline_scripts}
    for correction in corrections:
        name, stream = correction.get("script"), correction.get("stream")
        if name not in names or stream not in STREAMS:
            problems.append(f"replay mismatch: {name}: correction names an unknown script or stream")
        elif not str(correction.get("reason", "")).strip() or "candidate" not in correction:
            problems.append(f"replay mismatch: {name}: {stream} correction needs a reason and a candidate")
        elif (name, stream) in indexed:
            problems.append(f"replay mismatch: {name}: {stream} has two corrections")
        else:
            indexed[(name, stream)] = correction
    return indexed, problems


def check(args, firmware_digests, baseline, required, results, corrections, applied):
    indexed, problems = index_corrections(baseline["scripts"], corrections)
    if firmware_digests != baseline["firmware"]:
        problems.append("replay mismatch: firmware differs from baseline")
    definitions = {definition["name"]: definition for definition in SCRIPTS}
    for expected in required:
        name = expected["name"]
        if name not in results:
            problems.append(f"replay missing: {name} did not run")
        else:
            problems += compare(expected, definitions[name], results[name], indexed, applied)
            problems += [f"replay mismatch: {name}: {stream} correction is stale"
                         for stream in STREAMS
                         if (name, stream) in indexed
                         and not stream_differs(expected, results[name], stream)]
    listed = {entry["name"] for entry in baseline["scripts"]}
    problems += [f"replay mismatch: {name}: script definition differs from baseline"
                 for name, definition in definitions.items()
                 if args.set in ("all", definition["set"]) and name not in listed]
    if not required:
        problems.append(f"replay missing: the baseline lists no {args.set} script")
    for problem in problems:
        print(problem, file=sys.stderr)
    if problems:
        return 1
    suffix = f" with {len(applied)} corrections" if applied else ""
    print(f"replay: {len(required)} scripts match baseline {baseline['baseline_commit']}{suffix}")
    return 0


PERTURB_NAMES = {"audio": "diag-landscape-direct", "save": "sram-write",
                 "stale-correction": "diag-landscape-direct",
                 "wrong-correction": "diag-landscape-direct",
                 "accepted-correction": "diag-landscape-direct"}


def perturb(required, kind, corrections):
    """Alters one expected value or injects one correction in the loaded copy;
    the baseline file is not written."""
    name = PERTURB_NAMES[kind]
    entry = next((entry for entry in required if entry["name"] == name), None)
    require(entry is not None, f"--perturb {kind} needs {name} in the selected set")
    if kind == "save":
        entry["save_sha256"] = "0" * 64
        return
    if kind == "stale-correction":
        # The baseline still matches the run, so this correction has nothing to correct.
        corrections.append({"script": name, "stream": "audio", "reason": "self-test",
                            "candidate": [[1, "0" * 16]]})
        return
    entry["audio"][0][1] = "0" * 16
    if kind == "wrong-correction":
        corrections.append({"script": name, "stream": "audio", "reason": "self-test",
                            "candidate": [[1, "1" * 16]]})


def parse_arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("core", type=Path)
    parser.add_argument("--carts", type=Path, help="directory of the generated cartridges")
    parser.add_argument("--aswan", type=Path, required=True)
    parser.add_argument("--sphinx", type=Path, required=True)
    parser.add_argument("--chips1", type=Path)
    parser.add_argument("--wondersnake", type=Path)
    parser.add_argument("--set", choices=("generated", "open", "all"), default="all")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--capture", type=Path, metavar="OUT")
    mode.add_argument("--baseline", type=Path, metavar="FILE")
    parser.add_argument("--commit", help="source commit of the captured core")
    parser.add_argument("--drop", metavar="NAME", choices=[entry["name"] for entry in SCRIPTS],
                        help="self-test: do not run this script but still require it")
    parser.add_argument("--perturb", choices=tuple(PERTURB_NAMES),
                        help="self-test: alter one expected digest or inject a correction")
    args = parser.parse_args()
    if bool(args.capture) != bool(args.commit):
        parser.error("--capture and --commit go together")
    if args.capture and (args.drop or args.perturb):
        parser.error("--drop and --perturb need --baseline")
    if args.capture and args.set != "all":
        parser.error("--capture records every script; --set must be all")
    return args


def main():
    args = parse_arguments()
    args.core = args.core.resolve()
    firmware = {"aswan": args.aswan, "sphinx": args.sphinx}
    firmware_digests = {f"{name}_sha256": digest(path.read_bytes())
                        for name, path in firmware.items()}
    corrections = []
    if args.capture:
        selected, baseline, required = SCRIPTS, None, []
    else:
        baseline = json.loads(args.baseline.read_text())
        corrections = list(baseline.get("corrections", []))
        required = [entry for entry in baseline["scripts"] if args.set in ("all", entry["set"])]
        if args.perturb:
            perturb(required, args.perturb, corrections)
        names = {entry["name"] for entry in required} - {args.drop}
        selected = [definition for definition in SCRIPTS if definition["name"] in names]
    with tempfile.TemporaryDirectory(prefix="awebird-replay-") as folder:
        results = run_all(args, firmware, selected, Path(folder))
    if args.capture:
        return capture(args, firmware_digests, results)
    applied = []
    if args.perturb == "accepted-correction" and "diag-landscape-direct" in results:
        # The candidate is the run itself, so the correction must be accepted.
        corrections.append({"script": "diag-landscape-direct", "stream": "audio",
                            "reason": "self-test", "candidate": results["diag-landscape-direct"]["audio"]})
    status = check(args, firmware_digests, baseline, required, results, corrections, applied)
    if args.perturb == "accepted-correction" and (
            status != 0 or ("diag-landscape-direct", "audio") not in applied):
        print("replay mismatch: accepted-correction self-test did not apply the correction",
              file=sys.stderr)
        return 1
    return status


if __name__ == "__main__":
    sys.exit(main())
