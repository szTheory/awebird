#!/usr/bin/env python3
"""Build, check and publish the public release set.

  release.py package BUILD_DIR LEG_DIR   zip one built core and record how it was built
  release.py assemble LEGS_DIR DIST_DIR  join both platforms into the four public files
  release.py check DIR                   check a release set without the network
  release.py open                        create this run's tag and draft release
  release.py upload DIST_DIR             put the four files on the draft
  release.py publish-prerelease          make the draft public, never Latest
  release.py verify DIST_DIR             download the public files and compare them
  release.py cleanup                     remove this run's rehearsal releases and tags

Exit status 0 on success, 1 with "release: REASON" lines on standard error, 2 on
usage. The commands that reach GitHub read the run's GITHUB_* variables, and the
gh CLI reads GH_TOKEN.
"""
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# Platform to core file name. The asset names carry no version: they are links
# that people and scripts keep.
PLATFORMS = {"linux-x86_64": "awebird_libretro.so", "macos-arm64": "awebird_libretro.dylib"}
INFO = "awebird_libretro.info"
RECEIPT = "release-receipt.json"
SUMS = "SHA256SUMS"
REHEARSAL = "rehearsal-"
SCOPE = ("A release is promoted only after these files were downloaded back and each core "
         "loaded with generated cartridges. This does not cover owner hardware, game "
         "compatibility or timing.")
# A new or deleted release can take a moment to show in the release list.
ATTEMPTS = 6
PAUSE_SECONDS = 5


class Refusal(Exception):
    """Why a command stopped. Each reason is printed on its own line."""

    def __init__(self, *reasons):
        super().__init__(*reasons)
        self.reasons = reasons


def zip_name(platform):
    return f"awebird-libretro-{platform}.zip"


def asset_names():
    """The public set, in upload order: the checksums go last."""
    return [zip_name(platform) for platform in PLATFORMS] + [RECEIPT, SUMS]


def digest(data):
    return hashlib.sha256(data).hexdigest()


def env(name):
    value = os.environ.get(name)
    if not value:
        raise Refusal(f"{name} is not set")
    return value


def version():
    return (ROOT / "version.txt").read_text(encoding="utf-8").strip()


def gh(method, path, fields=None, upload=None, paginate=False):
    """Every GitHub API call. Returns the decoded reply, or None for an empty one."""
    command = ["gh", "api", "--method", method, path]
    for key, value in (fields or {}).items():
        if isinstance(value, bool):
            command += ["-F", f"{key}={str(value).lower()}"]
        else:
            command += ["-f", f"{key}={value}"]
    if upload:
        command += ["-H", "Content-Type: application/octet-stream", "--input", str(upload)]
    if paginate:
        command += ["--paginate", "--slurp"]
    result = subprocess.run(command, capture_output=True, check=False)
    if result.returncode:
        reply = b" ".join((result.stderr + b" " + result.stdout).split()).decode(errors="replace")
        raise Refusal(f"gh {method} {path} failed: {reply}")
    if not result.stdout.strip():
        return None
    value = json.loads(result.stdout)
    return [item for page in value for item in page] if paginate else value


def fetch(url):
    """A public download, with no token and no cookie: what any user gets."""
    request = urllib.request.Request(url, headers={"User-Agent": "awebird-release"})
    try:
        with urllib.request.urlopen(request, timeout=60) as response:
            return response.read()
    except OSError as error:
        raise Refusal(f"download failed: {url}: {error}") from error


def runner():
    image = [os.environ.get(name) for name in ("ImageOS", "ImageVersion")]
    return " ".join(image) if all(image) else "local"


def compiler(build):
    files = sorted(Path(build).glob("CMakeFiles/*/CMakeCCompiler.cmake"))
    if not files:
        raise Refusal("the build directory has no CMakeCCompiler.cmake")
    text = files[-1].read_text(encoding="utf-8")
    found = [re.search(rf'set\(CMAKE_C_COMPILER_{key} "([^"]+)"\)', text) for key in ("ID", "VERSION")]
    if not all(found):
        raise Refusal("the build directory does not record the compiler id and version")
    return {"id": found[0][1], "version": found[1][1]}


def package(build, leg):
    build, leg = Path(build), Path(leg)
    found = [(platform, build / name) for platform, name in PLATFORMS.items() if (build / name).is_file()]
    if len(found) != 1:
        raise Refusal("the build directory needs exactly one libretro core")
    platform, core = found[0]
    members = {core.name: core.read_bytes(),
               INFO: (ROOT / "libretro" / INFO).read_bytes(),
               "LICENSE": (ROOT / "LICENSE").read_bytes()}
    facts = {"platform": platform, "zip": zip_name(platform),
             "members": {name: digest(data) for name, data in members.items()},
             "runner": runner(), "compiler": compiler(build)}
    leg.mkdir(parents=True, exist_ok=True)
    # Fixed time, system and modes: the same inputs give the same bytes.
    with zipfile.ZipFile(leg / facts["zip"], "w") as archive:
        for name, data in members.items():
            entry = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            entry.create_system = 3
            entry.external_attr = (0o100755 if name == core.name else 0o100644) << 16
            entry.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(entry, data, compresslevel=9)
    (leg / "leg.json").write_text(json.dumps(facts, indent=2) + "\n", encoding="utf-8")
    print(f"packaged {facts['zip']}")


def release_tag():
    if os.environ.get("GITHUB_REF_TYPE") == "tag":
        return env("GITHUB_REF_NAME")
    return f"{REHEARSAL}{env('GITHUB_RUN_ID')}-{env('GITHUB_RUN_ATTEMPT')}"


def assemble(legs, dist):
    found = {}
    for path in sorted(Path(legs).rglob("leg.json")):
        facts = json.loads(path.read_text(encoding="utf-8"))
        if facts["platform"] not in PLATFORMS or facts["platform"] in found:
            raise Refusal(f"unknown or repeated platform {facts['platform']}")
        found[facts["platform"]] = (path.parent, facts)
    if set(found) != set(PLATFORMS):
        raise Refusal(f"assemble needs {' and '.join(PLATFORMS)}, found: {', '.join(found) or 'none'}")
    dist = Path(dist)
    dist.mkdir(parents=True, exist_ok=True)
    if any(dist.iterdir()):
        raise Refusal("the output directory is not empty")
    assets = {}
    for platform in PLATFORMS:
        data = (found[platform][0] / zip_name(platform)).read_bytes()
        (dist / zip_name(platform)).write_bytes(data)
        assets[zip_name(platform)] = {"size": len(data), "sha256": digest(data)}
    receipt = {
        "version": version(),
        "tag": release_tag(),
        "commit": env("GITHUB_SHA"),
        "run": f"{env('GITHUB_SERVER_URL')}/{env('GITHUB_REPOSITORY')}/actions/runs/{env('GITHUB_RUN_ID')}",
        "assets": assets,
        "cores": [found[platform][1] for platform in PLATFORMS],
        "scope": SCOPE,
    }
    (dist / RECEIPT).write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    (dist / SUMS).write_text("".join(f"{digest((dist / name).read_bytes())}  {name}\n"
                                     for name in asset_names() if name != SUMS), encoding="utf-8")
    print(f"assembled {receipt['tag']} at {receipt['commit']}")


def set_problems(dist):
    """Exactly the four public files, none of them empty."""
    names = {path.name for path in dist.iterdir()}
    problems = [f"missing asset {name}" for name in asset_names() if name not in names]
    problems += [f"unexpected asset {name}" for name in sorted(names - set(asset_names()))]
    problems += [f"empty asset {name}" for name in asset_names()
                 if name in names and not ((dist / name).is_file() and (dist / name).stat().st_size)]
    return problems


def checksum_problems(dist):
    listed = {}
    for line in (dist / SUMS).read_text(encoding="utf-8").splitlines():
        match = re.fullmatch(r"([0-9a-f]{64})  (.+)", line)
        if not match or match[2] in listed:
            return [f"{SUMS} holds a malformed or repeated line"]
        listed[match[2]] = match[1]
    if set(listed) != set(asset_names()) - {SUMS}:
        return [f"{SUMS} does not list exactly the other three assets"]
    return [f"checksum mismatch for {name}" for name, value in listed.items()
            if digest((dist / name).read_bytes()) != value]


def check(directory):
    dist = Path(directory)
    problems = set_problems(dist) or checksum_problems(dist)
    if problems:
        raise Refusal(*problems)
    print(f"checked {len(asset_names())} assets in {dist}")


def output(name, value):
    with open(env("GITHUB_OUTPUT"), "a", encoding="utf-8") as stream:
        stream.write(f"{name}={value}\n")


def latest():
    return gh("GET", f"repos/{env('GITHUB_REPOSITORY')}/releases/latest")["tag_name"]


def releases():
    """Every release, drafts included when the token can write."""
    return gh("GET", f"repos/{env('GITHUB_REPOSITORY')}/releases?per_page=100", paginate=True)


def tag_commit(tag):
    """The commit a tag reaches, through any annotated tag objects."""
    repo = env("GITHUB_REPOSITORY")
    target = gh("GET", f"repos/{repo}/git/ref/tags/{tag}")["object"]
    while target["type"] == "tag":
        target = gh("GET", f"repos/{repo}/git/tags/{target['sha']}")["object"]
    return target["sha"]


def find_draft(tag):
    """The one draft for TAG, if it and the tag both name this run's commit."""
    commit = env("GITHUB_SHA")
    for attempt in range(ATTEMPTS):
        if attempt:
            time.sleep(PAUSE_SECONDS)
        found = [release for release in releases() if release["tag_name"] == tag]
        if found:
            break
    if len(found) != 1:
        raise Refusal(f"expected exactly one release for {tag}, found {len(found)}")
    release = found[0]
    if not release["draft"]:
        raise Refusal(f"the release for {tag} is not a draft")
    if release["target_commitish"] != commit:
        raise Refusal(f"the draft for {tag} targets {release['target_commitish']}, not {commit}")
    named = tag_commit(tag)
    if named != commit:
        raise Refusal(f"tag {tag} names {named}, not {commit}")
    return release


def open_release():
    if os.environ.get("GITHUB_REF_TYPE") != "branch":
        raise Refusal("only a branch rehearsal can open a release; publishing a tag is not available yet")
    repo, commit, tag = env("GITHUB_REPOSITORY"), env("GITHUB_SHA"), release_tag()
    before = latest()
    # Written first, so cleanup can still compare Latest after a failure below.
    output("tag", tag)
    output("latest_before", before)
    gh("POST", f"repos/{repo}/git/refs", {"ref": f"refs/tags/{tag}", "sha": commit})
    created = gh("POST", f"repos/{repo}/releases", {
        "tag_name": tag, "target_commitish": commit, "name": f"Rehearsal {tag}",
        "body": "A publishing rehearsal. The run that created it removes it.",
        "draft": True, "prerelease": True, "make_latest": "false"})
    draft = find_draft(tag)
    if draft["id"] != created["id"]:
        raise Refusal(f"the draft listed for {tag} is not the one this run created")
    print(f"opened draft {draft['id']} for {tag}; Latest is {before}")


def upload(dist):
    repo, tag, dist = env("GITHUB_REPOSITORY"), env("RELEASE_TAG"), Path(dist)
    missing = [name for name in asset_names() if not (dist / name).is_file()]
    if missing:
        raise Refusal(*(f"missing asset {name}" for name in missing))
    release = find_draft(tag)["id"]
    existing = {asset["name"]: asset["id"]
                for asset in gh("GET", f"repos/{repo}/releases/{release}/assets?per_page=100")}
    for name in asset_names():
        if name in existing:
            gh("DELETE", f"repos/{repo}/releases/assets/{existing[name]}")
        gh("POST", f"https://uploads.github.com/repos/{repo}/releases/{release}/assets?name={name}",
           upload=dist / name)
        print(f"uploaded {name}")


def publish_prerelease():
    repo, tag = env("GITHUB_REPOSITORY"), env("RELEASE_TAG")
    release = find_draft(tag)["id"]
    before = latest()
    gh("PATCH", f"repos/{repo}/releases/{release}",
       {"draft": False, "prerelease": True, "make_latest": "false"})
    state = gh("GET", f"repos/{repo}/releases/{release}")
    if state["draft"] or not state["prerelease"]:
        raise Refusal(f"the release for {tag} is not a published prerelease")
    after = latest()
    if after != before:
        raise Refusal(f"Latest moved from {before} to {after}")
    print(f"published {tag} as a prerelease; Latest is still {after}")


def verify(dist):
    repo, tag, before = env("GITHUB_REPOSITORY"), env("RELEASE_TAG"), env("LATEST_BEFORE")
    server, dist = env("GITHUB_SERVER_URL"), Path(dist)
    names = sorted(asset["name"] for asset in gh("GET", f"repos/{repo}/releases/tags/{tag}")["assets"])
    if names != sorted(asset_names()):
        raise Refusal(f"the release for {tag} holds {', '.join(names) or 'nothing'}, not the four assets")
    with tempfile.TemporaryDirectory() as directory:
        for name in asset_names():
            data = fetch(f"{server}/{repo}/releases/download/{tag}/{name}")
            if data != (dist / name).read_bytes():
                raise Refusal(f"the downloaded {name} differs from the built one")
            (Path(directory) / name).write_bytes(data)
        check(directory)
    after = latest()
    if after != before:
        raise Refusal(f"Latest moved from {before} to {after}")
    print(f"verified the public downloads of {tag}; Latest is still {after}")


def cleanup():
    if os.environ.get("GITHUB_REF_TYPE") != "branch":
        raise Refusal("cleanup runs on a branch rehearsal only")
    repo = env("GITHUB_REPOSITORY")
    # The trailing hyphen keeps run 12 from matching run 123.
    prefix = f"{REHEARSAL}{env('GITHUB_RUN_ID')}-"

    def remaining():
        found = [release for release in releases() if release["tag_name"].startswith(prefix)]
        refs = gh("GET", f"repos/{repo}/git/matching-refs/tags/{prefix}", paginate=True)
        return found, [ref["ref"].removeprefix("refs/tags/") for ref in refs]

    def own(tag):
        if not tag.startswith(prefix):
            raise Refusal(f"refusing to delete {tag}: this run did not create it")
        return tag

    found, tags = remaining()
    for release in found:
        tag = own(release["tag_name"])
        gh("DELETE", f"repos/{repo}/releases/{release['id']}")
        print(f"deleted release {release['id']} for {tag}")
    for tag in tags:
        gh("DELETE", f"repos/{repo}/git/refs/tags/{own(tag)}")
        print(f"deleted tag {tag}")
    for attempt in range(ATTEMPTS):
        if attempt:
            time.sleep(PAUSE_SECONDS)
        found, tags = remaining()
        if not found and not tags:
            break
    else:
        raise Refusal(f"releases or tags starting {prefix} are still there")
    after, before = latest(), os.environ.get("LATEST_BEFORE")
    if after.startswith(REHEARSAL):
        raise Refusal(f"Latest is the rehearsal {after}")
    if before and after != before:
        raise Refusal(f"Latest moved from {before} to {after}")
    print(f"no release or tag starts {prefix}; Latest is {after}")


COMMANDS = {
    "package": (package, 2),
    "assemble": (assemble, 2),
    "check": (check, 1),
    "open": (open_release, 0),
    "upload": (upload, 1),
    "publish-prerelease": (publish_prerelease, 0),
    "verify": (verify, 1),
    "cleanup": (cleanup, 0),
}


def main(arguments):
    command = COMMANDS.get(arguments[0]) if arguments else None
    if command is None or len(arguments) - 1 != command[1]:
        print(__doc__, file=sys.stderr)
        return 2
    try:
        command[0](*arguments[1:])
    except Refusal as refusal:
        for reason in refusal.reasons:
            print(f"release: {reason}", file=sys.stderr)
        return 1
    except (OSError, KeyError, ValueError, zipfile.BadZipFile) as error:
        print(f"release: {type(error).__name__}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
