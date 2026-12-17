#!/usr/bin/env bash
# Builds LangPlayer.app and a .dmg with Homebrew's Qt and mpv:
#
#   brew install qt mpv cmake ninja pkg-config
#   packaging/macos/deploy.sh
#
# The result runs on the same macOS version and CPU architecture it was built on, or newer.
# It is ad-hoc signed; see docs/PACKAGING.md for signing and notarising with a Developer ID.
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
work="$root/build-macos"
version="$(sed -n '/^project(langplayer/,/)/s/.*VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")"
arch="$(uname -m)"
qt="$(brew --prefix qt)"

[ -f "$root/packaging/macos/langplayer.icns" ] || "$root/packaging/macos/make-icns.sh"

cmake -S "$root" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DLANGPLAYER_BUILD_TESTS=OFF \
  -DCMAKE_PREFIX_PATH="$qt"
cmake --build "$work/build"

app="$work/LangPlayer.app"
rm -rf "$app"
cp -R "$work/build/LangPlayer.app" "$app"

# Copies Qt, the QML modules the app imports, libmpv and everything they link to into the bundle.
"$qt/bin/macdeployqt" "$app" -qmldir="$root/qml" -always-overwrite -verbose=1

codesign --force --deep --sign - "$app"

dmg="$work/LangPlayer-$version-macos-$arch.dmg"
rm -f "$dmg"
hdiutil create -volname LangPlayer -srcfolder "$app" -ov -format UDZO "$dmg" >/dev/null
echo "Built: $dmg"
