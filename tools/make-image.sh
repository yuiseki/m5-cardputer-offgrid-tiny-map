#!/bin/bash
# Build the two images a release carries:
#
#   CardputerMaps-VERSION-full.bin     flashed at 0x0, for a device without this firmware
#   CardputerMaps-VERSION-update.bin   flashed at 0x10000, keeps the settings
#
# **What M5Burner distributes is also a merged image starting at 0x0** (confirmed by
# inspecting the official image: it starts with 0xE9, the ESP image magic for a
# bootloader). PlatformIO's build is just the app on its own starting at 0x10000,
# so it can't be distributed as-is.
#
# **The full image erases the settings.** The nvs region (0x9000) is not given to
# merge-bin, but a single file from 0x0 has no holes: the gap is filled with 0xFF, and
# flashing it wipes the saved Wi-Fi networks. That is what the update image is for.
set -euo pipefail

PROJ="$(cd "$(dirname "$0")/.." && pwd)"
ENV=cardputer-adv
BUILD="$PROJ/.pio/build/$ENV"
PIO="${PIO:-$HOME/.platformio/penv/bin/pio}"
ESPTOOL="${ESPTOOL:-$HOME/.platformio/penv/bin/esptool}"
BOOT_APP0="$(find "$HOME/.platformio/packages/framework-arduinoespressif32" \
             -name boot_app0.bin 2>/dev/null | head -1)"

VER="$(grep -oP '#define APP_VER_STR "\K[^"]+' "$PROJ/src/main.cpp")"
OUT="$PROJ/firmware/CardputerMaps-$VER-full.bin"
UPD="$PROJ/firmware/CardputerMaps-$VER-update.bin"

echo "== build =="
"$PIO" run -d "$PROJ" -e "$ENV"

# **Always verify the partition table hasn't changed.**
# Changing it shifts the NVS location or size, wiping the user's Wi-Fi settings.
# The expected value is recorded in tools/partitions.sha256
echo "== partition table guard =="
EXPECT="$(cat "$PROJ/tools/partitions.sha256")"
ACTUAL="$(sha256sum "$BUILD/partitions.bin" | cut -d' ' -f1)"
if [ "$EXPECT" != "$ACTUAL" ]; then
  echo "The partition table has changed." >&2
  echo "  expected $EXPECT" >&2
  echo "  actual   $ACTUAL" >&2
  echo "Changing it **erases existing users' Wi-Fi settings**. If this is intended," >&2
  echo "update tools/partitions.sha256 and note it as a breaking change in the release notes." >&2
  exit 1
fi
echo "  ok ($ACTUAL)"

mkdir -p "$PROJ/firmware"
echo "== merge =="
# **Use `keep`.** Specifying something like qio/80m/8MB here makes merge-bin
# **rewrite the bootloader's image header**. PlatformIO builds with DIO, so
# passing qio makes the device fail to boot (hit this for real on 2026-07-31).
"$ESPTOOL" --chip esp32s3 merge-bin -o "$OUT" \
  --flash-mode keep --flash-freq keep --flash-size keep \
  0x0     "$BUILD/bootloader.bin" \
  0x8000  "$BUILD/partitions.bin" \
  0xe000  "$BOOT_APP0" \
  0x10000 "$BUILD/firmware.bin"

cp "$BUILD/firmware.bin" "$UPD"

echo "== result =="
ls -l "$OUT" "$UPD" | awk '{print "  "$5" bytes  "$9}'
python3 "$PROJ/tools/check-header.py" "$BUILD/bootloader.bin" "$OUT"
(cd "$PROJ/firmware" && sha256sum "${OUT##*/}" "${UPD##*/}") | sed 's/^/  sha256 /'
