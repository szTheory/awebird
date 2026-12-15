"""Checks the V20 differences ledger and the provenance of tests/fixtures/v30mz.

usage: v30mz-ledger.py README VECTORS_INC SEQUENCES_INC DIRECTORY

Every row of the "## V20 differences" table must carry a source, a confidence
word and at least one vector id, and every id must be quoted in a vector file.
The directory may hold only its known files (dotfiles such as .DS_Store are ignored), and the license text must match
the SHA-256 the README states for it.
"""
import hashlib
import pathlib
import re
import sys

HEADING = "## V20 differences"
CONFIDENCE = {"HIGH", "MEDIUM-HIGH", "MEDIUM", "LOW-MEDIUM", "LOW"}
FILES = {"LICENSE.ws-test-suite", "README.md", "sequences.inc", "vectors.inc"}
ID = re.compile(r"`((?:hand|seq)/[^`\s]+)`")


def fail(message):
    sys.exit("v30mz_ledger: " + message)


def ledger_rows(readme):
    lines = readme.splitlines()
    if HEADING not in lines:
        fail("section '%s' was not found in the README" % HEADING)
    rows = []
    for line in lines[lines.index(HEADING) + 1:]:
        if line.startswith("## "):
            break
        if not line.startswith("|"):
            continue
        cells = [cell.strip() for cell in line.strip().strip("|").split("|")]
        if cells[0] in ("Form",) or set(cells[0]) <= {"-", " ", ":"}:
            continue
        rows.append(cells)
    if not rows:
        fail("the V20 differences table has no rows")
    return rows


def check_rows(rows, known_ids):
    for cells in rows:
        form = cells[0] or "<empty form>"
        if len(cells) != 5:
            fail("row '%s' has %d columns, expected 5" % (form, len(cells)))
        _, v20, v30, confidence, vectors = cells
        if not v20:
            fail("row '%s' has no V20 behavior" % form)
        match = re.search(r"Source:\s*(\S.*)", v30)
        if not match:
            fail("row '%s' has no source text ('Source: ...')" % form)
        if confidence not in CONFIDENCE:
            fail("row '%s' has confidence '%s', allowed: %s" %
                 (form, confidence, ", ".join(sorted(CONFIDENCE))))
        ids = ID.findall(vectors)
        if not ids:
            fail("row '%s' names no vector id" % form)
        for vector_id in ids:
            if vector_id not in known_ids:
                fail("row '%s' names vector '%s', which is in neither vectors.inc nor sequences.inc"
                     % (form, vector_id))


def check_directory(directory, readme):
    names = {entry.name for entry in directory.iterdir() if not entry.name.startswith(".")}  # OS metadata such as .DS_Store
    if names != FILES:
        extra, missing = sorted(names - FILES), sorted(FILES - names)
        fail("directory %s holds unexpected files %s and lacks %s" % (directory.name, extra, missing))
    stated = re.search(r"LICENSE\.ws-test-suite`\s*\(SHA-256\s+`([0-9a-f]{64})`", readme)
    if not stated:
        fail("the README states no SHA-256 for LICENSE.ws-test-suite")
    actual = hashlib.sha256((directory / "LICENSE.ws-test-suite").read_bytes()).hexdigest()
    if actual != stated.group(1):
        fail("LICENSE.ws-test-suite has SHA-256 %s, the README states %s" % (actual, stated.group(1)))


def main(argv):
    if len(argv) != 5:
        fail("usage: v30mz-ledger.py README VECTORS_INC SEQUENCES_INC DIRECTORY")
    readme_path, vectors, sequences, directory = (pathlib.Path(arg) for arg in argv[1:])
    readme = readme_path.read_text(encoding="utf-8")
    known = set()
    for path in (vectors, sequences):
        known.update(re.findall(r'"((?:hand|seq)/[^"]+)"', path.read_text(encoding="utf-8")))
    rows = ledger_rows(readme)
    check_rows(rows, known)
    check_directory(directory, readme)
    print("v30mz_ledger: %d rows, all vectors found, directory and license digest match" % len(rows))


main(sys.argv)
