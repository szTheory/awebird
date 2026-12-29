# AweBird

AweBird is a portable C emulator project for the Bandai WonderSwan. The
original monochrome diagnostic runs guest code with both
startup orientation hints and exercises banked ROM, segmented memory,
tiles and sprites, interrupts, physical keypad groups and a wavetable tone.

## Download a release

Releases from 1.14.0 on publish the libretro core for Linux x86_64 and macOS
on Apple silicon. These links always serve the latest release:

- [`awebird-libretro-linux-x86_64.zip`](https://github.com/szTheory/awebird/releases/latest/download/awebird-libretro-linux-x86_64.zip)
- [`awebird-libretro-macos-arm64.zip`](https://github.com/szTheory/awebird/releases/latest/download/awebird-libretro-macos-arm64.zip)
- [`release-receipt.json`](https://github.com/szTheory/awebird/releases/latest/download/release-receipt.json)
- [`SHA256SUMS`](https://github.com/szTheory/awebird/releases/latest/download/SHA256SUMS)

Each zip holds the core, its `.info` file and the license. A release publishes
the cores only. Earlier releases use other file names and carry no
attestation.

Check a download before you extract it. In the folder that holds the zip and
`SHA256SUMS`, run:

```sh
sha256sum --ignore-missing -c SHA256SUMS      # macOS: shasum -a 256 --ignore-missing -c SHA256SUMS
```

That shows the file arrived intact. To check that this repository's release
workflow built it from a release tag, use a signed-in
[GitHub CLI](https://cli.github.com/) 2.97.0 or newer. Name your file, and put
the version you downloaded in place of `v1.14.0`:

```sh
gh attestation verify awebird-libretro-linux-x86_64.zip \
  --repo szTheory/awebird \
  --signer-workflow szTheory/awebird/.github/workflows/release.yml \
  --source-ref refs/tags/v1.14.0
```

Keep all three options. With `--repo` alone, a file attested by any workflow
or branch of the repository would pass.

The zips carry no firmware. Put a 4 KiB image named `awebird-aswan.bin` in the
frontend system directory, and for the Color model an 8 KiB
`awebird-sphinx.bin`. [Metis IPL](#boot-open-firmware-and-test-sram) is the
open option: its `ipl_aswan.bin` and `ipl_sphinx.bin` are those two images.
The [Deck development setup](docs/deck-development.md) has the install steps.

- The Linux core needs glibc 2.33 or newer.
- The macOS core declares a minimum of macOS 11.0. The release pipeline loads
  it on macOS 15 only.
- The macOS core is not signed with an Apple developer identity and is not
  notarized. If macOS blocks a downloaded copy, clear its quarantine mark:

  ```sh
  xattr -d com.apple.quarantine awebird_libretro.dylib
  ```

## Run the diagnostic

With a C17 compiler, CMake 3.20 or newer and Python 3:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

The build generates both cartridges from [the guest program](tools/generate-diagnostic.py).
The frame oracle checks the guest's line-match and vertical-blank interrupt
observations at lines 32 and 144, a word spanning ROM bank windows, independent
X/Y presses and releases, asymmetric tile and sprite pixels, and the stereo
sample sequence. A separate test shifts the line interrupt by one scanline
and requires the expected pixel assertion to reject it.

The diagnostic uses a fixed 224 × 144 raster and 636 stereo sample frames at
48 kHz per guest frame. One guest frame is 40,704 clocks at 3,072,000 Hz
(4000/53 Hz). The CPU implements every documented V30MZ instruction form and
reports the failing opcode and address when it encounters an unsupported
form (the V20 extensions and undocumented opcodes). Hardware qualification is scoped to the observed guest behavior.
Retail cartridges, Bandai firmware and host presentation require later
qualification. [WonderSwan timing](https://ws.nesdev.org/wiki/Timing),
[interrupts](https://ws.nesdev.org/wiki/Interrupts), [mapper](https://ws.nesdev.org/wiki/Mapper).

## Native libfuturo package

```sh
cmake -S . -B build-native -DCMAKE_BUILD_TYPE=Release -DAWB_ENABLE_LIBFUTURO=ON
cmake --build build-native
ctest --test-dir build-native --output-on-failure
cmake --install build-native --prefix /path/to/local-install
```

The build fetches [libfuturo at a fixed revision](https://github.com/szTheory/libfuturo/tree/3a7e6f613ff6fd3262dce5f5b32391694c54de44)
and compiles its dispatcher with the AweBird profiles. For an offline
build, pass `-DAWB_LIBFUTURO_SOURCE=/path/to/clean/pinned/checkout`. The CTest
qualification builds one consumer from source and a fresh consumer after
moving the staging prefix. Both check the same guest output and destination
bounds and report the package build identity.

A consumer can configure with the install prefix in `CMAKE_PREFIX_PATH` and link:

```cmake
find_package(awebird-libfuturo CONFIG REQUIRED)
target_link_libraries(my_consumer PRIVATE awebird::libfuturo)
```

Include `<libfuturo/libfuturo.h>` and select
`awebird-wonderswan-diagnostic-v1` with the default configuration. Leave each
instance serialized. A positive advance takes one frame. Allocate a Gray8
video destination with a stride of at least 224 bytes and room for 143 full
strides plus 224 bytes. Allocate 1,272 scalar S16 values for interleaved stereo.
Bad sizes and rejected loads preserve guest progress. `LF_STOP_CORE_HALTED`
indicates an unsupported guest instruction and publishes no partial output.

Input bits 0–3 are Y1–Y4, bits 4–7 are X1–X4, and bits 9–11 are Start, A
and B. Hosts get the same canonical raster for either orientation. The SDK
load result has one content span and carries no orientation metadata, so a
host that presents rotated content must read the validated cartridge hint
and apply its own rotation and input policy. This profile exposes no firmware,
persistent media or snapshots.

### Cold-boot a cartridge with ASWAN

Include `<awebird/libfuturo.h>` from the same installed package. Create
`AWB_LF_CARTRIDGE_PROFILE` with `lf_create`, then call
`awb_lf_load_cartridge_v1` with an `awb_lf_cartridge_request_v1` and an
`lf_load_result`. Set both `struct_size` fields and supply separate byte spans
for the cartridge and the 4 KiB ASWAN image. After the call the host can
release both buffers. The loader uses the existing original-model cartridge
rules. The installed libfuturo SDK header and diagnostic profile retain
their existing interface.

For a cart with type-1 or type-2 SRAM, associate the save with the cartridge
and configuration in the host. Use `lf_copy_media` to export the declared
extent: 8 KiB for type-1, 32 KiB for type-2.

On a fresh launch, load the same cartridge and firmware, then call
`lf_import_media` with `AWB_LF_CARTRIDGE_SRAM` and the saved bytes before the
first positive advance. The media identity describes the SRAM slot. The
host owns the save path, file writes and content checks.

With pinned `AWB_METIS_FIRMWARE` configured, run
`ctest --test-dir build-native -R '^native_cartridge_relocated$' --output-on-failure`.
The test links a standalone consumer against the relocated package and
verifies a guest-written SRAM marker after a clean exit and fresh process.

### Cold-boot a Color cartridge with SPHINX

Create `AWB_LF_COLOR_PROFILE` and call the same typed loader with separate
cartridge and 8 KiB SPHINX firmware spans. This profile accepts battery-free
cartridges and reports `LF_VIDEO_RGB24`. Each 224 × 144 frame is in guest
raster order, with red, green and blue bytes for each pixel. Use a stride of
at least 672 bytes and capacity for 143 strides plus 672 bytes. Audio and
guest input use the same cadence and bit layout as the original profiles.

Configure with `AWB_METIS_COLOR_FIRMWARE` and `AWB_METIS_FIRMWARE` to test
admission, pixel order and output bounds through the relocated package.
Set `AWB_WONDERSNAKE_FIXTURE` to the
[pinned Wondersnake source build](tests/fixtures/wondersnake/README.md)
to replay the reference turn, straight path and idle title through that
same installed consumer. Run `ctest --test-dir build-native -R '^native_color_relocated$' --output-on-failure`.

### Restore Color cartridge SRAM

Saving is opt-in. Create `AWB_LF_COLOR_SRAM_PROFILE` with `lf_create` and call
the same typed loader with separate cartridge and 8 KiB SPHINX firmware spans.
The configuration is `awebird-color-sram-cartridge` and video is
`LF_VIDEO_RGB24`. The profile accepts battery-free, 8 KiB type-1 and 32 KiB
type-2 SRAM cartridges and refuses other save types. A battery-free cartridge
exposes no persistent span. `AWB_LF_COLOR_PROFILE` stays battery-free.

Use `lf_copy_media` to export the save, whose `extent_bytes` is the declared
extent: 8192 bytes for type-1 or 32768 bytes for type-2, up to
`AWB_SRAM_MAX_BYTES`. The media identity is `AWB_LF_CARTRIDGE_SRAM`. On a
fresh launch, load the same cartridge and
firmware, then call `lf_import_media` with those bytes before the first
positive advance. The host owns the save file and should associate it with the
cartridge, profile and configuration. AweBird ships no save-file format for
this profile.

Configure with `AWB_METIS_COLOR_FIRMWARE` and run
`ctest --test-dir build-native -R '^native_color_relocated$' --output-on-failure`.
The SRAM check needs only that firmware and a generated cartridge. On macOS
and Linux it links a consumer against the relocated package and restores a
guest-written save in a fresh process. These checks do not qualify Steam Deck,
WonderSwan hardware or retail cartridges.

## Boot open firmware and test SRAM

[Metis IPL](https://github.com/asiekierka/metis-ipl) is a CC0 replacement
firmware. Build its stock 4 KiB monochrome target with NASM and point AweBird's
test configuration at the result.

```sh
git clone https://github.com/asiekierka/metis-ipl.git metis
git -C metis checkout --detach 2eb5a7c1d25d903e529236b463d48c3a4c761d97
make -C metis ipl_aswan.bin
cmake -S . -B build -DAWB_METIS_FIRMWARE="$PWD/metis/ipl_aswan.bin"
cmake --build build
ctest --test-dir build --output-on-failure
```

The boot test observes executed firmware, one-way lockout, cartridge entry
and a working guest raster and tone. The SRAM test runs the authored Bandai
2001 cartridge in separate processes on macOS and Linux. The guest writes
8 KiB cartridge media through the mapper and reads the stored marker on
relaunch. A separate console EEPROM word stays out of the cartridge backing.

To repeat the save test with a backing you keep, choose a new file path and
run both commands from the AweBird checkout. The write session sends an A
press to the diagnostic cartridge. The read session reports what the
restarted guest sees without writing the backing.

```sh
python3 tools/sram-save.py build/awebird-sram-session metis/ipl_aswan.bin build/awebird-sram.ws /path/to/progress.awb write
python3 tools/sram-save.py build/awebird-sram-session metis/ipl_aswan.bin build/awebird-sram.ws /path/to/progress.awb read
```

The backing records the cartridge SHA-256, media kind, extent and payload
SHA-256. The host uses a sibling lock file to serialize these sessions and
replaces a valid save only after staging the whole write. This route
qualifies orderly restart for the authored cartridge.

## Experimental libretro core

Configure with `-DAWB_ENABLE_LIBRETRO=ON` to build the Linux or macOS
libretro core against a pinned API header. When Metis is configured, CTest's
frontend harness also checks SRAM across fresh processes. See the
[Deck development setup](docs/deck-development.md) for RetroArch, ES-DE
and the open homebrew smoke checks.

With libretro and pinned Metis enabled in the same build, run
`ctest --test-dir build -R '^libretro_menu$' --output-on-failure` to cold-boot
the generated Apache-2.0 `awebird-menu.ws` cartridge. The replay sends guest
A through libretro R for one frame. It compares two scripted cold boots and
checks that a matched idle boot stays at the menu.

To save the scene images and the frame and input identities on Linux, run:

```sh
python3 -B tests/libretro-menu.py build/awebird_libretro.so metis/ipl_aswan.bin \
  build/awebird-menu.ws --capture-dir build/menu-evidence
```

Build the [independent Chips1 Arrow Test cartridge](tests/fixtures/chips1/README.md)
to exercise the Wonderful compiler startup and the monochrome second screen.
Pass the resulting cart as `-DAWB_CHIPS1_FIXTURE=/path/to/chips1-arrow.ws`
when configuring libretro with pinned Metis. The `libretro_chips1` test
compares two cold boots and checks the arrow's visible movement against a
matched run that skips the play button. For frame captures and input and
build identities, run `tests/libretro-chips1.py --help` with Python 3.

### WonderSwan Color diagnostic

Select **Console model → color** in the libretro core options, leave the boot
path set to **firmware**, and reload content. Copy stock 8 KiB Metis SPHINX
firmware to `awebird-sphinx.bin` in the frontend system directory. The
original model remains the default and uses `awebird-aswan.bin`.

From the same pinned Metis checkout described above, run
`make -C metis ipl_aswan.bin ipl_sphinx.bin`. Set both
`-DAWB_METIS_FIRMWARE="$PWD/metis/ipl_aswan.bin"` and
`-DAWB_METIS_COLOR_FIRMWARE="$PWD/metis/ipl_sphinx.bin"` in the libretro
build. The build generates the Apache-2.0 `awebird-color.wsc` cartridge.
`ctest --test-dir build -R 'color' --output-on-failure` checks that GDMA stalls
the CPU, and verifies that the generated cart cold-boots and redraws the
same exact XRGB8888 raster after reset. The guest checks the read-only model
bit, upper RAM gating, word transfer and completion before showing its scene.
[System control](https://ws.nesdev.org/wiki/SoC) ·
[Tile data](https://ws.nesdev.org/wiki/Display/Tile_Data) ·
[Palette RAM](https://ws.nesdev.org/wiki/Display/Palette) ·
[General DMA](https://ws.nesdev.org/wiki/DMA).

The diagnostic covers planar 2bpp and one IRAM-to-IRAM transfer at the
existing fixed cadence. The independent [Wondersnake replay](tests/fixtures/wondersnake/README.md)
exercises packed 4bpp. It enters level 1 and confirms that a direction press
turns the snake down. The matched run without the direction press continues
right, and the run with no input stays at the title. Planar 4bpp, Color
EEPROM, sound DMA and wider cartridge compatibility remain open.

## CPU checks

`ctest --test-dir build -R '^cpu_opcodes$'` runs the instruction vectors on a
flat test bus. A coverage gate compares the core with a hand-written manifest
of the documented V30MZ forms. It fails when a documented form reports
unsupported, when a form is in none of the manifest lists, when a documented or
accepted form that runs has no passing vector, when an expected-unsupported
form runs, and when the cell or form count of the documented, accepted or
expected-unsupported class moves from the values locked in the manifest. The
self-test run shows each lock failing on a wrong count. The expected-unsupported
forms are listed with their reasons. No form waits on a fix and no vector is
exempt from the count. The vector set includes a curated, pinned subset
of [SingleStepTests/v20](https://github.com/SingleStepTests/v20), described in
[its README](tests/fixtures/v20/README.md).

`replay_baseline` replays the generated cartridges through the libretro core
and compares video, audio and save digests with the committed v1.7 values in
`tests/fixtures/replay-v1.7.json`. A CPU change that alters what those
cartridges show or save fails it. `replay_baseline_open` adds the open
Chips1 and Wondersnake cartridges when both fixtures are configured. A
close-out run can configure with `-DAWB_REQUIRE_OPEN_REPLAY=ON` to make a
missing firmware image or fixture a configure error instead of a skipped test.

The same test also runs sequence vectors: multi-step cases with IRQ lines,
clock checks and a check of the raw stored flags word, described in
[the vector README](tests/fixtures/v30mz/README.md). They cover the flag
word, the interrupt entry, the inhibit windows and the single-step trap. `cpu_<name>_rejected`
tests build the CPU with one defect each, such as a dropped or no-op opcode, an
unfiltered POPF or IRET store, a closed inhibit window, a trap that is never
taken or taken in the wrong order, or an HLT that wakes with interrupts
disabled. Others change one rule of the arithmetic: the return address of a
divide error, the OF of DAA, the AF and OF of a shift, or the ZF of MUL. Four more change a decision inside the core: IDIV accepting
the quotient -128 or -32768 instead of raising the divide error, and BOUND
comparing unsigned or treating equality with a bound as out of range. The
newest group covers the last instructions: a PUSH SP that stores the value from
before the decrement, a POP SP where the incremented SP wins, an ENTER level
masked to four bits or not masked, a D8 to DF decoder that stops after the
ModRM byte, a WAIT that skips the next byte, and an unsupported first byte
that runs as a no-op. Each
must fail with a message that names the opcode, the group form or the vector.

With pinned Metis configured, the build also generates `awebird-instructions.ws`.
It is a boot stub that runs thirty-three instructions or behaviors: `CBW`, `CWD`,
`XLAT`, `CMC`, `STC`, `SAHF`, `LAHF`, `IN AX,DX`, `INT3`, `PUSHF`, `POPF`,
`INT n`, `INTO`, `REP` before a non-string instruction, `LOCK`, the
single-step trap, `DAS`, `AAA`, `AAS`, `AAM`, `AAD`, `DIV`, `IDIV`, the divide
error entry, `BOUND`, `PUSH SP`, `POP r/m`, `ENTER`, `INS`, `OUTS`, the `82` immediate group, `WAIT` and the `D8` to `DF` escapes. It draws one PASS or FAIL row for each. `instructions_metis`
boots it through the public API, and `libretro_instructions` boots it through
the libretro core. Both also boot a second cartridge with one wrong
expectation and require FAIL on exactly that row. The hosts are a headless
Metis boot and a headless libretro frontend. No hardware, Steam Deck or
RetroArch run was made for these checks.

### Behavior changes

This section is the release-notes record of the CPU changes in this phase.

- Hardware interrupts now enter through the same vector entry as software
  interrupts and push the V30MZ flag image, with bits 15-12 and bit 1 set. The
  stack bytes of a hardware interrupt therefore differ from v1.7: a stored flags
  word of 0x0202 is now pushed as 0xF202.
- `POPF` and `IRET` store only the writable flag bits.
- `STI`, `POPF` and `IRET` delay the next interrupt by one instruction only
  when they set IF from clear to set.
- The single-step trap now exists: with TF set, the instruction after the one
  that set it is followed by vector 1.
- `HLT` with interrupts disabled keeps its behavior. The open question is
  recorded in [the vector README](tests/fixtures/v30mz/README.md).
- Shifts and rotates now set OF by the rule for their kind at every count, not
  only for a count of one, and shifts clear AF, also at a masked count of zero
  (an unverified default for the count-zero cases).
- `DAA` now takes AF, CF and OF from the original AL and flags: with AL at 7A
  it leaves AL at 80 with OF set.
- `MUL` clears AF, PF and SF and sets ZF only on the Color model; `IMUL` sets ZF
  on both models.
- `DAS`, `AAA`, `AAS`, `AAM`, `AAD`, `DIV`, `IDIV` and `BOUND` now run. They
  were unsupported opcodes that stopped the machine.
- A divide error enters vector 0, and a `BOUND` operand outside its bounds
  enters vector 5. Each stacks the address of the instruction after it, not of
  a prefix before it, and each clears IF and TF.
- `IDIV` raises the divide error for a quotient of -128 (byte) or -32768
  (word); the word case is an unverified default.
- `PUSH SP`, through `54` or `FF /6`, now stores SP minus 2, the value after
  the decrement. Earlier versions stored SP from before it, so a cartridge that
  pushes SP sees a different word on the stack. `PUSHA` still stores the
  original SP.
- `POP r/m16`, `ENTER`, `INS` and `OUTS`, `82`, `WAIT` and the escapes `D8` to
  `DF` now run. They were unsupported opcodes that stopped the machine. `REP`
  repeats `INS` and `OUTS` one iteration per step, and `REPNE` before them
  acts as `REP` by decision.
- `D8` to `DF` consume their ModRM byte and any displacement and change no
  register, flag or memory. `ENTER` uses only the low five bits of its level.
- The native profile IDs, profile revisions and media rules are unchanged. The
  native profile `behavior_revision` stays 1, so `build_id` is the only
  signal of these changes. A consumer that keys on `behavior_revision` alone
  cannot see them. Sources and confidence for each default are in
  [the vector README](tests/fixtures/v30mz/README.md).

## UART transmit polling

The disconnected UART now reports transmit-ready to software polling port
B3. A write to B1 occupies the transmitter for one character at the selected
baud rate. The generated cartridge and machine-level tests cover the poll,
busy state and completion. This build adds no link transport or serial
interrupt support.

The native profile keeps `behavior_revision` at 1. Its new `build_id`
identifies the UART behavior change.

## WonderSwan audio

The mixer samples the four wavetable channels, channel 4 noise, and
channel 2 direct PCM. For mono output it sums both sides, applies the
guest-selected speaker shift and keeps the low eight bits of the DAC code.
Stereo output takes precedence when both output bits are set. The existing
48 kHz callback cadence and the channel 1 speaker and stereo paths have
generated regression coverage. Active sweep, master volume, analog
filtering and Color-specific audio are outside this coverage.
[Sound registers](https://ws.nesdev.org/wiki/Sound)

**Frame rate** chooses how libretro presents the console's 75.47 frames per
second. **native** (the default) shows every frame. **60 Hz** is for a 60 Hz
display: each call submits 800 samples, running one or two console frames, so
game speed and pitch stay the same and some frames are not shown.

In libretro, **Virtual headphones** reports the accessory state to the
guest. The default is **disconnected**. To try a game's headphone route,
select **connected** and reload content. The game controls which guest
output to enable. Your physical audio device is selected by the frontend.

The core also models the HBlank timer used by guest sound drivers. It
reloads on writes to the reload registers, ticks once per scanline, and
latches an enabled interrupt at expiry. The countdown control gates
counter writeback. The VBlank timer remains outside this implementation.
[Timer registers](https://ws.nesdev.org/wiki/Timers)

## License

AweBird is licensed under [Apache 2.0](LICENSE). The libfuturo dispatcher
patch is based on Apache 2.0 code. The optional libretro header uses its
upstream MIT license, and the Metis firmware in the development download
uses CC0 1.0. Their notices are included where applicable.
