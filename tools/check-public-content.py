#!/usr/bin/env python3
"""Check outgoing text for likely owner data without printing the matched bytes."""
import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

DIGEST = re.compile(rb"(?<![0-9a-fA-F])[0-9a-fA-F]{64}(?![0-9a-fA-F])")
DUMP = re.compile(
    rb"^\s*(?:(?:[0-9a-fA-F]{4,16}:\s*|[0-9a-fA-F]{6,16}\s{2,})"
    rb"(?:[0-9a-fA-F]{2,8}\s+){3,}[0-9a-fA-F]{2,8}\b"
    rb"|(?:[0-9a-fA-F]{2}\s+){7,}[0-9a-fA-F]{2}(?:\s|$))"
)
# A personal home directory. A preceding word character means a URL or a
# relative path; /home/runner is the hosted CI account.
HOME_PATH = re.compile(
    rb"(?<![A-Za-z0-9_.-])/(?:Users|home)/(?!runner(?![A-Za-z0-9._-]))[A-Za-z0-9._-]+"
    rb"|[A-Za-z]:\\Users\\[A-Za-z0-9._-]+"
)
ALLOWLIST = "tools/public-digest-allowlist.json"
DIFF_FLAGS = ("--no-renames", "--no-ext-diff", "--no-textconv", "--unified=0")


def git(*args, cwd):
    return subprocess.check_output(["git", *args], cwd=cwd)


def load_allowlist(data):
    entries = json.loads(data)
    if not isinstance(entries, dict):
        raise ValueError("expected a path-to-digests mapping")
    result = {}
    for path, digests in entries.items():
        if not path or path == ALLOWLIST or not isinstance(digests, list):
            raise ValueError("invalid public digest allowlist entry")
        encoded = set()
        for digest in digests:
            if not isinstance(digest, str) or not DIGEST.fullmatch(digest.encode("ascii")):
                raise ValueError("invalid digest in allowlist")
            encoded.add(digest.lower().encode("ascii"))
        result[path.encode("utf-8")] = encoded
    return result


def check_line(line, allowed):
    if DUMP.match(line):
        return "possible hex dump"
    if HOME_PATH.search(line):
        return "home directory path"
    if any(value.lower() not in allowed for value in DIGEST.findall(line)):
        return "unlisted 64-character digest"
    return None


def check_diff(diff, allowlist, label):
    path = b""
    in_hunk = False
    findings = set()
    for line in diff.splitlines():
        if line.startswith(b"diff --git "):
            in_hunk = False
            path = b""
        elif not in_hunk and line.startswith(b"+++ b/"):
            path = line[6:].removesuffix(b"\t")
        elif line.startswith(b"@@ "):
            in_hunk = True
        elif in_hunk and line.startswith(b"+") and path != ALLOWLIST.encode():
            finding = check_line(line[1:], allowlist.get(path, ()))
            if finding:
                findings.add((label, repr(path.decode("utf-8", errors="replace")), finding))
    return findings


def allowlist_at(revision, cwd):
    prefix = revision or ""
    spec = f"{prefix}:{ALLOWLIST}"
    if subprocess.run(["git", "cat-file", "-e", spec], cwd=cwd, stderr=subprocess.DEVNULL,
                      check=False).returncode:
        return {}
    return load_allowlist(git("show", spec, cwd=cwd))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group(required=True)
    modes.add_argument("--index", action="store_true")
    modes.add_argument("--outgoing", nargs=3, metavar=("NEW", "OLD", "REMOTE"))
    args = parser.parse_args()
    cwd = Path(git("rev-parse", "--show-toplevel", cwd=Path.cwd()).decode().strip())
    findings = set()
    if args.index:
        findings |= check_diff(git("diff", "--cached", *DIFF_FLAGS, cwd=cwd),
                               allowlist_at(None, cwd), "index")
    else:
        new, old, remote = args.outgoing
        exclusions = [f"--remotes={remote}"]
        if old.strip("0") and not subprocess.run(
            ["git", "cat-file", "-e", f"{old}^{{commit}}"], cwd=cwd,
            stderr=subprocess.DEVNULL, check=False
        ).returncode:
            exclusions.append(old)
        commits = git("rev-list", new, "--not", *exclusions, "--", cwd=cwd)
        for commit in commits.decode("ascii").splitlines():
            patch = git("diff-tree", "--root", "-m", "--no-commit-id", "-r", "-p",
                        *DIFF_FLAGS, commit, cwd=cwd)
            findings |= check_diff(patch, allowlist_at(commit, cwd), commit[:12])
            message = git("show", "-s", "--format=%B", commit, cwd=cwd)
            for line in message.splitlines():
                finding = check_line(line, ())
                if finding:
                    findings.add((commit[:12], "commit message", finding))

    for label, path, finding in sorted(findings):
        print(f"Public content check failed in {label} {path}: {finding}", file=sys.stderr)
    return bool(findings)


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (ValueError, subprocess.CalledProcessError):
        raise SystemExit("Public content check could not read Git data or the digest allowlist.")
