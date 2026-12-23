#!/usr/bin/env bash
# Builds a portable Windows folder, zip, and (when Inno Setup is installed) a
# one-click installer from an MSYS2 UCRT64 shell:
#
#   pacman -S --needed mingw-w64-ucrt-x86_64-{toolchain,cmake,ninja,qt6-base,qt6-declarative,qt6-tools,mpv,zlib} zip
#   packaging/windows/deploy.sh
#
# Output:
#   build-windows/LangPlayer/
#   build-windows/LangPlayer-<version>-windows-x64.zip
#   build-windows/LangPlayer-<version>-windows-x64-setup.exe   (if iscc is on PATH)
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
work="$root/build-windows"
dist="$work/LangPlayer"
version="$(sed -n '/^project(langplayer/,/)/s/.*VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")"

require_secret=ON
[ -n "${LANGPLAYER_ALLOW_NO_GOOGLE_SECRET:-}" ] && require_secret=OFF
cmake -S "$root" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DLANGPLAYER_BUILD_TESTS=OFF \
  -DLANGPLAYER_REQUIRE_GOOGLE_CLIENT_SECRET="$require_secret"
cmake --build "$work/build"

rm -rf "$dist"
mkdir -p "$dist"
cp "$work/build/langplayer.exe" "$dist/"

windeployqt6 --release --qmldir "$root/qml" --no-translations --no-system-d3d-compiler --no-opengl-sw \
  "$dist/langplayer.exe"

# MSYS2's Qt looks for QML modules under share/qt6/qml (its prefix layout), but windeployqt
# puts them in qml/ next to the exe. Without qt.conf the app exits silently at startup:
# loadFromModule fails to find QtQuick and main() returns 1 before any window appears.
cat > "$dist/qt.conf" <<'QTCONF'
[Paths]
Prefix=.
Plugins=.
Imports=qml
Qml2Imports=qml
QTCONF

# windeployqt does not copy the offscreen platform plugin, but the release
# smoke test runs the packaged exe with QT_QPA_PLATFORM=offscreen (GitHub's
# Windows runners have no GPU). Ship it next to qwindows.dll; fail loudly if
# MSYS2's Qt layout changes instead of shipping a package the smoke test
# cannot start.
mingw_root="$(cygpath -u "${MINGW_PREFIX:-/ucrt64}")"
qoffscreen=""
for candidate in \
  "$mingw_root/share/qt6/plugins/platforms/qoffscreen.dll" \
  "$mingw_root/lib/qt6/plugins/platforms/qoffscreen.dll" \
  "$mingw_root/qt6/plugins/platforms/qoffscreen.dll"; do
  if [ -f "$candidate" ]; then
    qoffscreen="$candidate"
    break
  fi
done
if [ -z "$qoffscreen" ]; then
  echo "qoffscreen.dll not found under $mingw_root; cannot ship offscreen platform plugin" >&2
  exit 1
fi
mkdir -p "$dist/platforms"
cp "$qoffscreen" "$dist/platforms/"

# Saved words use the SQLite driver only. The other Qt SQL plugins need client libraries we do not ship.
if [ -d "$dist/sqldrivers" ]; then
  find "$dist/sqldrivers" -type f ! -iname '*sqlite*' -delete
fi

# windeployqt only copies Qt. Everything else the exe and the Qt plugins load comes from the MSYS2
# prefix: libmpv and its FFmpeg, libass, … dependencies, the MinGW runtime, ICU, zlib.
prefix="$(cygpath -u "${MINGW_PREFIX:-/ucrt64}")/bin"
copy_deps() {
  ldd "$1" | awk '{print $3}' | { grep -i "^$prefix/" || true; } | while read -r dll; do
    local name
    name="$(basename "$dll")"
    if [ ! -f "$dist/$name" ]; then
      cp "$dll" "$dist/"
      copy_deps "$dll"
    fi
  done
}
while IFS= read -r -d '' file; do
  copy_deps "$file"
done < <(find "$dist" \( -name '*.exe' -o -name '*.dll' \) -print0)

cp "$root/LICENSE" "$dist/LICENSE.txt"
cat > "$dist/README.txt" <<EOF
LangPlayer $version for Windows (64-bit)

Run langplayer.exe. Nothing is installed; delete the folder to remove it.
Settings live in the registry under HKEY_CURRENT_USER\\Software\\LangPlayer\\LangPlayer.

https://github.com/profile-palash/langplayer-desktop
EOF

(cd "$work" && rm -f "LangPlayer-$version-windows-x64.zip" && zip -qr "LangPlayer-$version-windows-x64.zip" LangPlayer)
echo "Built: $work/LangPlayer-$version-windows-x64.zip"

find_iscc() {
  if command -v iscc >/dev/null 2>&1; then
    command -v iscc
    return
  fi
  local candidate
  for candidate in \
    "/c/Program Files (x86)/Inno Setup 6/ISCC.exe" \
    "/c/Program Files/Inno Setup 6/ISCC.exe"; do
    if [ -x "$candidate" ]; then
      echo "$candidate"
      return
    fi
  done
  return 1
}

if iscc="$(find_iscc)"; then
  rm -f "$work/LangPlayer-$version-windows-x64-setup.exe"
  # MSYS converts a leading /D into a Windows path, and Inno then reports two script filenames.
  "$iscc" "//DMyAppVersion=$version" "$root/packaging/windows/langplayer.iss"
  echo "Built: $work/LangPlayer-$version-windows-x64-setup.exe"
else
  echo "Inno Setup (iscc) not found; skipping installer. Install from https://jrsoftware.org/isinfo.php"
fi
