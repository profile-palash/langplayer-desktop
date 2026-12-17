#!/usr/bin/env bash
# Builds a portable Windows folder and zip from an MSYS2 UCRT64 shell:
#
#   pacman -S --needed mingw-w64-ucrt-x86_64-{toolchain,cmake,ninja,qt6-base,qt6-declarative,qt6-tools,mpv,zlib} zip
#   packaging/windows/deploy.sh
#
# Output: build-windows/LangPlayer/ and build-windows/LangPlayer-<version>-windows-x64.zip
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
work="$root/build-windows"
dist="$work/LangPlayer"
version="$(sed -n '/^project(langplayer/,/)/s/.*VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")"

cmake -S "$root" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DLANGPLAYER_BUILD_TESTS=OFF
cmake --build "$work/build"

rm -rf "$dist"
mkdir -p "$dist"
cp "$work/build/langplayer.exe" "$dist/"

windeployqt6 --release --qmldir "$root/qml" --no-translations --no-system-d3d-compiler --no-opengl-sw \
  "$dist/langplayer.exe"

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
