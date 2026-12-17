#!/usr/bin/env bash
# Generates packaging/macos/langplayer.icns from resources/langplayer.png (macOS only: sips, iconutil).
# CMake bundles the .icns when it exists.
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
src="$root/resources/langplayer.png"
set="$(mktemp -d)/langplayer.iconset"
mkdir -p "$set"
for size in 16 32 128 256 512; do
  sips -z $size $size "$src" --out "$set/icon_${size}x${size}.png" >/dev/null
  double=$((size * 2))
  [ $double -le 512 ] && sips -z $double $double "$src" --out "$set/icon_${size}x${size}@2x.png" >/dev/null
done
cp "$src" "$set/icon_512x512@2x.png"
iconutil -c icns "$set" -o "$root/packaging/macos/langplayer.icns"
echo "Wrote packaging/macos/langplayer.icns"
