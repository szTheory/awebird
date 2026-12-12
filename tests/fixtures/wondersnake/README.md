# Wondersnake Color fixture

The fixture uses [Wondersnake at `56309a6`](https://github.com/tslanina/Retro-WonderSwanColor-Wondersnake/tree/56309a6aee1309494daf035975a4b276b390f175).
The repository includes a project-wide GPLv3 notice and license text.
The assembly header identifies Tomasz Słanina (Dox). The guest's credits give
Dox code and graphics credit and Kojote level credit. The included font,
graphics, tilemaps, palettes and 20 level files are assembled from that
checkout under its project notice. The screenshot, original DOS packaging
tool and downloads from the original release page do not enter the ROM.
[Original release credits](https://pdroms.de/files/bandai-wonderswan-ws-wsc/wondersnake).

Build [JWasm at `b2d4720`](https://github.com/Baron-von-Riedesel/JWasm/tree/b2d472062b3f588060b94ac21507558f62791e02)
on Linux with `make -f GccUnix.mak`. Use it as an external assembler. Its
Sybase Open Watcom Public License applies to the tool. AweBird's recipe
reads a Git archive of the pin, removes the TASM-only `JUMPS` directive
(JWasm already expands conditional branches) and normalizes include paths.
It leaves the guest logic and included assets from the archive intact.
The packer retains the 512 KiB image and `8000:0100` entry of `com2ws`.
It writes the matching size code 2 and computes the checksum after the footer
is complete.

```sh
python3 -B tests/fixtures/wondersnake/build.py ./wondersnake-src \
  ./JWasm/build/GccUnixR/jwasm ./wondersnake.wsc
```

The expected ROM SHA-256 is
`732ed9ecc07d60917901c9a64599978c89dae0448e2fa68e1054e7f690d39015`.
Keep the ROM and screenshots in local test storage with the upstream
copyright and license. This source repository ships the deterministic
build recipe and replay harness.

Run the suite with `AWB_ENABLE_LIBRETRO=ON`, the pinned ASWAN and SPHINX
firmware options, and `-DAWB_WONDERSNAKE_FIXTURE=/path/to/wondersnake.wsc`.
The standalone replay accepts `--sphinx` for AweBird cold boot or
`--reference` for the Beetle WonderSwan core at
[`4b01295`](https://github.com/libretro/beetle-wswan-libretro/tree/4b01295838ea89e3f1355bbe4cb5cf98aa6108cd).
Beetle starts at the cartridge entry using its own initialization. Both runs
observe the title, level, and snake pixels before and after the first turn.
Use `--capture-dir` to save the RGB frame evidence locally.
