# AweBird

AweBird is a portable C emulator project for the original monochrome Bandai
WonderSwan. The current diagnostic runs original guest code with both
startup orientation hints and exercises banked ROM, segmented memory,
tiles and sprites, interrupts, physical keypad groups and a wavetable tone.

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
(4000/53 Hz). The CPU implements the diagnostic's instruction subset and
reports the failing opcode and address when it encounters an unsupported
instruction. Hardware qualification is scoped to the observed guest behavior.
Firmware, retail cartridges, save media and host presentation require later
qualification. [WonderSwan timing](https://ws.nesdev.org/wiki/Timing),
[interrupts](https://ws.nesdev.org/wiki/Interrupts), [mapper](https://ws.nesdev.org/wiki/Mapper).

## Native libfuturo diagnostic

```sh
cmake -S . -B build-native -DCMAKE_BUILD_TYPE=Release -DAWB_ENABLE_LIBFUTURO=ON
cmake --build build-native
ctest --test-dir build-native --output-on-failure
cmake --install build-native --prefix /path/to/local-install
```

The build fetches [libfuturo at a fixed revision](https://github.com/szTheory/libfuturo/tree/ee59aae281ff2d21a157c5aa2377197994fec559)
and compiles its dispatcher with the AweBird diagnostic profile. For an offline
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
