# Steam Deck development core

The Linux x86_64 development core runs the authored monochrome homebrew
carts with Metis IPL. It can attempt compatible original-model ROMs using
a supplied firmware image and reports the guest address and opcode when
execution reaches an unsupported instruction. Retail play and Bandai
firmware remain unqualified.

## Load in RetroArch

1. Verify the delivered files with `sha256sum -c SHA256SUMS` from the
   extracted folder.
2. Copy `awebird_libretro.so` to the directory shown under **Settings →
   Directory → Cores**. Copy `awebird_libretro.info` to **Core Info**.
3. Copy the included open `awebird-aswan.bin` to **System/BIOS** and
   ensure **Save Files** is a writable directory.
4. Load **Bandai - WonderSwan (AweBird Development)** and open one of the
   included `.ws` paths through **Load Content**. For a command-line
   launch with native RetroArch:

   ```sh
   retroarch -L /absolute/path/awebird_libretro.so /absolute/path/awebird-landscape.ws
   ```

Use the same installed `.so` for both direct RetroArch and ES-DE.
[Libretro core installation guide](https://docs.libretro.com/guides/download-cores/).

## Add a separate ES-DE system

Move the diagnostic carts into a separate `wonderswan-awebird` ROM
directory. Add this example under `<systemList>` in
`ES-DE/custom_systems/es_systems.xml`. If the file is new, wrap the entry
in `<systemList>` and `</systemList>`. The launcher uses ES-DE's configured
RetroArch installation and core search path.

```xml
<system>
  <name>awebird</name>
  <fullname>AweBird Development</fullname>
  <path>%ROMPATH%/wonderswan-awebird</path>
  <extension>.ws .WS</extension>
  <command label="AweBird">%EMULATOR_RETROARCH% -L %CORE_RETROARCH%/awebird_libretro.so %ROM%</command>
  <platform>wonderswan</platform>
  <theme>wonderswan</theme>
</system>
```

[Custom systems in the ES-DE user guide](https://gitlab.com/es-de/emulationstation-de/-/blob/master/USERGUIDE.md#game-system-customizations).

## Smoke checks

- Open the landscape and portrait carts with **Display orientation** set to
  **auto**. You should see a sparse diagnostic image and hear a sustained
  tone. Change **Display orientation** while the cart is running to exercise
  the live presentation change.
- The directional pad maps to X1–X4 in clockwise order starting at Up.
  RetroPad X, A, B and Y map to Y1–Y4. Right shoulder is guest A and left
  shoulder is guest B. Try D-pad Up and face A separately and together.
  The diagnostic lights separate points for both. Both points should clear
  when released, including across an orientation change.
- Load `awebird-sram.ws`, press right shoulder and look for extra lit pixels
  in the diagnostic row. Close content cleanly, then relaunch and check
  that the same points are present without pressing the button. AweBird's
  `*.awb` backing is stored in the frontend save directory and keyed by
  cartridge digest.
- For an owner-local experiment, eligible ROMs are original monochrome,
  Bandai 2001, power-of-two sizes from 128 KiB to 16 MiB with no save,
  8 KiB type-1 SRAM or 32 KiB type-2 SRAM. If a cart stops, the firmware or
  title was not qualified.
  An unsupported-instruction message carries enough information to start
  debugging without sharing your game, firmware or save bytes.

This is a development build. Phase 3 still needs real Deck evidence for
RetroArch and ES-DE, audio and pacing, player control on owner content, and
publication clearance.
