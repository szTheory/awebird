#!/bin/sh
# Build the single-payload Chips1 monochrome fixture with Wonderful installed.
set -eu

if [ "$#" -ne 2 ]; then
    printf '%s\n' "Usage: $0 <Chips1 checkout> <output cart>" >&2
    exit 2
fi
source=$1
case $2 in
    /*) output=$2 ;;
    *) output=$PWD/$2 ;;
esac
revision=f087c2412f9ba84cea1be4fb3e9af27d6aa423df
if [ "$(git -C "$source" rev-parse HEAD)" != "$revision" ]; then
    printf '%s\n' "Use Chips1 at $revision" >&2
    exit 1
fi

work=$(mktemp -d "${TMPDIR:-/tmp}/awebird-chips1.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
tarball=$work/source.tar
git -C "$source" archive --format=tar --output="$tarball" "$revision" \
    LICENSE Makefile README.md wfconfig.toml compile_game_list.lua convert_assets.sh \
    misc src assets/chips1_bg.png cbin/default_font.bin
tar -xf "$tarball" -C "$work"
cd "$work"

mkdir cbin/probe
python3 -B - <<'PY'
from pathlib import Path

# Draw at (0, 0), wait for key 5, then redraw at (28, 13) and hold.
# The program starts at 0x200 and the arrow sprite at 0x220.
program = bytes.fromhex(
    "00e0 6000 6100 a220 d015 6205 e2a1 1212 120c"
    "00e0 601c 610d a220 d015 121c 0000"
    "20 70 f8 20 20"
)
Path("cbin/probe/input.bin").write_bytes(program)
PY
cat >game_list.txt <<'LIST'
X1=2,X3=8,X4=4,X2=6,OPC=9,BG=000,FG=FFF
probe/input_lzsa.bin|Arrow Test|A=5
LIST

sh ./convert_assets.sh
wf-lzsa -r -f 2 cbin/probe/input.bin cbin/probe/input_lzsa.bin
make chips1.wsc
python3 -B - <<'PY'
from hashlib import sha256
from pathlib import Path

rom = Path("chips1.wsc").read_bytes()
expected = "d614d567f37a14ce9320f7d1e01b37440ab890d90f212653309d974c4ed80ff0"
if sha256(rom).hexdigest() != expected:
    raise SystemExit("Chips1 fixture differs from the pinned monochrome build")
PY
cp chips1.wsc "$output"
