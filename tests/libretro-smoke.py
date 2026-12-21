"""Decode a headless RetroArch capture into a pass/fail verdict.

The verdict is decoded out of the capture; a RetroArch log line, exit code or
callback count is never a pass condition. The smoke proves the direct-boot
frontend and recorder path only. `--check-receipt` validates a written receipt
against the required schema so a green run cannot be read as a pass while an
identity field or the scope statement is missing.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile


PREFIX = "frontend-smoke:"
SCOPE = "Proves the direct-boot frontend and recorder path only; not the owner's firmware or game route, and not timing, FPS or latency."
GEOMETRY = (224, 144)
SAMPLE_RATE = 48000
CHANNELS = 2
DEFAULT_MAX_FRAMES = 120
LAUNCH_TIMEOUT = 120
DECODE_TIMEOUT = 60
PATH = "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"
CASE_DIRECTORIES = ("home", "config", "cache", "data", "saves", "states", "system",
                    "logs", "autoconfig")
INPUT_KEYS = [{"frame": 0, "action": 1, "param_num": 273},
              {"frame": 0, "action": 1, "param_num": 120}]
NONE_KEYS = [{"frame": 0, "action": 1, "param_num": 0}]
# Each planted mode names the arm A cart attribute, the arm A key file and
# whether arm A's capture is removed after the launch. Arm B is always the
# landscape cart with the no-press key file, so it is the clean control.
PERTURBATIONS = {
    "no-input": {"cart": "landscape", "keys": "keys-none.json", "unlink": False},
    "silent-audio": {"cart": "speaker", "keys": "keys-none.json", "unlink": False},
    "uniform-video": {"cart": "uniform", "keys": "keys-none.json", "unlink": False},
    "missing-capture": {"cart": "landscape", "keys": "keys-input.json", "unlink": True},
}
# Every receipt key. The four identity digests and the three version strings
# are always present; the decode-derived fields are null only when the verdict
# is not pass, because an absent capture cannot be measured.
RECEIPT_FIELDS = ("core_sha256", "retroarch_sha256", "retroarch_version",
                  "ffmpeg_sha256", "ffmpeg_version", "ffprobe_sha256",
                  "ffprobe_version", "geometry", "frames", "streams",
                  "distinct_signatures", "pcm", "scope", "verdict")
SHA256_FIELDS = ("core_sha256", "retroarch_sha256", "ffmpeg_sha256", "ffprobe_sha256")
VERSION_FIELDS = ("retroarch_version", "ffmpeg_version", "ffprobe_version")
DECODE_FIELDS = ("geometry", "frames", "streams", "distinct_signatures", "pcm")
WRITE_INPUTS = ("retroarch", "core", "landscape", "uniform", "speaker")


def fail(tokens, token):
    """Appends one bare token per failed gate; repeated failures are one token."""
    if token not in tokens:
        tokens.append(token)


def run(command, *, timeout=DECODE_TIMEOUT, text=True):
    """Runs an argv list without a shell and reports failure as None."""
    try:
        return subprocess.run(command, check=False, capture_output=True,
                              timeout=timeout, text=text)
    except (OSError, subprocess.TimeoutExpired):
        return None


def file_digest(path):
    with path.open("rb") as handle:
        return hashlib.file_digest(handle, "sha256").hexdigest()


def binary_version(path, flag):
    """The first output line carrying a version number, else the first line.

    RetroArch's first line is the banner ``RetroArch - Frontend for libretro``;
    its version is on a later line, so line 0 alone would carry no version.
    """
    result = run([str(path), flag], timeout=30)
    if result is None or result.returncode != 0:
        return ""
    lines = result.stdout.splitlines()
    for line in lines:
        if re.search(r"\d+\.\d+", line):
            return line.strip()
    return lines[0].strip() if lines else ""


def preflight(args):
    """Checks every input in order; a missing input names exactly one token."""
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        return None, PREFIX + " missing-ffmpeg"
    ffprobe = shutil.which("ffprobe")
    if not ffprobe:
        return None, PREFIX + " missing-ffprobe"
    if not args.retroarch.is_file() or not os.access(args.retroarch, os.X_OK):
        return None, PREFIX + " missing-retroarch"
    if not args.core.is_file():
        return None, PREFIX + " missing-core"
    for fixture in (args.landscape, args.uniform, args.speaker):
        if not fixture.is_file():
            return None, PREFIX + " missing-fixture"
    return (ffmpeg, ffprobe), None


def write_retroarch_cfg(root, keys_file):
    autoconfig = root / "autoconfig"
    saves = root / "saves"
    states = root / "states"
    system = root / "system"
    logs = root / "logs"
    remapping = root / "config"
    lines = [
        'video_driver = "sdl2"',
        'menu_driver = "rgui"',
        'ui_companion_enable = "false"',
        'ui_companion_start_on_boot = "false"',
        'audio_driver = "sdl2"',
        'input_driver = "test"',
        'input_joypad_driver = "test"',
        f'test_input_file_general = "{keys_file}"',
        'input_autodetect_enable = "false"',
        'input_player1_up = "up"',
        'input_player1_a = "x"',
        'input_player1_x = "s"',
        f'joypad_autoconfig_dir = "{autoconfig}"',
        f'savefile_directory = "{saves}"',
        f'savestate_directory = "{states}"',
        f'system_directory = "{system}"',
        f'runtime_log_directory = "{logs}"',
        f'input_remapping_directory = "{remapping}"',
        'config_save_on_exit = "false"',
        'content_history_enable = "false"',
        'auto_overrides_enable = "false"',
        'auto_remaps_enable = "false"',
        'auto_shaders_enable = "false"',
        'quit_on_close_content = 0',
        'video_fullscreen = "false"',
        'video_gpu_record = "false"',
        'savestate_auto_load = "false"',
        'savestate_auto_save = "false"',
    ]
    (root / "retroarch.cfg").write_text("\n".join(lines) + "\n")


def write_record_cfg(root):
    lines = [
        'vcodec = "ffv1"',
        'acodec = "pcm_s16le"',
        'format = "matroska"',
        'pix_fmt = "bgr0"',
    ]
    (root / "record.cfg").write_text("\n".join(lines) + "\n")


def write_case(root, keys_name):
    """Writes one fresh case tree; RetroArch rewrites its .opt and playlists."""
    for name in CASE_DIRECTORIES:
        (root / name).mkdir()
    options = root / "config" / "retroarch" / "config" / "AweBird"
    options.mkdir(parents=True)
    (options / "AweBird.opt").write_text(
        'awebird_boot = "direct"\n'
        'awebird_frame_rate = "native"\n'
        'awebird_headphones = "disconnected"\n'
        'awebird_model = "original"\n'
        'awebird_orientation = "auto"\n')
    (root / "keys-input.json").write_text(
        json.dumps(INPUT_KEYS, separators=(",", ":")) + "\n")
    (root / "keys-none.json").write_text(
        json.dumps(NONE_KEYS, separators=(",", ":")) + "\n")
    write_retroarch_cfg(root, root / keys_name)
    write_record_cfg(root)


def launch(args, root, capture, cart):
    """Launches RetroArch with an argv list and an explicit child environment."""
    environment = {
        "PATH": PATH,
        "HOME": str(root / "home"),
        "XDG_CONFIG_HOME": str(root / "config"),
        "XDG_CACHE_HOME": str(root / "cache"),
        "XDG_DATA_HOME": str(root / "data"),
        "TMPDIR": str(root),
        "SDL_VIDEODRIVER": "dummy",
        "SDL_AUDIODRIVER": "dummy",
        "SDL_RENDER_DRIVER": "software",
        "QT_QPA_PLATFORM": "offscreen",
        "LC_ALL": "C",
    }
    command = [
        str(args.retroarch),
        "--config", str(root / "retroarch.cfg"),
        "--verbose",
        "-L", str(args.core),
        str(cart),
        f"--max-frames={args.max_frames}",
        "--record", str(capture),
        "--recordconfig", str(root / "record.cfg"),
    ]
    try:
        subprocess.run(command, check=False, capture_output=True, text=True,
                       timeout=LAUNCH_TIMEOUT, env=environment)
    except (OSError, subprocess.TimeoutExpired):
        pass


def probe(ffprobe, arguments):
    result = run([ffprobe, "-v", "error", *arguments])
    if result is None or result.returncode != 0:
        return None
    return result.stdout.strip()


def probe_video(ffprobe, capture):
    output = probe(ffprobe, ["-select_streams", "v:0",
                             "-show_entries", "stream=codec_name,width,height,pix_fmt",
                             "-of", "csv=p=0", str(capture)])
    if not output:
        return None
    fields = output.split(",")
    if len(fields) < 4:
        return None
    try:
        return {"codec_name": fields[0], "width": int(fields[1]),
                "height": int(fields[2]), "pix_fmt": fields[3]}
    except ValueError:
        return None


def probe_audio(ffprobe, capture):
    output = probe(ffprobe, ["-select_streams", "a:0",
                             "-show_entries", "stream=codec_name,sample_rate,channels",
                             "-of", "csv=p=0", str(capture)])
    if not output:
        return None
    fields = output.split(",")
    if len(fields) < 3:
        return None
    try:
        return {"codec_name": fields[0], "sample_rate": int(fields[1]),
                "channels": int(fields[2])}
    except ValueError:
        return None


def probe_frames(ffprobe, capture):
    output = probe(ffprobe, ["-count_frames", "-select_streams", "v:0",
                             "-show_entries", "stream=nb_read_frames",
                             "-of", "csv=p=0", str(capture)])
    if not output:
        return None
    try:
        return int(output)
    except ValueError:
        return None


def decodable(ffprobe, capture):
    output = probe(ffprobe, ["-show_entries", "format=format_name",
                             "-of", "csv=p=0", str(capture)])
    return bool(output)


def capture_ready(capture):
    return capture.is_file() and capture.stat().st_size > 0


def has_non_uniform_frame(ffmpeg, capture):
    """True when any decoded frame has YMAX greater than YMIN."""
    result = run([ffmpeg, "-hide_banner", "-i", str(capture), "-map", "0:v",
                  "-vf", "signalstats,metadata=print", "-f", "null", "-"])
    if result is None:
        return None
    output = result.stdout + result.stderr
    for block in re.split(r"frame:\s*\d+", output)[1:]:
        ymin = re.search(r"lavfi\.signalstats\.YMIN=(-?\d+)", block)
        ymax = re.search(r"lavfi\.signalstats\.YMAX=(-?\d+)", block)
        if ymin and ymax and int(ymax.group(1)) > int(ymin.group(1)):
            return True
    return False


def pcm_statistics(ffmpeg, capture):
    """Decodes the signed-16 PCM track and reports nonzero and distinct counts."""
    result = run([ffmpeg, "-v", "error", "-i", str(capture), "-map", "0:a",
                  "-f", "s16le", "-acodec", "pcm_s16le", "-"], text=False)
    if result is None or result.returncode != 0:
        return None
    data = result.stdout
    count = len(data) // 2
    samples = struct.unpack(f"<{count}h", data[:count * 2])
    return {"samples": count, "nonzero": sum(1 for value in samples if value),
            "distinct": len(set(samples))}


def frame_signatures(ffmpeg, capture):
    """The set of per-frame MD5 signatures; comment lines are skipped."""
    result = run([ffmpeg, "-v", "error", "-i", str(capture), "-map", "0:v",
                  "-f", "framemd5", "-"])
    if result is None or result.returncode != 0:
        return None
    signatures = set()
    for line in result.stdout.splitlines():
        if not line or line.startswith("#"):
            continue
        fields = line.split(",")
        if len(fields) >= 6:
            signatures.add(fields[5].strip())
    return signatures


def decode_arm(ffprobe, ffmpeg, capture, tokens):
    """Returns the decoded fields for one arm, or None when the capture is unusable."""
    if not capture_ready(capture) or not decodable(ffprobe, capture):
        fail(tokens, "missing-capture")
        return None
    video = probe_video(ffprobe, capture)
    audio = probe_audio(ffprobe, capture)
    if video is None or audio is None:
        fail(tokens, "recorder-error")
    elif (video["codec_name"] != "ffv1"
          or audio["codec_name"] != "pcm_s16le"
          or audio["sample_rate"] != SAMPLE_RATE
          or audio["channels"] != CHANNELS):
        fail(tokens, "recorder-error")
    return {
        "video": video,
        "audio": audio,
        "frames": probe_frames(ffprobe, capture),
        "signatures": frame_signatures(ffmpeg, capture) if video is not None else None,
    }


def validate_receipt(document, require_pass):
    """Returns every problem in a receipt; an empty list means complete.

    Every field is always required and the scope must match exactly. The
    decode-derived fields may be null when the verdict is not pass; a pass
    receipt must measure them, and require_pass also demands the paired
    differential so a planted failure receipt is never accepted as a pass.
    """
    if not isinstance(document, dict):
        return ["receipt is not a JSON object"]
    problems = []
    missing = [field for field in RECEIPT_FIELDS if field not in document]
    if missing:
        problems.append("missing fields: " + ", ".join(missing))
    for field in SHA256_FIELDS:
        value = document.get(field)
        if not isinstance(value, str) or re.fullmatch(r"[0-9a-f]{64}", value) is None:
            problems.append(field + " is not a lowercase 64-hex digest")
    for field in VERSION_FIELDS:
        value = document.get(field)
        if not isinstance(value, str) or not value.strip():
            problems.append(field + " is not a non-empty string")
    if document.get("scope") != SCOPE:
        problems.append("scope is not the qualified scope sentence")

    verdict = document.get("verdict")
    passing = verdict == "pass"
    if not passing and not (isinstance(verdict, list) and verdict
                            and all(isinstance(token, str) for token in verdict)):
        problems.append("verdict is neither pass nor a non-empty token list")
    if require_pass and not passing:
        problems.append("verdict is not pass")
    for field in DECODE_FIELDS:
        if passing and document.get(field) is None:
            problems.append(field + " is null on a pass receipt")

    geometry = document.get("geometry")
    if geometry is not None:
        if not isinstance(geometry, dict):
            problems.append("geometry is not an object")
        else:
            if geometry.get("declared") != f"{GEOMETRY[0]}x{GEOMETRY[1]}":
                problems.append("geometry.declared is not the declared geometry")
            decoded = geometry.get("decoded")
            if (not isinstance(decoded, str)
                    or re.fullmatch(r"[0-9]+x[0-9]+", decoded) is None):
                problems.append("geometry.decoded is not a WxH shape")

    frames = document.get("frames")
    if frames is not None:
        if not isinstance(frames, int) or isinstance(frames, bool):
            problems.append("frames is not an integer")
        elif passing and frames <= 0:
            problems.append("frames is not a positive integer")

    streams = document.get("streams")
    if streams is not None and not isinstance(streams, dict):
        problems.append("streams is not an object")

    signatures = document.get("distinct_signatures")
    if signatures is not None:
        if not isinstance(signatures, dict):
            problems.append("distinct_signatures is not an object")
        elif require_pass:
            for field, minimum in (("input", 2), ("input_only", 1)):
                value = signatures.get(field)
                if (not isinstance(value, int) or isinstance(value, bool)
                        or value < minimum):
                    problems.append(
                        f"distinct_signatures.{field} is not at least {minimum}")

    pcm = document.get("pcm")
    if pcm is not None:
        if not isinstance(pcm, dict):
            problems.append("pcm is not an object")
        else:
            for field in ("samples", "nonzero", "distinct"):
                value = pcm.get(field)
                if (not isinstance(value, int) or isinstance(value, bool)
                        or value < 0):
                    problems.append(f"pcm.{field} is not a non-negative integer")
            if passing and isinstance(pcm.get("distinct"), int) and pcm["distinct"] < 1:
                problems.append("pcm.distinct is not at least 1")
    return problems


def check_receipt(path):
    """Validates a written receipt; any problem is one receipt-incomplete line."""
    try:
        document = json.loads(path.read_text())
    except (OSError, ValueError):
        print(PREFIX + " receipt-incomplete", file=sys.stderr)
        return 1
    if validate_receipt(document, require_pass=True):
        print(PREFIX + " receipt-incomplete", file=sys.stderr)
        return 1
    print(PREFIX + " pass")
    return 0


def write_receipt(path, document):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(document, indent=1) + "\n")


def main():
    args = parse_arguments()
    if args.check_receipt is not None:
        return check_receipt(args.check_receipt)
    # Remove a receipt left by an earlier run before doing anything else, so a
    # failure that never reaches write_receipt cannot leave a stale pass behind.
    args.receipt.unlink(missing_ok=True)
    tools, problem = preflight(args)
    if problem:
        print(problem, file=sys.stderr)
        return 1
    ffmpeg, ffprobe = tools

    perturbation = PERTURBATIONS[args.perturb] if args.perturb else None
    input_cart = getattr(args, perturbation["cart"]) if perturbation else args.landscape
    input_keys = perturbation["keys"] if perturbation else "keys-input.json"
    input_root = Path(tempfile.mkdtemp(prefix="awebird-smoke-"))
    input_capture = input_root / "capture.mkv"
    write_case(input_root, input_keys)
    launch(args, input_root, input_capture, input_cart)
    if perturbation and perturbation["unlink"]:
        input_capture.unlink(missing_ok=True)

    control_root = Path(tempfile.mkdtemp(prefix="awebird-smoke-"))
    control_capture = control_root / "capture.mkv"
    write_case(control_root, "keys-none.json")
    launch(args, control_root, control_capture, args.landscape)

    tokens = []
    input_arm = decode_arm(ffprobe, ffmpeg, input_capture, tokens)
    control_arm = decode_arm(ffprobe, ffmpeg, control_capture, tokens)

    geometry = None
    frames = None
    streams = None
    pcm = None
    signatures = None

    if input_arm is not None:
        video, audio = input_arm["video"], input_arm["audio"]
        streams = {"video": video, "audio": audio}
        if video is not None:
            geometry = {"declared": f"{GEOMETRY[0]}x{GEOMETRY[1]}",
                        "decoded": f"{video['width']}x{video['height']}"}
            if (video["width"], video["height"]) != GEOMETRY:
                fail(tokens, "geometry-mismatch")
        frames = input_arm["frames"]
        if frames != args.max_frames:
            fail(tokens, "frame-count")
        if video is not None:
            non_uniform = has_non_uniform_frame(ffmpeg, input_capture)
            if non_uniform is None:
                fail(tokens, "recorder-error")
            elif not non_uniform:
                fail(tokens, "uniform-video")
        if audio is not None:
            pcm = pcm_statistics(ffmpeg, input_capture)
            if pcm is None:
                fail(tokens, "recorder-error")
            elif pcm["nonzero"] == 0 or pcm["distinct"] <= 1:
                fail(tokens, "silent-audio")

    input_signatures = input_arm["signatures"] if input_arm else None
    control_signatures = control_arm["signatures"] if control_arm else None
    # A decoded arm with no signatures means ffmpeg's frame decode failed; an
    # absent arm already named missing-capture, so it is not reported twice.
    if input_arm is not None and input_arm["video"] is not None and input_signatures is None:
        fail(tokens, "recorder-error")
    if control_arm is not None and control_arm["video"] is not None and control_signatures is None:
        fail(tokens, "recorder-error")
    if input_signatures is not None and control_signatures is not None:
        signatures = {
            "input": len(input_signatures),
            "control": len(control_signatures),
            "input_only": len(input_signatures - control_signatures),
        }
        if len(input_signatures) < 2 or not (input_signatures - control_signatures):
            fail(tokens, "missing-input-cue")

    receipt = {
        "core_sha256": file_digest(args.core),
        "retroarch_sha256": file_digest(args.retroarch),
        "retroarch_version": binary_version(args.retroarch, "--version"),
        "ffmpeg_sha256": file_digest(Path(ffmpeg)),
        "ffmpeg_version": binary_version(Path(ffmpeg), "-version"),
        "ffprobe_sha256": file_digest(Path(ffprobe)),
        "ffprobe_version": binary_version(Path(ffprobe), "-version"),
        "geometry": geometry,
        "frames": frames,
        "streams": streams,
        "distinct_signatures": signatures,
        "pcm": pcm,
        "scope": SCOPE,
        "verdict": "pass" if not tokens else list(tokens),
    }
    # Print the named failure tokens and case directories before validating or
    # writing the receipt, so a failing run reports its own gate rather than
    # being preempted by a schema token.
    if tokens:
        for token in tokens:
            print(PREFIX + " " + token, file=sys.stderr)
        print(f"case directories: {input_root} {control_root}", file=sys.stderr)
    if validate_receipt(receipt, require_pass=False):
        print(PREFIX + " receipt-incomplete", file=sys.stderr)
        return 1
    write_receipt(args.receipt, receipt)
    if tokens:
        return 1
    print(PREFIX + " pass")
    return 0


def parse_arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--retroarch", type=Path)
    parser.add_argument("--core", type=Path)
    parser.add_argument("--landscape", type=Path)
    parser.add_argument("--uniform", type=Path)
    parser.add_argument("--speaker", type=Path)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--receipt", type=Path, metavar="PATH",
                      help="write this run's receipt")
    mode.add_argument("--check-receipt", type=Path, metavar="PATH",
                      help="validate a written receipt against its schema")
    parser.add_argument("--max-frames", type=int, default=DEFAULT_MAX_FRAMES)
    parser.add_argument("--perturb", choices=tuple(PERTURBATIONS),
                        help="self-test: run one planted failure mode")
    args = parser.parse_args()
    if args.max_frames < 1:
        parser.error("--max-frames must be positive")
    if args.receipt is not None:
        missing = [name for name in WRITE_INPUTS if getattr(args, name) is None]
        if missing:
            parser.error("write mode needs " + ", ".join(
                "--" + name.replace("_", "-") for name in missing))
    for attribute in WRITE_INPUTS + ("receipt", "check_receipt"):
        value = getattr(args, attribute)
        if value is not None:
            setattr(args, attribute, value.resolve())
    return args


if __name__ == "__main__":
    sys.exit(main())
