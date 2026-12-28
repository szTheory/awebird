#!/usr/bin/env bash
# Build the FuturoPlayer web module: AweBird, web/adapter.c and libfuturo's
# browser bridge, with the CC0 Metis firmware inside.
#
#   AWB_METIS_FIRMWARE=ipl_aswan.bin AWB_METIS_COLOR_FIRMWARE=ipl_sphinx.bin \
#     tools/build-web.sh [out-dir]
#
# LIBFUTURO_SOURCE may name a local libfuturo repository that holds the pin.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd -P)
libfuturo_pin=e728820afe3a2e22e97cdbd825128254e77ac74d
emsdk=emscripten/emsdk:7.0.0@sha256:6bd7aef93408b10bf7b36642cb7c91119b302f720b9ec2d20439f73cf07fe894

mkdir -p "${1:-$root/build-web}"
out=$(cd "${1:-$root/build-web}" && pwd -P)
: "${AWB_METIS_FIRMWARE:?set to the pinned Metis ASWAN build}"
: "${AWB_METIS_COLOR_FIRMWARE:?set to the pinned Metis SPHINX build}"

source_repo=${LIBFUTURO_SOURCE:-}
if [[ -z "$source_repo" ]]; then
  source_repo="$out/libfuturo.git"
  [[ -d "$source_repo" ]] || git clone --quiet --bare https://github.com/szTheory/libfuturo.git "$source_repo"
fi
rm -rf "$out/sdk" "$out/gen"
mkdir -p "$out/sdk" "$out/gen"
git -C "$source_repo" archive "$libfuturo_pin" include examples/browser-player scripts/fp scripts/fp-run.mjs | tar -x -C "$out/sdk"

# The same firmware digests CMakeLists.txt pins.
python3 - "$out/gen/firmware.h" "$root/CMakeLists.txt" "$AWB_METIS_FIRMWARE" "$AWB_METIS_COLOR_FIRMWARE" <<'PY'
import hashlib, pathlib, re, sys

header, cmake_path, *paths = sys.argv[1:]
cmake = pathlib.Path(cmake_path).read_text()
lines = []
for name, variable, path in zip(("metis_aswan", "metis_sphinx"),
                                ("metis_sha256", "color_firmware_sha"), paths):
    data = pathlib.Path(path).read_bytes()
    pin = re.search(variable + r' STREQUAL "([0-9a-f]{64})"', cmake).group(1)
    if hashlib.sha256(data).hexdigest() != pin:
        sys.exit(f"{path} is not the pinned Metis build")
    lines.append(f"static const uint8_t {name}[] = {{{','.join(map(str, data))}}};")
pathlib.Path(header).write_text("\n".join(lines) + "\n")
PY

version=$(git -C "$root" describe --tags --match 'v*' --dirty)
version=${version#v}
docker run --rm -i --platform linux/amd64 -v "$root:/src:ro" -v "$out:/out" \
  -e VERSION="$version" "$emsdk" bash -se <<'BUILD'
emcc -O3 -std=c17 -Wall -Wextra -Werror -DLF_WEB_BUILD=1 \
  '-DLFWEB_PROFILE_ID="ws-v1"' '-DLFWEB_CONFIGURATION_ID="ws-default"' \
  "-DLFWEB_CORE_VERSION=\"$VERSION\"" "-DLF_BUILD_ID=\"web-awebird-$VERSION\"" \
  -I/src/include -I/src/src -I/out/sdk/include -I/out/gen \
  /src/src/*.c /src/web/adapter.c /out/sdk/examples/browser-player/bridge.c \
  -sENVIRONMENT=web,node -sMODULARIZE=1 -sEXPORT_ES6=1 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=262144 \
  -sEXPORTED_FUNCTIONS=_main,_malloc,_free \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,HEAP16,UTF8ToString,stringToUTF8,lengthBytesUTF8 \
  -o /out/libfuturo-ws.mjs
BUILD
cp "$root/LICENSE" "$root/web/NOTICES.txt" "$root/web/Metis-CC0.txt" "$out/"
echo "$out/libfuturo-ws.mjs ($version)"
