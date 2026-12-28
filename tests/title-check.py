#!/usr/bin/env python3
"""Accept and reject table for tools/check-title.sh, and a weakened copy it must catch."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SCRIPT = ROOT / "tools" / "check-title.sh"

# The reason each rejection must print on standard error.
FORMAT = "not a Conventional Commit title"
LINES = "more than one line"
PIPELINE = "pipeline work cuts no release"
SKIP = "CI skip token"
MARKER = "release marker"

# The body release-please writes for its own pull request.
RELEASE_BODY = """:robot: I have created a release *beep* *boop*
---


## [1.14.0](https://github.com/szTheory/awebird/compare/v1.13.0...v1.14.0) (2026-12-28)


### Features

* add the FuturoPlayer web module ([#11](https://github.com/szTheory/awebird/issues/11)) ([35977bb](https://github.com/szTheory/awebird/commit/35977bbd09583583323e870585dd6c54a2b13fc5))


### Bug Fixes

* **libretro:** keep the save on reset ([#12](https://github.com/szTheory/awebird/issues/12))

---
This PR was generated with [Release Please](https://github.com/googleapis/release-please). See [documentation](https://github.com/googleapis/release-please#release-please).
"""

PLAIN = "Reset dropped the save.\n"

ACCEPTED = [
    ("title without a scope", "feat: add rewind support", PLAIN),
    ("title with a scope", "fix(libretro): keep the save on reset", PLAIN),
    ("performance title", "perf(cpu): decode the prefix once", PLAIN),
    ("revert title", "revert: drop the rewind support", PLAIN),
    ("chore title", "chore: tidy the fixtures", PLAIN),
    ("refactor title", "refactor(audio): name the channel state", PLAIN),
    ("style title", "style: wrap a long line", PLAIN),
    ("ci title", "ci: check pull request titles", PLAIN),
    ("docs title", "docs: describe the release route", PLAIN),
    ("build title", "build: pin the toolchain", PLAIN),
    ("test title", "test: cover the title check", PLAIN),
    ("breaking title", "feat!: drop the old save layout", PLAIN),
    ("breaking title with a scope", "fix(libretro)!: rename the core option", PLAIN),
    ("breaking footer", "fix: refuse short save files",
     "Short files were padded.\n\nBREAKING CHANGE: short save files are refused.\n"),
    ("release pull request", "chore(main): release 1.14.0", RELEASE_BODY),
    ("type words in backticks", "docs: explain titles",
     "Use `feat:`, `fix:` or `feat!:`. `Release-As:` and `BEGIN_NESTED_COMMIT` are refused.\n"),
    ("words that only contain a type", "docs: explain labels",
     "The prefix: and hotfix: labels are not types, and a feature is not a marker.\n"),
    ("CRLF body", "fix: keep the save", "First line.\r\n\r\nSecond line.\r\n"),
    ("empty body", "fix: keep the save", ""),
]

REJECTED = [
    ("empty title", "", PLAIN, FORMAT),
    ("two-line title", "fix: keep the save\nfeat: add rewind", PLAIN, LINES),
    ("milestone title", "v1.13: playable breadth and frontend evidence", PLAIN, FORMAT),
    ("GitHub revert title", 'Revert "feat: add the FuturoPlayer web module"', PLAIN, FORMAT),
    ("capitalised subject", "fix: Keep the save", PLAIN, FORMAT),
    ("breaking pipeline title", "feat(ci)!: replace the workflow", PLAIN, PIPELINE),
]
REJECTED += [
    (f"{kind} with the {scope} scope", f"{kind}({scope}): change the pipeline", PLAIN, PIPELINE)
    for kind in ("feat", "fix", "perf")
    for scope in ("ci", "release", "build", "test", "docs")
]
for token in ("[skip ci]", "[ci skip]", "[no ci]", "[skip actions]", "[actions skip]",
              "[SKIP CI]", "skip-checks: true", "skip-checks:true"):
    REJECTED.append((f"{token} in the title", f"docs: note {token}", PLAIN, SKIP))
    REJECTED.append((f"{token} in the body", "docs: add a note", f"A note.\n\n{token}\n", SKIP))
# GitHub re-wraps the body, so a marker in the middle of a line counts too.
REJECTED += [
    (f"{marker!r} in body prose", "docs: add a note", f"This mentions {marker} in passing.\n", MARKER)
    for marker in ("feat:", "feature:", "Feat:", "feat(cpu):", "fix:", "perf:", "revert:",
                   "fix(ui)!:", "chore!:", "foo!:", "Release-As:", "release-as:", "RELEASE-AS:",
                   "BEGIN_NESTED_COMMIT", "begin_nested_commit")
]
REJECTED += [
    ("marker at the start of a line", "docs: add a note", "fix: keep the save\n", MARKER),
    ("marker in a list", "docs: add a note", "- feat: add rewind\n", MARKER),
    ("marker after a tab", "docs: add a note", "Note:\tfeat: add rewind\n", MARKER),
    ("marker in a CRLF body", "docs: add a note", "A note.\r\nfeat: add rewind\r\n", MARKER),
]


def wrong_rows(script):
    """Map each row the script gets wrong to what it did instead."""
    wrong = {}
    rows = [(*row, None) for row in ACCEPTED] + REJECTED
    for label, title, body, reason in rows:
        result = subprocess.run(["sh", str(script), title], input=body.encode(),
                                capture_output=True, check=False)
        stderr = result.stderr.decode(errors="replace")
        if reason is None:
            right = result.returncode == 0
        else:
            right = result.returncode == 1 and reason in stderr
        if not right:
            wrong[label] = f"exit {result.returncode}: {stderr.strip()}"
    return wrong


class TitleCheck(unittest.TestCase):
    maxDiff = None

    def test_table(self):
        self.assertEqual(wrong_rows(SCRIPT), {})

    def test_removing_the_body_marker_check_is_caught(self):
        lines = SCRIPT.read_text().splitlines(keepends=True)
        found = [index for index, line in enumerate(lines) if 'grep -Eiq "$release"' in line]
        self.assertEqual(len(found), 1, "the body release-marker test was not found")
        # The test is the grep line and the fail line it guards.
        del lines[found[0]:found[0] + 2]
        with tempfile.TemporaryDirectory() as temporary:
            weakened = Path(temporary) / "check-title.sh"
            weakened.write_text("".join(lines))
            wrong = wrong_rows(weakened)
        self.assertEqual(sorted(wrong), sorted(row[0] for row in REJECTED if row[3] == MARKER))


if __name__ == "__main__":
    unittest.main()
