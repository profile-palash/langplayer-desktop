#!/usr/bin/env bash
# Assemble the MSIX layout from the portable Windows folder, on any OS.
# Packing itself needs makeappx (Windows SDK); if it is on PATH this script
# packs too, otherwise it leaves the layout ready to pack on Windows/CI.
#
#   IDENTITY_NAME=12345Palash.LangPlayer \
#   PUBLISHER='CN=00000000-0000-0000-0000-000000000000' \
#   PUBLISHER_DISPLAY_NAME=Palash \
#   packaging/windows/msix/build-msix.sh build-windows/LangPlayer
#
# Identity values come from Partner Center (Product management > Product
# identity) after reserving the name. The packed .msix stays UNSIGNED:
# upload it to Partner Center as-is and Microsoft re-signs it.
set -euo pipefail

dist="${1:?usage: build-msix.sh <portable-dist-dir> [output-dir]}"
out="${2:-build-windows}"
version="${VERSION:-0.1.10.0}"
: "${IDENTITY_NAME:?set IDENTITY_NAME from Partner Center Product identity}"
: "${PUBLISHER:?set PUBLISHER (CN=...) from Partner Center Product identity}"
: "${PUBLISHER_DISPLAY_NAME:?set PUBLISHER_DISPLAY_NAME from Partner Center Product identity}"

case "$version" in
  *.*.*.0) ;;
  *) echo "Version must be four-part with a trailing 0 for the Store (got $version)" >&2; exit 1 ;;
esac
[ -f "$dist/langplayer.exe" ] || { echo "langplayer.exe not found in $dist" >&2; exit 1; }
[ -f "$dist/qt.conf" ] || { echo "qt.conf missing in $dist; rebuild with deploy.sh" >&2; exit 1; }

here="$(cd "$(dirname "$0")" && pwd)"
layout="$out/msix-layout"
rm -rf "$layout"
mkdir -p "$layout/Assets"
cp -R "$dist"/. "$layout"/

if [ ! -f "$here/assets/Square150x150Logo.png" ]; then
  python3 "$here/generate-assets.py"
fi
cp "$here"/assets/*.png "$layout/Assets/"

sed -e "s/__PARTNER_CENTER_IDENTITY_NAME__/$IDENTITY_NAME/" \
    -e "s/__PARTNER_CENTER_PUBLISHER_DISPLAY_NAME__/$PUBLISHER_DISPLAY_NAME/" \
    -e "s/__PARTNER_CENTER_PUBLISHER__/$PUBLISHER/" \
    -e "s/\([[:space:]]\)Version=\"[0-9][0-9.]*\.0\"/\1Version=\"$version\"/" \
    "$here/AppxManifest.xml" > "$layout/AppxManifest.xml"
if grep -q '__PARTNER_CENTER_' "$layout/AppxManifest.xml"; then
  echo "Unreplaced placeholder left in manifest" >&2; exit 1
fi
# The version substitution is anchored to the Identity Version attribute; it
# must never rewrite MinVersion/MaxVersionTested.
grep -q " Version=\"$version\"" "$layout/AppxManifest.xml" || { echo "Manifest Version was not set to $version" >&2; exit 1; }
grep -q 'MinVersion="10.0.17763.0"' "$layout/AppxManifest.xml" || { echo "Manifest MinVersion changed" >&2; exit 1; }
echo "MSIX layout ready: $layout"

if command -v makeappx >/dev/null 2>&1; then
  msix="$out/LangPlayer_${version}_x64.msix"
  makeappx pack /d "$layout" /p "$msix" /o
  echo "Built unsigned MSIX: $msix (upload as-is; Microsoft signs it)"
else
  echo "makeappx not found (Windows SDK). On Windows/CI run:"
  echo "  makeappx pack /d \"$layout\" /p \"$out/LangPlayer_${version}_x64.msix\" /o"
fi
