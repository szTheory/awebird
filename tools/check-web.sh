#!/usr/bin/env bash
# Run the built web module through libfuturo's `fp run` with authored
# cartridges. Usage: tools/check-web.sh [build-dir] (after tools/build-web.sh)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd -P)
out=$(cd "${1:-$root/build-web}" && pwd -P)
carts="$out/fixtures"
rm -rf "$carts" "$out/reports"
mkdir -p "$carts" "$out/reports"
gen() { python3 -B "$root/tools/$1" "$carts/$2" "${@:3}"; }
gen generate-diagnostic.py mono.ws
gen generate-diagnostic.py portrait.ws --portrait
gen generate-diagnostic.py sram8k.ws --sram
gen generate-type2-sram.py sram32k.ws
gen generate-speaker-tone.py tone.ws
gen generate-color-diagnostic.py color.wsc
gen generate-color-diagnostic.py color-sram.wsc --sram
# Save type 0x10 is EEPROM, which the core must refuse.
PYTHONPATH="$root/tools" python3 -B -c '
import sys, wonderswan_rom as rom
open(sys.argv[1], "wb").write(rom.cartridge(rom.Program(), b"AWBEEPR1", save_type=0x10))
' "$carts/eeprom.ws"

run() { # expected-exit cartridge profile
  local want=$1 cart=$2 system=$3 got=0
  shift 3
  node "$out/sdk/scripts/fp" run --module "$out/libfuturo-ws.mjs" \
    --content "$carts/$cart" --profile "$system-v1" --config "$system-default" \
    --audio-rate 48000 --frames 180 --repeat 2 \
    --screenshot 179 --out "$out/reports/$cart.shots" "$@" \
    >"$out/reports/$cart.json" || got=$?
  if [[ $got != "$want" ]]; then
    cat "$out/reports/$cart.json"; echo "$cart: exit $got, wanted $want"; exit 1
  fi
  echo "$cart: exit $got"
}
for cart in mono.ws portrait.ws sram8k.ws sram32k.ws; do run 0 "$cart" ws; done
# The tone cartridge takes its output control from the held Y button: Y4 (0x8)
# turns on headphone output.
echo "0-179 0x8" >"$carts/tone.input"
run 0 tone.ws ws --input "$carts/tone.input"
run 0 color.wsc wsc
run 0 color-sram.wsc wsc
run 3 eeprom.ws ws

python3 -B - "$out/reports" <<'PY'
import json, pathlib, sys

reports = pathlib.Path(sys.argv[1])
load = lambda name: json.loads((reports / f"{name}.json").read_text())
for name, size in (("sram8k.ws", 8192), ("sram32k.ws", 32768), ("color-sram.wsc", 8192)):
    battery = load(name)["battery"]
    assert battery["status"] == "pass" and battery["bytes"] == size, (name, battery)
assert load("mono.ws")["battery"]["status"] == "unsupported"
assert not load("tone.ws")["audio"]["silent"], "the tone cartridge made no sound"
print("battery and audio checks passed")
PY
