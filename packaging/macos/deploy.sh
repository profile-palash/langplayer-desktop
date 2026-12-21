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
#   QT_ROOT_DIR=~/Qt/6.9.3/macos MPV_ROOT=build-macos/libmpv ARCHS="arm64;x86_64" packaging/macos/deploy.sh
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

cmake_args=(-DCMAKE_BUILD_TYPE=Release -DLANGPLAYER_BUILD_TESTS=OFF -DCMAKE_PREFIX_PATH="$qt"
  -DCMAKE_OSX_ARCHITECTURES="$archs" -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0)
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
restore_sql() {
  if [ -n "$sql_stash" ] && [ -d "$sql_stash" ]; then
    find "$sql_stash" -type f -exec mv {} "$sql_drivers/" \;
    rm -rf "$sql_stash"
    sql_stash=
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

# Qt Multimedia bundles FFmpeg 7. libmpv from fetch-libmpv.sh was built against FFmpeg 6 and aborts
# at startup if it loads a different libavutil ("libavutil: 58.2.100 -> 59.39.100").
if [ -n "${MPV_ROOT:-}" ]; then
  frameworks="$app/Contents/Frameworks"
  for lib in libavutil.dylib libavcodec.dylib libavformat.dylib libavfilter.dylib libswscale.dylib libswresample.dylib; do
    if [ -f "$mpv_root/lib/$lib" ]; then
      cp -f "$mpv_root/lib/$lib" "$frameworks/$lib"
    fi
  done
fi

codesign --force --deep --sign - "$app"

dmg="$work/LangPlayer-$version-macos-$label.dmg"
rm -f "$dmg"
hdiutil create -volname LangPlayer -srcfolder "$app" -ov -format UDZO "$dmg" >/dev/null
echo "Built: $dmg"
