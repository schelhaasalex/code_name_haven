#!/usr/bin/env bash
# The firmware the station flashes: firmware/box built, its four files and a
# manifest written into station/firmware/, to be committed with the change
# that made them.
#
#   scripts/station-firmware.sh
#
# Run after any change to firmware/box. scripts/shape.sh fails while the
# manifest's record of box.ino doesn't match box.ino, so a station never
# flashes firmware older than the code beside it.
#
# Built here rather than on the server because the build needs this Mac's
# NimBLE-Arduino, with its connection limit raised (docs/DOCK.md, "Flashing
# it"); the manifest records the limit it was built with.
set -euo pipefail
cd "$(dirname "$0")/.."

fqbn=${BOX_FQBN:-esp32:esp32:esp32s3:CDCOnBoot=cdc}
out=station/firmware
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
die() { echo "$*" >&2; exit 1; }

cli() {
  if command -v arduino-cli >/dev/null; then arduino-cli "$@"
  else "/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli" "$@"; fi
}

nimconfig=$(find "${ARDUINO_LIBRARIES:-$HOME/Documents/Arduino/libraries}" -path '*NimBLE-Arduino/src/nimconfig.h' 2>/dev/null | head -1)
[ -n "$nimconfig" ] || die "No NimBLE-Arduino in your Arduino libraries (docs/DOCK.md, \"Flashing it\")."
connections=$(sed -n 's/^#define CONFIG_BT_NIMBLE_MAX_CONNECTIONS \([0-9]*\).*/\1/p' "$nimconfig" | head -1)
# The library's own default (3, further down) matches too, so 3 means unset.
[ -n "$connections" ] && [ "$connections" != 3 ] \
  || die "NimBLE's connection limit is still the library's 3: set it in $nimconfig (docs/DOCK.md)."

echo "Building firmware/box for ${fqbn}…"
cli compile --fqbn "$fqbn" --build-path "$work" firmware/box >"$work/log" 2>&1 \
  || { cat "$work/log" >&2; die "The firmware didn't compile."; }

# flash_args: the first line is the flash's settings, the rest address/file.
[ -f "$work/flash_args" ] || die "No flash_args in the build: a different ESP32 core?"
read -r -a settings < "$work/flash_args"
boot_app0=$(find "$HOME/Library/Arduino15/packages/esp32/hardware/esp32" -path '*/tools/partitions/boot_app0.bin' | sort | tail -1)

rm -rf "$out" && mkdir -p "$out"
parts=""
while read -r address file; do
  src="$work/$file"
  [ "$file" = boot_app0.bin ] && [ ! -f "$src" ] && src=$boot_app0
  [ -f "$src" ] || die "The build has no $file."
  name=${file#box.ino.}
  [ "$name" = bin ] && name=app.bin
  cp "$src" "$out/$name"
  parts+="${parts:+,}
    { \"address\": $((address)), \"file\": \"$name\" }"
done < <(tail -n +2 "$work/flash_args")

version=$(sed -n 's/^const char \*FIRMWARE = "\([^"]*\)".*/\1/p' firmware/box/box.ino)
source=$(shasum -a 256 firmware/box/box.ino | cut -d' ' -f1)
cat > "$out/manifest.json" <<JSON
{
  "version": "$version",
  "source": "$source",
  "fqbn": "$fqbn",
  "connections": $connections,
  "flash": { "mode": "${settings[1]}", "freq": "${settings[3]}", "size": "${settings[5]}" },
  "parts": [$parts
  ]
}
JSON
echo "Firmware $version → ${out} ($(du -sh "$out" | cut -f1 | tr -d ' '))"
