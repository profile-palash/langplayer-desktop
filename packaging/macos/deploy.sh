#!/usr/bin/env bash
# Builds LangPlayer.app and a .dmg.
#
# With Homebrew's Qt and mpv (runs on the Mac it was built on, or a newer one with the same CPU):
#
#   brew install qt mpv cmake ninja pkg-config
#   packaging/macos/deploy.sh
#
# Universal (Apple silicon + Intel), as the release workflow builds it: Qt from the Qt installer
# or aqtinstall, which is universal, and libmpv from fetch-libmpv.sh.
#
#   packaging/macos/fetch-libmpv.sh
#   QT_ROOT_DIR=~/Qt/6.12.1/macos MPV_ROOT=build-macos/libmpv ARCHS="arm64;x86_64" packaging/macos/deploy.sh
#
# It is ad-hoc signed; see docs/PACKAGING.md for signing and notarising with a Developer ID.
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
work="$root/build-macos"
version="$(sed -n '/^project(langplayer/,/)/s/.*VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")"
qt="${QT_ROOT_DIR:-$(brew --prefix qt)}"
archs="${ARCHS:-$(uname -m)}"
case "$archs" in
  *\;*) label=universal ;;
  *) label="$archs" ;;
esac

[ -f "$root/packaging/macos/langplayer.icns" ] || "$root/packaging/macos/make-icns.sh"

require_secret=ON
[ -n "${LANGPLAYER_ALLOW_NO_GOOGLE_SECRET:-}" ] && require_secret=OFF
cmake_args=(-DCMAKE_BUILD_TYPE=Release -DLANGPLAYER_BUILD_TESTS=OFF -DCMAKE_PREFIX_PATH="$qt"
  -DLANGPLAYER_REQUIRE_GOOGLE_CLIENT_SECRET="$require_secret"
  -DCMAKE_OSX_ARCHITECTURES="$archs" -DCMAKE_OSX_DEPLOYMENT_TARGET=14.4)
deploy_args=()
if [ -n "${MPV_ROOT:-}" ]; then
  mpv_root="$(cd "$MPV_ROOT" && pwd)"
  cmake_args+=(-DMPV_ROOT="$mpv_root")
  # libmpv's own dependencies (FFmpeg, libass, …) are found through @rpath next to it.
  deploy_args+=(-libpath="$mpv_root/lib")
fi

cmake -S "$root" -B "$work/build" -G Ninja "${cmake_args[@]}"
cmake --build "$work/build"

app="$work/LangPlayer.app"
rm -rf "$app"
cp -R "$work/build/LangPlayer.app" "$app"

# Qt SQL ships ODBC, PostgreSQL and Mimer drivers that need client libraries this app does not use.
# Keep only QSQLITE, which stores saved words. The other drivers are moved aside so macdeployqt
# does not try to copy them, then put back into the Qt installation.
sql_drivers="$qt/plugins/sqldrivers"
sql_stash=
if [ -d "$sql_drivers" ]; then
  sql_stash="$(mktemp -d)"
  find "$sql_drivers" -type f ! -name 'libqsqlite*' -exec mv {} "$sql_stash/" \;
fi

# Qt Multimedia ships FFmpeg 7 as unversioned dylibs. libmpv was built against FFmpeg 6 and uses the
# same names, so macdeployqt can replace libmpv's libraries and the app aborts on the version check.
# Move Qt's copies aside while macdeployqt runs. Speech uses the system voice, not Qt Multimedia.
qt_ffmpeg_stash=
if [ -d "$qt/lib" ]; then
  qt_ffmpeg_stash="$(mktemp -d)"
  find "$qt/lib" -maxdepth 1 -type f \( -name 'libav*.dylib' -o -name 'libswscale*.dylib' -o -name 'libswresample*.dylib' \) \
    -exec mv {} "$qt_ffmpeg_stash/" \;
fi
restore_sql() {
  if [ -n "$sql_stash" ] && [ -d "$sql_stash" ]; then
    find "$sql_stash" -type f -exec mv {} "$sql_drivers/" \;
    rm -rf "$sql_stash"
    sql_stash=
  fi
  if [ -n "$qt_ffmpeg_stash" ] && [ -d "$qt_ffmpeg_stash" ]; then
    find "$qt_ffmpeg_stash" -type f -exec mv {} "$qt/lib/" \;
    rm -rf "$qt_ffmpeg_stash"
    qt_ffmpeg_stash=
  fi
}
trap restore_sql EXIT

# Copies Qt, the QML modules the app imports, libmpv and everything they link to into the bundle.
"$qt/bin/macdeployqt" "$app" -qmldir="$root/qml" -always-overwrite -verbose=1 ${deploy_args[@]+"${deploy_args[@]}"}
if [ -d "$app/Contents/PlugIns/sqldrivers" ]; then
  find "$app/Contents/PlugIns/sqldrivers" -type f ! -name 'libqsqlite*' -delete
fi
restore_sql
trap - EXIT

# macdeployqt does not reliably copy Qt's TLS backend plugins, and without one every HTTPS
# request in the bundle fails (Google sign-in, Drive backups, translation). Copy them in
# explicitly and fail the build if the Secure Transport backend is missing. The Qt installer
# puts plugins in $qt/plugins; Homebrew uses share/qt/plugins under its prefix.
tls_src=
for candidate in "$qt/plugins/tls" "$qt/share/qt/plugins/tls" "$qt/lib/qt6/plugins/tls"; do
  if [ -f "$candidate/libqsecuretransportbackend.dylib" ]; then
    tls_src="$candidate"
    break
  fi
done
if [ -z "$tls_src" ]; then
  echo "error: libqsecuretransportbackend.dylib not found under $qt; HTTPS would not work in the app" >&2
  exit 1
fi
mkdir -p "$app/Contents/PlugIns/tls"
cp "$tls_src"/*.dylib "$app/Contents/PlugIns/tls/"
if [ ! -f "$app/Contents/PlugIns/tls/libqsecuretransportbackend.dylib" ]; then
  echo "error: TLS backend missing from $app/Contents/PlugIns/tls" >&2
  exit 1
fi

codesign --force --deep --sign - "$app"

dmg="$work/LangPlayer-$version-macos-$label.dmg"
rm -f "$dmg"
hdiutil create -volname LangPlayer -srcfolder "$app" -ov -format UDZO "$dmg" >/dev/null
echo "Built: $dmg"
