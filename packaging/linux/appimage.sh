#!/usr/bin/env bash
# Builds LangPlayer-<version>-x86_64.AppImage with linuxdeploy and its Qt plugin.
#
#   packaging/linux/appimage.sh            # uses qmake6 / qmake from PATH
#   QMAKE=/opt/Qt/6.12.1/gcc_64/bin/qmake packaging/linux/appimage.sh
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
# Pinned exact releases + SHA-256 (docs/DEPENDENCIES.md). Never the moving
# "continuous" builds: the same source must package with the same tools.
# The hash is verified on every run, including for a cached copy; a cached
# file that does not match is downloaded again and verified again.
check_sha256() { # file expected
  local actual
  actual="$(sha256sum "$1" | cut -d' ' -f1)"
  [ "$actual" = "$2" ]
}
fetch() { # name url sha256
  if [ -x "$tools/$1" ] && check_sha256 "$tools/$1" "$3"; then
    return 0
  fi
  curl -fsSL -o "$tools/$1.tmp" "$2"
  if ! check_sha256 "$tools/$1.tmp" "$3"; then
    echo "error: SHA-256 mismatch for $1 (expected $3)" >&2
    rm -f "$tools/$1.tmp"
    exit 1
  fi
  mv "$tools/$1.tmp" "$tools/$1"
  chmod +x "$tools/$1"
}
fetch linuxdeploy \
  "https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1/linuxdeploy-x86_64.AppImage" \
  c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d
fetch linuxdeploy-plugin-qt \
  "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/1-alpha-20250213-1/linuxdeploy-plugin-qt-x86_64.AppImage" \
  15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724

media_prefix="$work/lgpl-media"
bash "$root/packaging/linux/build-libmpv-lgpl.sh" "$media_prefix"
export PKG_CONFIG_PATH="$media_prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
export LD_LIBRARY_PATH="$media_prefix/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

cmake -S "$root" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
  -DLANGPLAYER_PRODUCTION_BUILD=ON \
  -DLANGPLAYER_REQUIRE_GOOGLE_CLIENT_SECRET="${LANGPLAYER_REQUIRE_GOOGLE_CLIENT_SECRET:-OFF}"
cmake --build "$work/build"
rm -rf "$work/AppDir"
DESTDIR="$work/AppDir" cmake --install "$work/build"

# The Qt plugin finds QML imports by scanning these sources. Only the xcb platform plugin is bundled:
# on Wayland desktops the AppImage runs through XWayland, which every compositor provides.
export QML_SOURCES_PATHS="$root/qml"
export APPIMAGE_EXTRACT_AND_RUN=1
export LINUXDEPLOY_OUTPUT_VERSION="$version"

# Saved words need QSQLITE. The other Qt SQL drivers need client libraries we do not ship
# (libqsqlmimer wants libmimerapi.so), and the Qt plugin fails if it tries to bundle them.
# Move them aside before linuxdeploy runs, then put them back into the Qt installation.
qt_plugins="$("$QMAKE" -query QT_INSTALL_PLUGINS)"
sql_drivers="$qt_plugins/sqldrivers"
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

cd "$work"
"$tools/linuxdeploy" --appdir AppDir \
  --desktop-file "$root/packaging/linux/langplayer.desktop" \
  --icon-file "$root/resources/langplayer.svg" \
  --plugin qt

restore_sql
trap - EXIT

format_dependencies="$(ldd "$media_prefix/lib/libavformat.so")"
appdir_has_library() {
  local library="$1" candidate resolved
  while IFS= read -r candidate; do
    resolved="$(readlink -f "$candidate" 2>/dev/null || true)"
    case "$resolved" in
      "$work/AppDir"/*) return 0 ;;
    esac
  done < <(find "$work/AppDir" \( -type f -o -type l \) -name "$library" -print)
  return 1
}
for library in libssl.so.3 libcrypto.so.3; do
  if ! appdir_has_library "$library"; then
    library_path="$(printf '%s\n' "$format_dependencies" |
      awk -v library="$library" '$1 == library && $2 == "=>" { print $3; exit }')"
    if [ -z "$library_path" ] || [ ! -e "$library_path" ]; then
      echo "error: could not locate $library linked by bundled libavformat" >&2
      exit 1
    fi
    mkdir -p "$work/AppDir/usr/lib"
    cp "$(readlink -f "$library_path")" "$work/AppDir/usr/lib/$library"
  fi
  if ! appdir_has_library "$library"; then
    echo "error: $library is missing from the AppImage AppDir" >&2
    exit 1
  fi
done

# Bundle a CA certificate store. The bundled OpenSSL/Qt look for system CAs in
# distribution-specific paths; on a user's distribution that does not match, no CA
# certificates are found and every HTTPS request (translation, dictionary, Drive)
# fails verification. src/main.cpp loads this bundle when the system store is empty.
ca_bundle=
for candidate in /etc/ssl/certs/ca-certificates.crt /etc/pki/tls/certs/ca-bundle.crt \
                 /etc/ssl/cert.pem /etc/ssl/certs/ca-bundle.pem; do
  if [ -f "$candidate" ]; then ca_bundle="$candidate"; break; fi
done
if [ -z "$ca_bundle" ]; then
  echo "error: no CA certificate bundle found on the build system" >&2
  exit 1
fi
mkdir -p "$work/AppDir/usr/share/ca-certificates"
cp "$ca_bundle" "$work/AppDir/usr/share/ca-certificates/ca-certificates.crt"
if [ ! -s "$work/AppDir/usr/share/ca-certificates/ca-certificates.crt" ]; then
  echo "error: CA certificate bundle is missing from the AppImage AppDir" >&2
  exit 1
fi

if [ -d "$work/AppDir" ]; then
  while IFS= read -r -d '' dir; do
    find "$dir" -type f ! -name 'libqsqlite*' -delete
  done < <(find "$work/AppDir" -type d -name sqldrivers -print0)
fi

mkdir -p "$work/AppDir/usr/share/licenses/langplayer"
cp "$root/THIRD-PARTY-NOTICES.txt" "$root/EULA.md" "$work/AppDir/usr/share/licenses/langplayer/"
bash "$root/packaging/check-lgpl-bundle.sh" "$work/AppDir"
"$tools/linuxdeploy" --appdir AppDir --output appimage

echo "Built: $(ls "$work"/LangPlayer-*.AppImage)"
