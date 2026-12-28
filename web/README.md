# AweBird web module

`adapter.c` implements libfuturo's `lf_*` interface for FuturoPlayer. It is
linked with libfuturo's browser bridge at the commit pinned in
`tools/build-web.sh`.

```sh
AWB_METIS_FIRMWARE=ipl_aswan.bin AWB_METIS_COLOR_FIRMWARE=ipl_sphinx.bin \
  tools/build-web.sh
tools/check-web.sh
```

The build needs Docker. The firmware files are the pinned
[Metis IPL](https://github.com/asiekierka/metis-ipl) builds that the CTest
configuration accepts. The check needs a current Node release.

## What a player registers

| Item | WonderSwan | WonderSwan Color |
| --- | --- | --- |
| Files | `.ws` | `.wsc` |
| Profile | `ws-v1` | `wsc-v1` |
| Configuration | `ws-default` | `wsc-default` |

Both use one module, `libfuturo-ws.mjs` and `libfuturo-ws.wasm`.

- Video: 224x144 RGB24, square pixels, 4000/53 frames per second.
- Audio: 48000 Hz stereo, with virtual headphones connected.
- Content: up to 16 MiB.
- Saves: cartridge SRAM of 8 KiB or 32 KiB, identity `ws-cartridge-sram-v1`.
- Refused at load: EEPROM and larger SRAM save types, and other mappers.
- Save states: none.

## Input bits

The WonderSwan has two four-way pads. Positions 1 to 4 are up, right, down and
left in landscape.

| Button | Bit | Button | Bit |
| --- | --- | --- | --- |
| Y1 to Y4 | `0x001` to `0x008` | Start | `0x200` |
| X1 to X4 | `0x010` to `0x080` | A | `0x400` |
| | | B | `0x800` |

## Limits of this version

Portrait games are shown unrotated. The bridge fixes the picture size before a
game loads, so the adapter cannot change it per game.

The check covers authored cartridges in Node. It does not cover FuturoPlayer,
a browser, Electron, real input or audio playback.
