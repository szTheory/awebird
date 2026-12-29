#!/usr/bin/env python3
"""Build, check and publish the public release set.

  release.py package BUILD_DIR LEG_DIR   zip one built core and record how it was built
  release.py assemble LEGS_DIR DIST_DIR  join both platforms into the four public files
  release.py check DIR                   check a release set without the network
  release.py open                        on a branch, create this run's tag and draft;
                                         on a tag, find release-please's draft
  release.py upload DIST_DIR             put the four files on the draft
  release.py publish-prerelease          make the draft public, never Latest
  release.py verify DIST_DIR             download the public files, compare and attest
                                         them, and load this host's core
  release.py promote                     on a tag, make its verified release Latest
  release.py cleanup                     remove this run's rehearsal releases and tags

Exit status 0 on success, 1 with "release: REASON" lines on standard error, 2 on
usage. The commands that reach GitHub read the run's GITHUB_* variables, and the
gh CLI reads GH_TOKEN.
"""
import hashlib
import importlib.util
import json
import os
import re
import struct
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
MANIFEST = ".release-please-manifest.json"
REHEARSAL = "rehearsal-"
SCOPE = ("A release is promoted only after these files were downloaded back and each core "
         "loaded with generated cartridges. This does not cover owner hardware, game "
         "compatibility or timing.")
# The floors the cores declare. Only the runner systems are exercised.
GLIBC_CEILING = (2, 33)
MACOS_MINIMUM = (11, 0)
# Below the smallest cartridge a core accepts, so an appended one cannot hide.
# Raise it deliberately when the core grows.
CORE_LIMIT = 224 * 1024
# The open firmware CMakeLists.txt pins: what it is, its variable, its size.
FIRMWARE = (("Metis ASWAN", "metis_sha256", 4096), ("Metis SPHINX", "color_firmware_sha", 8192))
# Older gh reads --signer-workflow as a pattern, and older still can pass with no
# attestation at all (GHSA-mm27-mwq9-fr5g, GHSA-fgw4-v983-mgp8).
MINIMUM_GH = (2, 97, 0)
SIGNER = ".github/workflows/release.yml"
# The platform whose core a host can load.
HOSTS = {"linux": "linux-x86_64", "darwin": "macos-arm64"}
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


def gh_cli(*arguments):
    """The gh commands that are not API calls."""
    return subprocess.run(["gh", *map(str, arguments)], capture_output=True, check=False, timeout=120)


def one_line(data):
    return " ".join(data.decode(errors="replace").split())


def script(name, *arguments):
    """Run one of this repository's Python scripts and require it to succeed."""
    result = subprocess.run([sys.executable, "-B", str(ROOT / name), *map(str, arguments)],
                            capture_output=True, check=False, timeout=120)
    if result.returncode:
        raise Refusal(f"{name} failed: {one_line(result.stderr)[-600:]}")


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


def pinned_images(tree):
    """The firmware digests CMakeLists.txt pins, read from it and never copied."""
    text = (tree / "CMakeLists.txt").read_text(encoding="utf-8")
    images = []
    for label, variable, size in FIRMWARE:
        pin = re.search(variable + r' STREQUAL "([0-9a-f]{64})"', text)
        if not pin:
            raise Refusal(f"CMakeLists.txt does not pin the {label} firmware")
        images.append((label, size, pin[1]))
    return images


def home_path_pattern(tree):
    """The personal home directory pattern of the public content guard."""
    spec = importlib.util.spec_from_file_location("check_public_content",
                                                  tree / "tools" / "check-public-content.py")
    guard = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(guard)
    return guard.HOME_PATH


def holds_image(data, size, value):
    """Whether any SIZE-byte window of DATA has the SHA-256 VALUE."""
    view = memoryview(data)
    return any(hashlib.sha256(view[start:start + size]).hexdigest() == value
               for start in range(len(data) - size + 1))


def member_problems(name, entries, core):
    """Each zip holds its three files once, and nothing else."""
    wanted = (core, INFO, "LICENSE")
    problems, seen = [], set()
    for entry in entries:
        if entry in seen:
            problems.append(f"{name}: duplicate member {entry}")
        elif entry.endswith("/"):
            problems.append(f"{name}: unexpected directory {entry}")
        elif entry not in wanted:
            problems.append(f"{name}: unexpected member {entry}")
        seen.add(entry)
    return problems + [f"{name}: missing member {entry}" for entry in wanted if entry not in seen]


def elf_problems(data):
    """An x86-64 ELF core that loads with the declared glibc or an older one."""
    if not (len(data) >= 64 and data[:6] == b"\x7fELF\x02\x01" and struct.unpack_from("<H", data, 18)[0] == 62):
        return ["is not an x86-64 ELF core"], None
    needed = [tuple(map(int, found.split(b".")))
              for found in re.findall(rb"GLIBC_([0-9]+(?:\.[0-9]+)+)", data)]
    if not needed:
        return ["names no glibc version"], None
    floor = ".".join(map(str, max(needed)))
    if max(needed) > GLIBC_CEILING:
        return [f"needs glibc {floor}, above {'.'.join(map(str, GLIBC_CEILING))}"], None
    return [], f"glibc {floor}"


def macho_minimum(data):
    """The minos of LC_BUILD_VERSION, or None when no command records it."""
    offset = 32
    for _ in range(struct.unpack_from("<I", data, 16)[0]):
        if offset + 8 > len(data):
            break
        command, size = struct.unpack_from("<II", data, offset)
        if command == 0x32 and offset + 16 <= len(data):
            minimum = struct.unpack_from("<I", data, offset + 12)[0]
            return minimum >> 16, (minimum >> 8) & 0xFF
        if size < 8:
            break
        offset += size
    return None


def macho_problems(data):
    """An arm64 Mach-O core that declares exactly the macOS floor."""
    if not (len(data) >= 32 and struct.unpack_from("<II", data) == (0xFEEDFACF, 0x0100000C)):
        return ["is not an arm64 Mach-O core"], None
    minimum = macho_minimum(data)
    if minimum is None:
        return ["declares no minimum macOS"], None
    if minimum != MACOS_MINIMUM:
        return [f"declares minimum macOS {'.'.join(map(str, minimum))}, "
                f"not {'.'.join(map(str, MACOS_MINIMUM))}"], None
    return [], f"minimum macOS {'.'.join(map(str, minimum))}"


def core_problems(data, platform, images, home_path):
    problems, floor = (elf_problems if platform == "linux-x86_64" else macho_problems)(data)
    if len(data) > CORE_LIMIT:
        problems.append(f"is {len(data)} bytes, above {CORE_LIMIT}")
    problems += [f"holds the {label} firmware image"
                 for label, size, value in images if holds_image(data, size, value)]
    if home_path.search(data):
        problems.append("holds a personal home path")
    return problems, floor


def zip_problems(dist, platform, tree, images, home_path):
    name, core = zip_name(platform), PLATFORMS[platform]
    try:
        with zipfile.ZipFile(dist / name) as archive:
            entries = archive.infolist()
            problems = member_problems(name, [entry.filename for entry in entries], core)
            # A wrong member list makes the content rules meaningless.
            if problems:
                return problems
            members = {entry.filename: archive.read(entry) for entry in entries}
    except zipfile.BadZipFile:
        return [f"{name}: is not a readable zip"]
    for member, source in ((INFO, tree / "libretro" / INFO), ("LICENSE", tree / "LICENSE")):
        if member in members and members[member] != source.read_bytes():
            problems.append(f"{name}: {member} differs from the source tree")
    if core in members:
        found, floor = core_problems(members[core], platform, images, home_path)
        problems += [f"{name}: {core} {problem}" for problem in found]
        if not found:
            print(f"{name}: {core} is {len(members[core])} bytes, {floor}")
    return problems


def receipt_problems(dist, expected_version):
    """The receipt's version, sizes and digests are those of this set."""
    try:
        receipt = json.loads((dist / RECEIPT).read_text(encoding="utf-8"))
        assets, cores = receipt["assets"], {core["zip"]: core["members"] for core in receipt["cores"]}
        problems = []
        if receipt["version"] != expected_version:
            problems.append(f"{RECEIPT}: the version is not {expected_version}")
        for name in map(zip_name, PLATFORMS):
            data = (dist / name).read_bytes()
            if assets.get(name) != {"size": len(data), "sha256": digest(data)}:
                problems.append(f"{RECEIPT}: the size or digest of {name} does not match")
            with zipfile.ZipFile(dist / name) as archive:
                actual = {entry.filename: digest(archive.read(entry)) for entry in archive.infolist()}
            if cores.get(name) != actual:
                problems.append(f"{RECEIPT}: the member digests of {name} do not match")
    except (ValueError, KeyError, TypeError, AttributeError, zipfile.BadZipFile):
        return [f"{RECEIPT}: is not a readable receipt"]
    return problems


def check(directory, tree=ROOT, images=None):
    """The offline rules for a release set.

    Unknown firmware and games cannot be recognised by scanning. What keeps them
    out is the public-tree build, the exact member list, byte equality with the
    tree for the text files and the size limit on a core. The scan only catches
    the open firmware this repository pins, built into a core.
    """
    dist = Path(directory)
    images = pinned_images(tree) if images is None else images
    problems = set_problems(dist) or checksum_problems(dist)
    if problems:
        raise Refusal(*problems)
    expected = (tree / "version.txt").read_text(encoding="utf-8").strip()
    info = (tree / "libretro" / INFO).read_text(encoding="utf-8")
    if re.findall(r'(?m)^\s*display_version\s*=\s*"([^"]*)"', info) != [expected]:
        problems.append(f"{INFO} display_version is not {expected}")
    home_path = home_path_pattern(tree)
    for platform in PLATFORMS:
        problems += zip_problems(dist, platform, tree, images, home_path)
    # A broken zip has its own reason; the receipt cannot be compared with it.
    problems = problems or receipt_problems(dist, expected)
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


def require_tag_commit(tag):
    commit, named = env("GITHUB_SHA"), tag_commit(tag)
    if named != commit:
        raise Refusal(f"tag {tag} names {named}, not {commit}")


def require_asset_set(tag, assets):
    names = sorted(asset["name"] for asset in assets)
    if names != sorted(asset_names()):
        raise Refusal(f"the release for {tag} holds {', '.join(names) or 'nothing'}, not the four assets")


def find_draft(tag):
    """The one draft for TAG, if it and the tag both name this run's commit."""
    commit = env("GITHUB_SHA")
    for attempt in range(ATTEMPTS):
        if attempt:
            time.sleep(PAUSE_SECONDS)
        found = [release for release in releases() if release["tag_name"] == tag]
        if found:
            break
    # A published release is never changed, and its tag never moves.
    if not all(release["draft"] for release in found):
        raise Refusal(f"the release for {tag} is already published; only the verify and promote jobs "
                      "of the run that published it can be re-run, otherwise release the next patch version")
    if len(found) != 1:
        raise Refusal(f"expected exactly one release for {tag}, found {len(found)}")
    release = found[0]
    if release["target_commitish"] != commit:
        raise Refusal(f"the draft for {tag} targets {release['target_commitish']}, not {commit}")
    require_tag_commit(tag)
    return release


def version_tag():
    """This run's tag, which has to be a plain release tag."""
    tag = env("GITHUB_REF_NAME")
    if not re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", tag):
        raise Refusal(f"{tag} is not a vX.Y.Z release tag")
    return tag


def open_tag():
    """Publishing: release-please made the tag and its draft, so nothing is created."""
    tag = version_tag()
    manifest = json.loads((ROOT / MANIFEST).read_text(encoding="utf-8"))
    for source, found in (("version.txt", version()), (MANIFEST, manifest.get("."))):
        if tag != f"v{found}":
            raise Refusal(f"{source} holds {found}, not the version of {tag}")
    before = latest()
    find_draft(tag)
    output("tag", tag)
    output("latest_before", before)
    print(f"found the draft for {tag}; Latest is {before}")


def open_release():
    kind = os.environ.get("GITHUB_REF_TYPE")
    if kind == "tag":
        open_tag()
    elif kind == "branch":
        open_rehearsal()
    else:
        raise Refusal("GITHUB_REF_TYPE is neither branch nor tag")


def open_rehearsal():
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


def require_gh():
    needed = ".".join(map(str, MINIMUM_GH))
    reply = gh_cli("--version").stdout.decode(errors="replace")
    found = re.match(r"gh version ([0-9]+)\.([0-9]+)\.([0-9]+)\b", reply)
    if not found:
        raise Refusal(f"cannot read the gh version; attestations need {needed} or newer")
    if tuple(map(int, found.groups())) < MINIMUM_GH:
        raise Refusal(f"gh {'.'.join(found.groups())} is older than {needed}")


def check_attestations(downloads, platform):
    """Every download attests to this workflow, ref and commit, and a changed one does not."""
    require_gh()
    repo, ref, commit = env("GITHUB_REPOSITORY"), env("GITHUB_REF"), env("GITHUB_SHA")

    def attested(path):
        return gh_cli("attestation", "verify", path, "--repo", repo,
                      "--signer-workflow", f"{repo}/{SIGNER}", "--source-ref", ref,
                      "--source-digest", commit, "--deny-self-hosted-runners")

    for name in asset_names():
        result = attested(downloads / name)
        if result.returncode:
            raise Refusal(f"no attestation from this workflow, ref and commit verifies {name}: "
                          f"{one_line(result.stderr)}")
        print(f"release: attestation verified {name}")
    # The refusal below means something only because the same command passed above.
    name = zip_name(platform)
    with tempfile.TemporaryDirectory() as directory:
        tampered = Path(directory) / name
        tampered.write_bytes((downloads / name).read_bytes() + b"\0")
        if not attested(tampered).returncode:
            raise Refusal(f"gh accepted a modified copy of {name}")
    print("release: tampered copy refused")


def load_core(archive, platform):
    """The downloaded core loads and runs generated cartridges, without firmware."""
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        with zipfile.ZipFile(archive) as opened:
            opened.extractall(work)
        core = work / PLATFORMS[platform]
        carts = []
        for name, flags in (("landscape", []), ("portrait", ["--portrait"]), ("sram", ["--sram"])):
            carts.append(work / f"{name}.ws")
            script("tools/generate-diagnostic.py", carts[-1], *flags)
        script("tests/libretro-abi.py", core, *carts, "")
        script("tests/version.py", "core", core, ROOT / "version.txt")
    print("release: core loads")


def verify(dist):
    repo, tag, before = env("GITHUB_REPOSITORY"), env("RELEASE_TAG"), env("LATEST_BEFORE")
    server, dist = env("GITHUB_SERVER_URL"), Path(dist)
    platform = HOSTS.get(sys.platform)
    if not platform:
        raise Refusal(f"no released core runs on {sys.platform}")
    require_asset_set(tag, gh("GET", f"repos/{repo}/releases/tags/{tag}")["assets"])
    with tempfile.TemporaryDirectory() as directory:
        for name in asset_names():
            data = fetch(f"{server}/{repo}/releases/download/{tag}/{name}")
            if data != (dist / name).read_bytes():
                raise Refusal(f"the downloaded {name} differs from the built one")
            (Path(directory) / name).write_bytes(data)
        check(directory)
        check_attestations(Path(directory), platform)
        load_core(Path(directory) / zip_name(platform), platform)
    after = latest()
    if after != before:
        raise Refusal(f"Latest moved from {before} to {after}")
    print(f"verified the public downloads of {tag}; Latest is still {after}")


def version_key(tag):
    """A version tag as numbers. The old two-part vX.Y reads as vX.Y.0."""
    found = re.fullmatch(r"v([0-9]+)\.([0-9]+)(?:\.([0-9]+))?", tag)
    if not found:
        raise Refusal(f"Latest is {tag}, which is not a version tag")
    return tuple(int(part or 0) for part in found.groups())


def promote():
    """Make a verified release stable and Latest. Latest only moves forward."""
    if os.environ.get("GITHUB_REF_TYPE") != "tag":
        raise Refusal("promote runs on a release tag only")
    repo, tag = env("GITHUB_REPOSITORY"), version_tag()
    found = [release for release in releases() if release["tag_name"] == tag]
    if len(found) != 1:
        raise Refusal(f"expected exactly one release for {tag}, found {len(found)}")
    release = found[0]
    if release["draft"]:
        raise Refusal(f"the release for {tag} is still a draft")
    require_asset_set(tag, release["assets"])
    require_tag_commit(tag)
    before = latest()
    if version_key(before) > version_key(tag):
        raise Refusal(f"Latest is {before}, newer than {tag}; it only moves forward")
    if before == tag and not release["prerelease"]:
        print(f"{tag} is already stable and Latest")
        return
    gh("PATCH", f"repos/{repo}/releases/{release['id']}", {"prerelease": False, "make_latest": "true"})
    after = latest()
    if after != tag:
        raise Refusal(f"Latest is {after} after promoting {tag}")
    print(f"promoted {tag}; Latest was {before}")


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
    "promote": (promote, 0),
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
    except (OSError, KeyError, ValueError, subprocess.SubprocessError, zipfile.BadZipFile) as error:
        print(f"release: {type(error).__name__}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
