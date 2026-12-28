#!/usr/bin/env bash
# Builds a portable Windows folder, zip, and (when Inno Setup is installed) a
# one-click installer from an MSYS2 UCRT64 shell:
#
#   pacman -S --needed mingw-w64-ucrt-x86_64-{toolchain,cmake,ninja,qt6-base,qt6-declarative,qt6-tools,zlib} p7zip zip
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

# LGPL libmpv (official mpv release), never the MSYS2 mpv package: its libmpv/FFmpeg
# are GPL with x264/x265, which must not ship in the Store/closed builds.
# Always fetch and SHA-256-verify the pinned archive, even if a DLL is
# already sitting there: a stale or swapped copy must never ship silently.
# (This replaces whatever is in MPV_ROOT.)
mpv_root="${MPV_ROOT:-$work/libmpv}"
bash "$root/packaging/windows/fetch-libmpv-lgpl.sh" "$mpv_root"
export MPV_ROOT="$mpv_root"

# Bundled Python for add-ons (issue #113): every official add-on is a
# Python entry point and a normal Windows PC has no Python. Always fetch
# and SHA-256-verify the pinned official embeddable package, like libmpv.
python_root="$work/python"
bash "$root/packaging/windows/fetch-python-embed.sh" "$python_root"

cmake -S "$root" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DLANGPLAYER_BUILD_TESTS=OFF \
  -DLANGPLAYER_REQUIRE_GOOGLE_CLIENT_SECRET="${LANGPLAYER_REQUIRE_GOOGLE_CLIENT_SECRET:-OFF}" \
  -DMPV_ROOT="$mpv_root"
cmake --build "$work/build"

rm -rf "$dist"
mkdir -p "$dist"
cp "$work/build/langplayer.exe" "$dist/"
# The LGPL libmpv goes in first, before the ldd walk below, so the walk
# resolves libmpv-2.dll from the bundle itself and can never pull the
# MSYS2 GPL libmpv/FFmpeg DLLs in behind it.
cp "$mpv_root/libmpv-2.dll" "$dist/"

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

# Qt's FFmpeg media plugin would drag the MSYS2 GPL FFmpeg stack in; the app
# plays through libmpv and never loads Qt Multimedia, so drop the plugin.
find "$dist" -iname 'qffmpegmediaplugin.dll' -delete

# windeployqt only copies Qt. Everything else the exe and the Qt plugins load comes from the MSYS2
# prefix: the MinGW runtime, ICU, zlib and Qt's own dependencies. libmpv is
# the LGPL official-mpv DLL copied above; its FFmpeg is statically linked in.
#
# ldd prints the full transitive closure and resolves DLLs through PATH, not
# the exe's folder. If the MSYS2 mpv package happens to be installed, ldd
# resolves libmpv-2.dll from the prefix and lists its GPL FFmpeg/x264/x265
# closure; copying that closure is how GPL DLLs reached the bundle even
# though libmpv-2.dll itself was already present. Two guards: put the bundle
# first on PATH so ldd resolves the LGPL libmpv-2.dll we ship, and never copy
# the media stack by name, whatever ldd reports.
prefix="$(cygpath -u "${MINGW_PREFIX:-/ucrt64}")/bin"
never_copy='^(libmpv-2|avcodec.*|avformat.*|avutil.*|avfilter.*|avdevice.*|swscale.*|swresample.*|postproc.*|libass.*|.*x264.*|.*x265.*|.*dvdnav.*|.*dvdread.*|.*xvid.*|.*fdk-aac.*)\.dll$'
copy_deps() {
  PATH="$dist:$PATH" ldd "$1" | awk '{print $3}' | { grep -i "^$prefix/" || true; } | while read -r dll; do
    local name
    name="$(basename "$dll")"
    if printf '%s' "$name" | grep -Eiq "$never_copy"; then
      continue
    fi
    if [ ! -f "$dist/$name" ]; then
      cp "$dll" "$dist/"
      copy_deps "$dll"
    fi
  done
}
# Snapshot the seed list first: find running alongside the copies could
# enumerate DLLs the walk itself just added.
seed_files=()
while IFS= read -r -d '' file; do
  seed_files+=("$file")
done < <(find "$dist" \( -name '*.exe' -o -name '*.dll' \) -print0)
for file in "${seed_files[@]}"; do
  copy_deps "$file"
done

# windeployqt can stage MSYS2 media DLLs before the filtered ldd walk. Prune
# that unused GPL/FFmpeg stack from the completed bundle; playback uses the
# self-contained LGPL libmpv-2.dll copied above.
bash "$root/packaging/windows/prune-gpl-media.sh" "$dist"

# Bundled Python goes in after the ldd walk and pruning, so the walk can
# never treat python/*.exe|dll as seeds and drag MSYS2 DLLs in behind
# them. The plugin runner prefers python/python.exe beside the exe.
mkdir -p "$dist/python"
cp -R "$python_root/." "$dist/python/"
test -f "$dist/python/python.exe"

cp "$root/LICENSE" "$dist/LICENSE.txt"
cp "$root/THIRD-PARTY-NOTICES.txt" "$root/EULA.md" "$dist/"
bash "$root/packaging/check-lgpl-bundle.sh" "$dist"
# MSYS2 FFmpeg DLLs in the bundle would mean the GPL stack crept back in.
if find "$dist" -type f \( -iname 'avcodec*.dll' -o -iname 'avformat*.dll' \
     -o -iname 'avutil*.dll' -o -iname 'avfilter*.dll' -o -iname 'avdevice*.dll' \
     -o -iname 'swscale*.dll' -o -iname 'swresample*.dll' -o -iname 'postproc*.dll' \
     -o -iname 'libass*.dll' -o -iname 'qffmpegmediaplugin.dll' \) | grep -q .; then
  echo "MSYS2 FFmpeg/libass DLLs found in bundle; expected LGPL libmpv-2.dll only" >&2
  exit 1
fi
test -f "$dist/libmpv-2.dll"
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
