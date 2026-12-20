#!/usr/bin/env bash
# Builds LangPlayer-<version>-x86_64.AppImage with linuxdeploy and its Qt plugin.
#
#   packaging/linux/appimage.sh            # uses qmake6 / qmake from PATH
#   QMAKE=/opt/Qt/6.8.3/gcc_64/bin/qmake packaging/linux/appimage.sh
#
# Build on the oldest distribution you want to support: an AppImage runs on systems with the same
# or a newer glibc than the one it was built on.
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
work="$root/build-appimage"
tools="$work/tools"
version="$(sed -n '/^project(langplayer/,/)/s/.*VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")"
export QMAKE="${QMAKE:-$(command -v qmake6 || command -v qmake)}"

mkdir -p "$tools"
fetch() {
  [ -x "$tools/$1" ] || { curl -fsSL -o "$tools/$1" "$2" && chmod +x "$tools/$1"; }
}
fetch linuxdeploy "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage"
fetch linuxdeploy-plugin-qt "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage"

cmake -S "$root" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
  -DLANGPLAYER_BUILD_TESTS=OFF
cmake --build "$work/build"
rm -rf "$work/AppDir"
DESTDIR="$work/AppDir" cmake --install "$work/build"

# The Qt plugin finds QML imports by scanning these sources. Only the xcb platform plugin is bundled:
# on Wayland desktops the AppImage runs through XWayland, which every compositor provides.
export QML_SOURCES_PATHS="$root/qml"
export APPIMAGE_EXTRACT_AND_RUN=1
export LINUXDEPLOY_OUTPUT_VERSION="$version"

cd "$work"
"$tools/linuxdeploy" --appdir AppDir \
  --desktop-file "$root/packaging/linux/langplayer.desktop" \
  --icon-file "$root/resources/langplayer.svg" \
  --plugin qt

# Saved words need QSQLITE. Drop the other Qt SQL drivers so the AppImage does not depend on ODBC or Postgres.
while IFS= read -r -d '' dir; do
  find "$dir" -type f \( -name 'libqsqlodbc*' -o -name 'libqsqlpsql*' -o -name 'libqsqlmimer*' \
    -o -name 'libqsqlmysql*' -o -name 'libqsqloci*' -o -name 'libqsqlibase*' \) -delete
done < <(find "$work/AppDir" -type d -name sqldrivers -print0)

"$tools/linuxdeploy" --appdir AppDir --output appimage

echo "Built: $(ls "$work"/LangPlayer-*.AppImage)"
