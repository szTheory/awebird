# Chips1 Arrow Test

This fixture uses the independent Chips1 launcher and interpreter under its
upstream MIT license. [Pinned Chips1 source](https://github.com/asiekierka/chips1/tree/f087c2412f9ba84cea1be4fb3e9af27d6aa423df).

The recipe archives the original launcher,
background, and font from that commit. It substitutes one original
Apache-2.0 CHIP-8 payload and leaves upstream's third-party catalog out of
the cartridge. Wonderful's linked WonderSwan libraries use zlib terms.

Use the official [Wonderful toolchain](https://wonderful.asie.pl/doc/general/getting-started/)
on Linux. The qualified AArch64 package versions are in
[toolchain-packages.txt](toolchain-packages.txt). Use a pinned Chips1 checkout,
Python 3, and the Wonderful `bin` directory on `PATH`:

```sh
sh tests/fixtures/chips1/build.sh /path/to/chips1 /path/to/chips1-arrow.ws
```

The result is a 128 KiB original monochrome cartridge with the standard
mapper, landscape orientation, and no SRAM or RTC. The build verifies its
SHA-256. The fixture is built on demand from upstream and the local recipe.
