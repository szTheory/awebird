# Maintainer workflow

## Planning and public Git

The source repo ignores `.planning/`, `.local/` and `.gsd/`. Keep planning in a
separate checkout at `.planning/`. Project maintainers obtain its private
repository URL privately and can clone it into that directory in a fresh source
checkout. OpenGSD can read and write there with `commit_docs: false`. Save it
independently at useful checkpoints. Its seed includes a local save helper.
Review planning before backing it up. Keep credentials, ROMs, firmware, logs,
inventory and machine-specific records in `.local/` or outside both histories.

Install the public Git guards with `git config --local core.hooksPath .githooks`
from the source checkout. The commit guard checks the index. The push guard
checks the complete history of outgoing refs. The GitHub job checks history
without cloning the planning repo. These checks cover reserved paths including
a forced planning gitlink. Review content and staged diffs for sensitive data
in other locations, and keep local inputs out of release staging. CI can detect
a leak after a push, so run the local guards before sending refs. Avoid sweeping
ignored directories with `git clean -xdf`.

Full development and release checks should run from a public-only checkout
with synthetic or rights-cleared inputs. An owner-local gameplay run is a
separate manual check and can yield a minimized public regression without
publishing the original content or log.

## CI and releases

Pull requests run Linux only. `main` takes only squash-merged pull requests with
the single status check `required` passing, with no bypass.

A pull request's title and body become its commit on `main`, which decides the
next version. The `title` job inside `required` checks both, and
`tools/check-title.sh` states what it rejects. It reads the body too, because
GitHub re-wraps it and any word can then start a line. Titles are Conventional
Commits such as `fix(libretro): keep the save on reset`, and milestone and phase
pull requests need one too. `revert` and `perf` cut a patch release, so pipeline
reverts use `ci` or `docs`. Breaking-change titles are allowed.

Merge with `gh pr merge NUMBER --squash` and never edit the subject or message.
The repository settings are applied with `tools/apply-repo-settings.sh merge`
and `tools/apply-repo-settings.sh ruleset` (the rules are in
`.github/rulesets/main.json`), and checked with
`tools/apply-repo-settings.sh --check`.

Break-glass: there is no bypass. If a rule blocks a legitimate change, for
example because CI itself is broken and `required` cannot pass, the owner, and
never an agent on its own, approves a temporary ruleset change and makes it in
the repository settings. Then land the fix, through a squash-merged pull request
where possible, restore the committed rules with
`tools/apply-repo-settings.sh ruleset`, confirm with
`tools/apply-repo-settings.sh --check`, and record what was changed and why.

The Platform checks workflow covers macOS, and Windows for the machine and its
tests (the libretro core needs a POSIX host). It runs nightly when `main` has
changed and on demand: `gh workflow run platforms.yml --ref <branch>`. Run it
for a branch that changes platform-specific code.

release-please keeps a release pull request open and decides the version from
the commits since the last release. Merge it by hand at milestone close. Never
hand-edit `version.txt`, `.release-please-manifest.json`, `CHANGELOG.md` or the
version line in `libretro/awebird_libretro.info`; the release pull request
writes them.

The release pull request is opened by the repository's own GitHub App, because
one opened with the workflow token gets no checks. The owner creates and
installs the App with `tools/setup-release-app.sh`, which needs a browser. To
replace it, delete the old App or choose another name on GitHub's form, and run
`tools/setup-release-app.sh --force`.

Publishing is not automated yet. Until it is, only `skip-github-release` in
`.github/workflows/release-please.yml` keeps a merged release pull request from
tagging or releasing, so do not run release-please any other way.

If a mistaken breaking-change title or footer makes the release pull request
propose a new major version, set `release-as` in the package entry of
`release-please-config.json` through a reviewed `chore` pull request, and remove
it after that release.

Publish only through the Release workflow. Tag the commit, create a draft
release for the tag with the Linux x86_64 archive and `SHA256SUMS`, then run
`gh workflow run release.yml --ref <tag>`. It publishes the draft only after
the Linux, macOS and Windows checks pass on that tag. Add `-f dry_run=true` to
rehearse everything except publishing. GitHub does not stop a
maintainer from publishing by hand.

## Private stall tracing

Keep owner cartridge bytes, header bytes, screenshots, traces, file digests,
firmware and raw receipts out of public history, CI and release payloads.
Store the owner inputs and trace output under `.local/` using aliases.
The push hook checks outgoing lines for likely hex dumps and unlisted
64-character hex digests. For a new public digest, verify the input is
publishable before adding the exact digest under its destination path in
`tools/public-digest-allowlist.json`. The check covers recognizable text
patterns. Review the entire staged diff and package for private material.

The standalone sampler uses the public machine API to report cartridge entry
and frame-end instruction addresses. The optional trace build adds
instruction counts, port accesses, interrupts and halts. Both start with clean
save state and send reports to standard output. Run from the project root with
private aliases for the cartridge and the verified 4 KiB Metis ASWAN image:

```sh
umask 077
cmake -S tools/trace -B .local/stall-trace/build -DCMAKE_BUILD_TYPE=Release -DAWB_BUILD_TRACE=ON
cmake --build .local/stall-trace/build --parallel 2
ctest --test-dir .local/stall-trace/build --output-on-failure
.local/stall-trace/build/awebird-sample .local/stall-trace/cart-a.ws .local/stall-trace/metis-aswan.bin 2000 > .local/stall-trace/cart-a-sample.txt
.local/stall-trace/build/awebird-trace .local/stall-trace/cart-a.ws .local/stall-trace/metis-aswan.bin 2000 > .local/stall-trace/cart-a-trace.txt
```

A repeated frame-end address can result from a regularly timed loop. Use the
trace counts and events to distinguish active execution from a halt or a wait.
Port events include first and last values and access clocks, including writes
to bank and EEPROM registers. Bank-window counts cover guest CPU accesses
outside the firmware overlay. Interrupt events count accepted hardware
interrupts by source and single-step traps.

### Matched audio tracing

Append `--audio` to `awebird-trace` to stream sound port accesses and one
audio state and PCM summary per completed frame. To replay input, give the
sampler an input file after the frame count. Use one unprefixed hexadecimal native
button mask per frame, including a newline after each mask. Both samplers
accept the same input file.

```sh
.local/stall-trace/build/awebird-trace .local/stall-trace/cart-a.ws \
  .local/stall-trace/metis-aswan.bin 1200 .local/stall-trace/cart-a.inputs --audio \
  > .local/stall-trace/cart-a-audio.txt
```

Sound-port events carry guest clocks, bus values and stored register bytes.
Frame state includes the modeled channel 1 oscillator and routing state. PCM
summaries count nonzero stereo frames, report signed extrema and give a SHA-256
digest of interleaved signed 16-bit little-endian samples. Compare that digest
with a callback capture on the same input schedule to verify delivery. Keep
owner traces and input schedules under local aliases.

### UART polling regression

A generated cartridge can reproduce a boot stall when the core returns a
stored UART control byte on a status read.
An enabled, idle transmitter reports transmit-ready in bit 2 of the
UART status register. A generated test can enable the UART, wait for that
bit, and write a marker to the transmit data port. An isolated diagnostic
probe that exposed the ready bit let the generated test reach its marker.
The production fix has machine-level tests for the two transmit durations.
Serial interrupts remain outside this fix.
[WonderSwan UART register documentation](https://ws.nesdev.org/wiki/UART)
