#!/usr/bin/env python3
"""Prove the sweep classifier, guards and process containment on generated fixtures.

Every case runs a clean control first and then the planted mutation, so a gate
that passes without observing its failure is itself a failure. Only generated
fixtures and temporary directories are used; the owner corpus is never touched.
"""

import argparse
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
TESTS = ROOT / "tests"
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TESTS))

CASES = ("ladder", "setup", "timeout", "privacy", "unreadable", "stale",
         "predicates", "taxonomy", "accounting", "responds", "model",
         "dirty-tree", "ci", "explain")

# Assembled here so this file does not trip the guards it checks.
PLANTED = {
    "name": "private-cart-name.ws",
    "path": "/".join(["", "Users", "someone", "private", "cart.ws"]),
    "digest": "0f" * 32,
    "title": "Private Title",
}

# Populated by main() from the CLI arguments.
SWEEP = TOOLS / "sweep.py"
CORE = ROOT / "build" / "awebird_libretro.dylib"
FIXTURES = ROOT / "build" / "sweep-fixtures"
sweep = None


def expect(label, actual, wanted):
    if actual != wanted:
        raise SystemExit(f"sweep_selftest: {label}: got {actual!r}, wanted {wanted!r}")


def default_core():
    for name in ("awebird_libretro.dylib", "awebird_libretro.so"):
        candidate = ROOT / "build" / name
        if candidate.is_file():
            return candidate
    return ROOT / "build" / "awebird_libretro.dylib"


def load_sweep():
    global sweep
    spec = importlib.util.spec_from_file_location("sweep", SWEEP)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    sweep = module
    return module


def run_sweep(arguments, cwd=ROOT):
    command = [sys.executable, "-I", "-B", str(SWEEP)]
    command += [str(argument) for argument in arguments]
    return subprocess.run(command, cwd=cwd, capture_output=True, text=True, check=False)


def parse_counts(stdout, prefix):
    line = next((line for line in stdout.splitlines() if line.startswith(prefix)), "")
    return {token.split("=")[0]: int(token.split("=")[1])
            for token in line[len(prefix):].split() if "=" in token}


def synthetic_frame(width, height, pixels):
    """A frame tuple from row-major 24-bit pixel values."""
    raw = bytearray()
    for value in pixels:
        raw += bytes((value & 0xFF, (value >> 8) & 0xFF, (value >> 16) & 0xFF, 0))
    return (width, height, width * 4, bytes(raw))


# ---------------------------------------------------------------------------
# Cases
# ---------------------------------------------------------------------------


def case_ladder():
    with tempfile.TemporaryDirectory() as temporary:
        temporary = Path(temporary)
        carts = temporary / "carts"
        carts.mkdir()
        for name in ("awebird-landscape.ws", "sweep-uniform.ws"):
            shutil.copy(FIXTURES / name, carts / name)
        (carts / "sweep-refused.ws").write_bytes(b"\x00" * 15)
        out = temporary / "out"
        result = run_sweep(["--carts", carts, "--core", CORE, "--boot", "direct",
                            "--frames", 60, "--timeout", 30, "--jobs", 1, "--out", out])
        expect("ladder exit", result.returncode, 0)
        expect("ladder corpus", "sweep corpus: carts=3" in result.stdout, True)
        expect("ladder playable", "sweep playable: owner-marked only" in result.stdout, True)

        results = parse_counts(result.stdout, "sweep result:")
        rungs = parse_counts(result.stdout, "sweep rung:")
        expect("ladder result sum", sum(results.values()), 3)
        expect("ladder rung sum", sum(rungs.values()), 3)
        grouped = re.search(r"sweep grouped=(\d+) failed=(\d+)", result.stdout)
        expect("ladder grouped line", grouped is not None, True)
        expect("ladder grouped", grouped.group(1), grouped.group(2))

        rows = {path.stem: json.loads(path.read_text())
                for path in (out / "rows").glob("cart-*.json")}
        expect("ladder row count", len(rows), 3)
        # Sorted cart names: awebird-landscape, sweep-refused, sweep-uniform.
        landscape, refused, uniform = rows["cart-0001"], rows["cart-0002"], rows["cart-0003"]
        expect("ladder refused result", refused["result"], "refused")
        expect("ladder refused reason", refused["reason"], "size")
        expect("ladder refused rung", refused["rung"], "none")
        expect("ladder uniform result", uniform["result"], "completed")
        expect("ladder uniform rung", uniform["rung"], "video")
        expect("ladder landscape result", landscape["result"], "completed")
        expect("ladder landscape rung",
               sweep.RUNGS.index(landscape["rung"]) >= sweep.RUNGS.index("non-uniform"), True)
        expect("ladder landscape responds", landscape["rung"], "responds")

        run_root = next((out / "work").iterdir())
        idle = sweep.arm_dir(run_root, "cart-0001", "idle")
        scripted = sweep.arm_dir(run_root, "cart-0001", "scripted")
        expect("ladder arms distinct", idle != scripted, True)
        expect("ladder idle removed", idle.exists(), False)
        expect("ladder scripted removed", scripted.exists(), False)


def case_setup():
    with tempfile.TemporaryDirectory() as temporary:
        temporary = Path(temporary)
        empty = temporary / "empty"
        empty.mkdir()
        result = run_sweep(["--carts", empty, "--core", CORE, "--boot", "direct",
                            "--frames", 1, "--timeout", 10, "--jobs", 1,
                            "--out", temporary / "out-empty"])
        expect("setup empty exit", result.returncode != 0, True)
        expect("setup empty error", "sweep error: no cartridges" in result.stderr, True)
        expect("setup empty counts", "sweep corpus:" in result.stdout, False)

        result = run_sweep(["--carts", FIXTURES, "--core", temporary / "missing.dylib",
                            "--boot", "direct", "--frames", 1, "--timeout", 10,
                            "--jobs", 1, "--out", temporary / "out-core"])
        expect("setup core exit", result.returncode != 0, True)
        expect("setup core error", "sweep error: core not found" in result.stderr, True)
        expect("setup core counts", "sweep corpus:" in result.stdout, False)

        result = run_sweep(["--carts", FIXTURES, "--core", CORE, "--boot", "firmware",
                            "--aswan", temporary / "missing.bin", "--frames", 1,
                            "--timeout", 10, "--jobs", 1, "--out", temporary / "out-firmware"])
        expect("setup firmware exit", result.returncode != 0, True)
        expect("setup firmware error", "sweep error: firmware not found" in result.stderr, True)
        expect("setup firmware counts", "sweep corpus:" in result.stdout, False)


def case_timeout():
    result = sweep.run_child([sys.executable, "-c", "import time; time.sleep(30)"], 0.5)
    for attribute in ("timed_out", "returncode", "pid", "stdout", "stderr"):
        expect(f"timeout exposes {attribute}", hasattr(result, attribute), True)
    expect("timeout timed_out", result.timed_out, True)
    try:
        os.kill(result.pid, 0)
    except ProcessLookupError:
        reaped = True
    else:
        reaped = False
    expect("timeout reaped", reaped, True)
    expect("timeout none rung", sweep.timeout_row(None).rung, "none")
    with tempfile.TemporaryDirectory() as temporary:
        checkpoint = Path(temporary) / "row.json"
        checkpoint.write_text(json.dumps({"rung": "video"}))
        expect("timeout checkpoint rung", sweep.timeout_row(checkpoint).rung, "video")


def case_privacy():
    row = sweep.Row("cart-0001", "completed", "video", 60, False)
    row.name = PLANTED["name"]
    row.path = PLANTED["path"]
    row.size = 131072
    row.sha256 = PLANTED["digest"]
    row.title = PLANTED["title"]
    profile = sweep.Profile("direct", "auto", 60, 30, 1, "native", "disconnected", "auto")
    buffer = io.StringIO()
    with contextlib.redirect_stdout(buffer):
        rendered = sweep.render_public([row], profile)
    expect("privacy rendered", rendered, True)
    output = buffer.getvalue()
    for label, value in PLANTED.items():
        expect(f"privacy hides {label}", str(value) in output, False)
    expect("privacy hides size", "131072" in output, False)
    for line in output.splitlines():
        expect(f"privacy allowlist {line}", bool(re.fullmatch(r"sweep [a-z0-9 :=,@()._-]+", line)), True)

    with tempfile.TemporaryDirectory() as temporary:
        temporary = Path(temporary)
        carts = temporary / "carts"
        carts.mkdir()
        shutil.copy(FIXTURES / "sweep-uniform.ws", carts / "sweep-uniform.ws")
        out = temporary / "out"
        result = run_sweep(["--carts", carts, "--core", CORE, "--boot", "direct",
                            "--frames", 5, "--timeout", 30, "--jobs", 1, "--out", out])
        expect("privacy run exit", result.returncode, 0)
        expect("privacy rows mode",
               all((path.stat().st_mode & 0o777) == 0o600 for path in (out / "rows").glob("*.json")), True)
        expect("privacy rows dir mode", (out / "rows").stat().st_mode & 0o777, 0o700)
        expect("privacy ladder mode", (out / "ladder.txt").stat().st_mode & 0o777, 0o600)
        expect("privacy out mode", out.stat().st_mode & 0o777, 0o700)
        expect("privacy work mode", (out / "work").stat().st_mode & 0o777, 0o700)

        for label, guard in (("build", ROOT / "build" / "sweep-guard"),
                             ("root", ROOT / "sweep-guard")):
            if guard.exists():
                shutil.rmtree(guard)
            result = run_sweep(["--carts", carts, "--core", CORE, "--boot", "direct",
                                "--frames", 1, "--timeout", 10, "--jobs", 1, "--out", guard])
            expect(f"privacy guard {label} exit", result.returncode != 0, True)
            expect(f"privacy guard {label} error", "sweep error: output path" in result.stderr, True)
            expect(f"privacy guard {label} absent", guard.exists(), False)


def case_unreadable():
    if getattr(os, "geteuid", lambda: 0)() == 0:
        return  # root can read a 000 file, so the planted failure is not real
    with tempfile.TemporaryDirectory() as temporary:
        temporary = Path(temporary)
        carts = temporary / "carts"
        carts.mkdir()
        shutil.copy(FIXTURES / "sweep-uniform.ws", carts / "sweep-uniform.ws")
        locked = carts / "locked.ws"
        shutil.copy(FIXTURES / "sweep-uniform.ws", locked)
        locked.chmod(0)
        out = temporary / "out"
        try:
            result = run_sweep(["--carts", carts, "--core", CORE, "--boot", "direct",
                                "--frames", 5, "--timeout", 30, "--jobs", 1, "--out", out])
        finally:
            locked.chmod(0o600)
        expect("unreadable exit", result.returncode != 0, True)
        expect("unreadable corpus", "sweep corpus: carts=2" in result.stdout, True)
        expect("unreadable no path", str(carts) in result.stderr, False)
        expect("unreadable no name", "locked" in result.stderr, False)
        rows = {path.stem: json.loads(path.read_text())
                for path in (out / "rows").glob("cart-*.json")}
        expect("unreadable row count", len(rows), 2)
        # Sorted cart names: locked, sweep-uniform.
        expect("unreadable locked result", rows["cart-0001"]["result"], "harness-error")
        expect("unreadable readable result", rows["cart-0002"]["result"], "completed")


def case_stale():
    with tempfile.TemporaryDirectory() as temporary:
        temporary = Path(temporary)
        carts = temporary / "carts"
        carts.mkdir()
        shutil.copy(FIXTURES / "sweep-uniform.ws", carts / "sweep-uniform.ws")
        out = temporary / "out"
        rows = out / "rows"
        rows.mkdir(parents=True)
        planted = {"ordinal": "cart-0001", "result": "running", "rung": "responds",
                   "frames_run": 999, "changing": False}
        (rows / "cart-0001-idle.json").write_text(json.dumps(planted))
        (rows / "cart-0001-idle.digests").write_text(json.dumps([["a", "b"]]))
        (rows / "cart-0099.json").write_text(json.dumps(
            {"ordinal": "cart-0099", "result": "completed", "rung": "responds"}))
        # Kill the child before it can write its own checkpoint so a stale row
        # would decide the rung if it were not cleared first.
        result = run_sweep(["--carts", carts, "--core", CORE, "--boot", "direct",
                            "--frames", 1, "--timeout", 0.01, "--jobs", 1, "--out", out])
        expect("stale exit", result.returncode, 0)
        final = json.loads((rows / "cart-0001.json").read_text())
        expect("stale result", final["result"], "timeout")
        expect("stale rung", final["rung"], "none")
        expect("stale frames", final["frames_run"], 0)
        expect("stale extra row removed", (rows / "cart-0099.json").exists(), False)
        expect("stale arm removed", (rows / "cart-0001-idle.json").exists(), False)
        expect("stale digests removed", (rows / "cart-0001-idle.digests").exists(), False)


def case_predicates():
    uniform = synthetic_frame(2, 1, [0x123456, 0x123456])
    expect("predicates uniform not non-uniform", sweep.frame_non_uniform(uniform), False)
    expect("predicates uniform nonzero", sweep.frame_nonzero(uniform), True)
    blank = synthetic_frame(2, 1, [0, 0])
    expect("predicates blank zero", sweep.frame_nonzero(blank), False)
    two_shade = synthetic_frame(2, 1, [0, 0xFFFFFF])
    expect("predicates two-shade", sweep.frame_non_uniform(two_shade), True)
    expect("predicates silent not audio", sweep.audio_has_content(bytes(8)), False)
    expect("predicates constant not audio", sweep.audio_has_content(bytes([5] * 8)), False)
    expect("predicates varying audio", sweep.audio_has_content(bytes([0, 5] * 4)), True)
    expect("predicates one frame not changing", sweep.changing(["a"]), False)
    expect("predicates two frames changing", sweep.changing(["a", "b"]), True)


def case_taxonomy():
    with tempfile.TemporaryDirectory() as temporary:
        temporary = Path(temporary)
        carts = temporary / "carts"
        carts.mkdir()
        (carts / "refused.ws").write_bytes(b"\x00" * 15)
        landscape = bytearray((FIXTURES / "awebird-landscape.ws").read_bytes())
        hardware = bytearray(landscape)
        hardware[-9] = 2
        (carts / "hardware.ws").write_bytes(bytes(hardware))
        both = bytearray(hardware)
        both[-4] |= 2
        (carts / "both.ws").write_bytes(bytes(both))
        out = temporary / "out"
        result = run_sweep(["--carts", carts, "--core", CORE, "--boot", "direct",
                            "--frames", 1, "--timeout", 30, "--jobs", 1, "--out", out])
        expect("taxonomy exit", result.returncode, 0)
        rows = {path.stem: json.loads(path.read_text())
                for path in (out / "rows").glob("cart-*.json")}
        # Sorted cart names: both, hardware, refused.
        expect("taxonomy precedence", rows["cart-0001"]["reason"], "hardware")
        expect("taxonomy hardware", rows["cart-0002"]["reason"], "hardware")
        expect("taxonomy size", rows["cart-0003"]["reason"], "size")

    expect("taxonomy unknown", sweep.classify_refusal(["something unexpected"]),
           ("harness-error", None))
    expect("taxonomy extent token",
           sweep.REFUSAL_TOKENS.get(
               "cartridge SRAM extent does not match the declared save type"),
           "save")
    expect("taxonomy harness exit",
           sweep.exit_status([sweep.Row("x", "harness-error", "none")]), 1)
    expect("taxonomy firmware exit",
           sweep.exit_status([sweep.Row("x", "refused", "none", reason="firmware")]), 1)
    stop = "unsupported V30MZ instruction at 01234 (opcode f1, guest clock 42)"
    expect("taxonomy fault token", sweep.fault_token(stop), "unsupported-opcode")
    faulted = sweep.fault_row(stop, "video", 10)
    expect("taxonomy fault result", faulted.result, "fault")
    expect("taxonomy fault rung", faulted.rung, "video")
    expect("taxonomy fault group", sweep.first_fault_group(faulted), "fault:unsupported-opcode@video")
    unknown = "mystery stop at 01234 (opcode f1, guest clock 42)"
    expect("taxonomy unknown stop token", sweep.fault_token(unknown), "harness-error")
    expect("taxonomy unknown stop result", sweep.fault_row(unknown, "video").result, "harness-error")

    # A load-true cart whose first step faults never delivered a frame, so it
    # stays at rung none rather than being counted as admitted.
    tracker = sweep.RungTracker()
    expect("taxonomy tracker starts none", tracker.rung, "none")
    immediate = sweep.fault_row(stop, tracker.rung, 1)
    expect("taxonomy immediate fault rung", immediate.rung, "none")
    expect("taxonomy immediate fault group", sweep.first_fault_group(immediate),
           "fault:unsupported-opcode@none")
    tracker.observe(synthetic_frame(2, 1, [0, 0]), (), (2, 1))
    expect("taxonomy tracker delivered", tracker.rung, "video")

    # A saved row is a trust boundary: an open fault or reason token becomes a
    # harness error instead of being rendered verbatim.
    bad_fault = sweep.row_from_saved("x", {"result": "fault", "rung": "video",
                                           "fault": PLANTED["path"]})
    expect("taxonomy saved bad fault", bad_fault.result, "harness-error")
    bad_reason = sweep.row_from_saved("x", {"result": "refused", "rung": "none",
                                            "reason": PLANTED["path"]})
    expect("taxonomy saved bad reason", bad_reason.result, "harness-error")
    expect("taxonomy bad fault group",
           sweep.first_fault_group(sweep.Row("x", "fault", "video", fault=PLANTED["path"])),
           "fault:harness-error@video")


def case_accounting():
    expect("accounting duplicate",
           sweep.account_rows([sweep.Row("x", "completed", "video"),
                               sweep.Row("x", "completed", "video")]), False)
    expect("accounting bad result",
           sweep.account_rows([sweep.Row("x", "bogus", "video")]), False)
    expect("accounting bad rung",
           sweep.account_rows([sweep.Row("x", "completed", "bogus")]), False)
    expect("accounting good",
           sweep.account_rows([sweep.Row("x", "completed", "video")]), True)

    profile = sweep.Profile("direct", "auto", 1, 10, 1, "native", "disconnected", "auto")
    lines, error = sweep.build_summary(
        [sweep.Row("x", "fault", "bogus", 1, fault="unsupported-opcode")], profile)
    expect("accounting planted error", error is not None, True)
    expect("accounting planted lines", lines, None)
    expect("accounting closed group", sweep.closed_group("fault:unsupported-opcode@video"), True)
    expect("accounting open rung", sweep.closed_group("fault:unsupported-opcode@bogus"), False)
    expect("accounting open token", sweep.closed_group("fault:bogus@video"), False)
    expect("accounting closed completed",
           sweep.closed_group("completed@video:uniform"), True)


def case_responds():
    with tempfile.TemporaryDirectory() as temporary:
        temporary = Path(temporary)
        carts = temporary / "carts"
        carts.mkdir()
        shutil.copy(FIXTURES / "awebird-landscape.ws", carts / "awebird-landscape.ws")
        result = run_sweep(["--carts", carts, "--core", CORE, "--boot", "direct",
                            "--frames", 60, "--timeout", 30, "--jobs", 1,
                            "--out", temporary / "fixed"])
        expect("responds fixed exit", result.returncode, 0)
        expect("responds fixed rung", "responds=1" in result.stdout, True)
        result = run_sweep(["--carts", carts, "--core", CORE, "--boot", "direct",
                            "--frames", 60, "--timeout", 30, "--jobs", 1,
                            "--schedule", "none", "--out", temporary / "none"])
        expect("responds none exit", result.returncode, 0)
        expect("responds none rung", "responds=0" in result.stdout, True)
        expect("responds none changing", "sweep changing: carts=1" in result.stdout, True)

    merged = sweep.merge_arms(
        sweep.Row("cart-0001", "completed", "audio", 60, False),
        sweep.Row("cart-0001", "fault", "non-uniform", 30, False, fault="unsupported-opcode"))
    expect("responds merge result", merged.result, "fault")
    expect("responds merge rung", merged.rung, "audio")
    expect("responds merge not awarded", merged.responds, False)
    merged = sweep.merge_arms(
        sweep.Row("cart-0001", "completed", "video", 60, False),
        sweep.Row("cart-0001", "completed", "audio", 60, False))
    expect("responds merge2 result", merged.result, "completed")
    expect("responds merge2 rung", merged.rung, "audio")
    expect("responds differential same",
           sweep.differential([("a", "b")], [("a", "b")]), None)
    expect("responds differential differs",
           sweep.differential([("a", "b")], [("c", "d")]), 1)
    expect("responds in window", sweep.responds_awarded(6), True)
    expect("responds outside window", sweep.responds_awarded(118), False)

    # Only a completed differential may set responds; a stale or edited arm
    # rung is capped at audio before the merge.
    capped = sweep.merge_arms(
        sweep.Row("cart-0001", "completed", "audio", 60, False),
        sweep.Row("cart-0001", "completed", "responds", 60, False))
    expect("responds merge cap", capped.rung, "audio")
    expect("responds merge cap not awarded", capped.responds, False)
    faulted = sweep.award_responds(
        sweep.Row("cart-0001", "fault", "audio", 30, False, fault="unsupported-opcode"),
        6, sweep.PRESS_SCHEDULE)
    expect("responds fault withheld", faulted.rung, "audio")
    expect("responds fault input", faulted.input, "unproven")
    completed = sweep.award_responds(
        sweep.Row("cart-0001", "completed", "audio", 60, False), 6, sweep.PRESS_SCHEDULE)
    expect("responds completed awarded", completed.rung, "responds")
    expect("responds completed input", completed.input, "proven")
    outside = sweep.award_responds(
        sweep.Row("cart-0001", "completed", "audio", 60, False), 118, sweep.PRESS_SCHEDULE)
    expect("responds outside withheld", outside.rung, "audio")
    expect("responds outside input", outside.input, "unproven")

    expect("responds unload clean", sweep.unload_failure((), "video", 60), None)
    expect("responds unload failure",
           sweep.unload_failure(("could not write save",), "video", 60).result,
           "harness-error")


def case_model():
    color_image = bytearray(16)
    color_image[-9] = 1
    original_image = bytearray(16)
    original_image[-9] = 0
    expect("model auto color", sweep.resolve_model("auto", bytes(color_image)), "color")
    expect("model auto original", sweep.resolve_model("auto", bytes(original_image)), "original")
    expect("model auto short", sweep.resolve_model("auto", b"short"), "original")
    expect("model explicit original", sweep.resolve_model("original", bytes(color_image)), "original")
    expect("model explicit color", sweep.resolve_model("color", bytes(original_image)), "color")
    resolved = sweep.resolve_model("auto", bytes(color_image))
    options = {b"awebird_model": resolved.encode()}
    expect("model child option", options[b"awebird_model"], b"color")


def case_dirty_tree():
    with tempfile.TemporaryDirectory() as temporary:
        temporary = Path(temporary)
        repository = temporary / "repo"
        repository.mkdir()
        git = ["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid",
               "-c", "commit.gpgsign=false", "-c", "core.hooksPath=.nohooks"]
        expect("dirty init", subprocess.run(["git", "init", "-q"], cwd=repository).returncode, 0)
        (repository / "note.txt").write_text("first\n")
        expect("dirty add",
               subprocess.run(["git", "add", "note.txt"], cwd=repository).returncode, 0)
        expect("dirty commit",
               subprocess.run(git + ["commit", "-q", "-m", "first"], cwd=repository).returncode, 0)
        expect("dirty clean control", sweep.check_clean_tree(repository), True)
        (repository / "note.txt").write_text("modified\n")
        expect("dirty detected", sweep.check_clean_tree(repository), False)
        out = temporary / "out"
        result = run_sweep(["--carts", FIXTURES, "--core", CORE, "--boot", "direct",
                            "--frames", 1, "--timeout", 10, "--jobs", 1,
                            "--out", out, "--record"], cwd=repository)
        expect("dirty record exit", result.returncode != 0, True)
        expect("dirty record error",
               "sweep error: tracked tree is dirty" in result.stderr, True)
        expect("dirty ladder absent", (out / "ladder.txt").exists(), False)
        expect("dirty commit second",
               subprocess.run(git + ["commit", "-q", "-am", "second"], cwd=repository).returncode, 0)
        expect("dirty clean after", sweep.check_clean_tree(repository), True)


def case_ci():
    for path in sorted((ROOT / ".github" / "workflows").iterdir()):
        if path.is_file():
            expect(f"ci {path.name}", "tools/sweep.py" in path.read_text(), False)


def case_explain():
    result = subprocess.run([sys.executable, "-I", "-B", str(SWEEP), "--explain"],
                            cwd=ROOT, capture_output=True, text=True, check=False)
    expect("explain exit", result.returncode, 0)
    for phrase in (
        "video: a complete frame at the reported geometry with pitch at least width times four",
        "non-uniform: at least two distinct 24-bit pixel values in one frame",
        "audio: at least one nonzero sample and more than one distinct sample value",
        "changing: at least two distinct video frame digests in the window",
        "responds: the scripted arm diverges from the idle arm within 60 frames of a press",
        "playable: owner-marked only and never assigned by this tool",
    ):
        expect(f"explain {phrase}", phrase in result.stdout, True)
    precedence = next(line for line in result.stdout.splitlines()
                      if line.startswith("sweep precedence:"))
    tokens = [token.strip() for token in precedence.split(":", 1)[1].split(",")]
    expect("explain precedence", tokens,
           ["size", "frontend", "firmware", "hardware", "mapper", "save",
            "footer", "frontend", "resource", "fault"])


def parse_arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sweep", type=Path, default=TOOLS / "sweep.py")
    parser.add_argument("--core", type=Path, default=None)
    parser.add_argument("--fixtures", type=Path, default=ROOT / "build" / "sweep-fixtures")
    parser.add_argument("--case", choices=CASES + ("all",), default="all")
    return parser.parse_args()


def main():
    global SWEEP, CORE, FIXTURES
    arguments = parse_arguments()
    SWEEP = arguments.sweep.resolve()
    CORE = (arguments.core or default_core()).resolve()
    FIXTURES = arguments.fixtures.resolve()
    expect("sweep exists", SWEEP.is_file(), True)
    expect("core exists", CORE.is_file(), True)
    expect("fixtures exist", FIXTURES.is_dir(), True)
    load_sweep()
    names = CASES if arguments.case == "all" else (arguments.case,)
    for name in names:
        globals()["case_" + name.replace("-", "_")]()
    print(f"sweep_selftest: ok ({len(names)} cases)")


if __name__ == "__main__":
    main()
