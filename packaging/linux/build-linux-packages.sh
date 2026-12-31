#!/usr/bin/env bash
# Build native Linux packages: .deb (Debian/Ubuntu), .rpm (Fedora) and
# .pkg.tar.zst (Arch) from one staged /usr install tree.
#
#   packaging/linux/build-linux-packages.sh                 # build + all three
#   packaging/linux/build-linux-packages.sh deb|rpm|pacman  # build + one
#   packaging/linux/build-linux-packages.sh <build-dir> <stage>/usr
#                                                           # package a staged tree (CI)
#
# Output: dist/langplayer_<version>_amd64.deb, dist/langplayer-<version>-1.x86_64.rpm,
#         dist/langplayer-<version>-1-x86_64.pkg.tar.zst
# Dependency names are written per distribution below; the binary itself links
# Qt 6 / libmpv from the build system, so build on the oldest release you support.
# Google secret lives on the server, never in packages.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
dist="$root/dist"; mkdir -p "$dist"
version="$(sed -n '/^project(langplayer/,/)/s/.*VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")"
[ -n "$version" ] || { echo "error: could not read version" >&2; exit 1; }
formats="${FORMATS:-deb rpm pacman}"; stage=""
case "${1:-}" in
  deb|rpm|pacman) formats="$1";;
  "") ;;
  *) stage="$(cd "$(dirname "$2")" && pwd)";;  # $2 = <stage>/usr
esac
if [ -z "$stage" ]; then
  work="$root/build-linux-packages"; stage="$work/stage"
  generator=(); command -v ninja >/dev/null && generator=(-G Ninja)
  cmake -S "$root" -B "$work/build" "${generator[@]}" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr -DLANGPLAYER_BUILD_TESTS=OFF -DLANGPLAYER_PRODUCTION_BUILD=ON \
    -DLANGPLAYER_REQUIRE_GOOGLE_CLIENT_SECRET="${LANGPLAYER_REQUIRE_GOOGLE_CLIENT_SECRET:-OFF}"
  cmake --build "$work/build"
  rm -rf "$stage"; DESTDIR="$stage" cmake --install "$work/build"
fi
test -x "$stage/usr/bin/langplayer"
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT

# Package from a cleaned copy of the stage, pruning any devel files
# (headers, static libraries, CMake/pkg-config) a dependency install may
# have dropped into the tree: rpmbuild rejects unpackaged files and the
# other formats must not ship them either.
mkdir -p "$tmp/stage"; cp -a "$stage/." "$tmp/stage/"; stage="$tmp/stage"
rm -rf "$stage/usr/include"
find "$stage/usr" -type d \( -name cmake -o -name pkgconfig \) -prune -exec rm -rf {} +
find "$stage/usr" -type f \( -name '*.a' -o -name '*.la' \) -delete
find "$stage/usr" -type d -empty -delete
find "$stage/usr" \( -path '*/include/*' -o -name '*.a' -o -name '*.la' \
  -o -name '*-config.cmake' -o -name '*.pc' \) -print > "$tmp/devel.list"
if [ -s "$tmp/devel.list" ]; then
  echo "error: devel files left in staged tree:" >&2; cat "$tmp/devel.list" >&2; exit 1
fi

for format in $formats; do case "$format" in
deb)
  cp -a "$stage" "$tmp/deb"; mkdir -p "$tmp/deb/DEBIAN"; chmod 755 "$tmp/deb/DEBIAN"
  # Every Qt library and QML module the app links or imports, each
  # versioned >= 6.8 (#160): without the version, apt happily installs
  # this .deb on Ubuntu 24.04 (Qt 6.4) and the app then fails to start.
  # Debian 13 ships a new enough Qt; Ubuntu 24.04 users take the
  # AppImage instead (README says so in plain words).
  cat > "$tmp/deb/DEBIAN/control" <<EOF
Package: langplayer
Version: $version
Section: video
Priority: optional
Architecture: amd64
Depends: libqt6core6t64 (>= 6.8) | libqt6core6 (>= 6.8), libqt6gui6t64 (>= 6.8) | libqt6gui6 (>= 6.8), libqt6widgets6t64 (>= 6.8) | libqt6widgets6 (>= 6.8), libqt6network6t64 (>= 6.8) | libqt6network6 (>= 6.8), libqt6opengl6t64 (>= 6.8) | libqt6opengl6 (>= 6.8), libqt6concurrent6t64 (>= 6.8) | libqt6concurrent6 (>= 6.8), libqt6qml6 (>= 6.8), libqt6quick6 (>= 6.8), libqt6quickcontrols2-6 (>= 6.8), libqt6sql6t64 (>= 6.8) | libqt6sql6 (>= 6.8), libqt6sql6-sqlite (>= 6.8), libqt6texttospeech6 (>= 6.8), libqt6multimedia6 (>= 6.8), qml6-module-qtqml (>= 6.8), qml6-module-qtquick (>= 6.8), qml6-module-qtquick-controls (>= 6.8), qml6-module-qtquick-templates (>= 6.8), qml6-module-qtquick-layouts (>= 6.8), qml6-module-qtquick-window (>= 6.8), qml6-module-qtquick-dialogs (>= 6.8), qml6-module-qtquick-shapes (>= 6.8), qml6-module-qtqml-workerscript (>= 6.8), libmpv2 | libmpv1, libsqlite3-0, libc6, libstdc++6
Maintainer: Palash <https://langplayer.palashh.com.bd/>
Homepage: https://langplayer.palashh.com.bd/
Description: Learn languages with movies
 Watch films and series with two subtitle languages, click any word for its
 meaning and pronunciation, save words and practise them with games.
 .
 This package needs Qt 6.8 or newer, as in Debian 13. On Ubuntu 24.04,
 use the AppImage instead.
EOF
  dpkg-deb --root-owner-group --build "$tmp/deb" "$dist/langplayer_${version}_amd64.deb"
  # No `| grep -q` here or below: grep exits on first match, the listing
  # tool then dies with SIGPIPE/EPIPE and pipefail fails the build (v0.1.3).
  dpkg-deb -c "$dist/langplayer_${version}_amd64.deb" > "$tmp/deb.list"
  grep -q 'usr/bin/langplayer' "$tmp/deb.list";;
rpm)
  mkdir -p "$tmp/rpmbuild"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}
  cat > "$tmp/rpmbuild/SPECS/langplayer.spec" <<EOF
%global debug_package %{nil}
Name: langplayer
Version: $version
Release: 1
Summary: Learn languages with movies
License: GPL-3.0-or-later
URL: https://langplayer.palashh.com.bd/
Requires: qt6-qtbase, qt6-qtdeclarative, qt6-qtspeech, qt6-qtmultimedia, mpv-libs, sqlite-libs
%description
Watch films and series with two subtitle languages, click any word for its
meaning and pronunciation, save words and practise them with games.
%install
cp -a $stage/. %{buildroot}/
%files
/usr/bin/langplayer
/usr/share/applications/*
/usr/share/icons/hicolor/scalable/apps/*
/usr/share/metainfo/*
/usr/share/licenses/langplayer/*
EOF
  rpmbuild --define "_topdir $tmp/rpmbuild" --target x86_64 -bb "$tmp/rpmbuild/SPECS/langplayer.spec"
  cp "$tmp"/rpmbuild/RPMS/x86_64/langplayer-"$version"-1.x86_64.rpm "$dist/"
  rpm -qlp "$dist/langplayer-$version-1.x86_64.rpm" > "$tmp/rpm.list"
  grep -qx /usr/bin/langplayer "$tmp/rpm.list";;
pacman)
  mkdir -p "$tmp/pkg"; cp -a "$stage/." "$tmp/pkg/"
  size="$(du -sb "$tmp/pkg" | cut -f1)"
  cat > "$tmp/pkg/.PKGINFO" <<EOF
pkgname = langplayer
pkgbase = langplayer
pkgver = $version-1
pkgdesc = Learn languages with movies
url = https://langplayer.palashh.com.bd/
builddate = $(date +%s)
packager = Palash
size = $size
arch = x86_64
license = GPL-3.0-or-later
depend = qt6-base
depend = qt6-declarative
depend = qt6-speech
depend = qt6-multimedia
depend = mpv
depend = sqlite
EOF
  (cd "$tmp/pkg" && tar --zstd -cf "$dist/langplayer-$version-1-x86_64.pkg.tar.zst" .PKGINFO usr)
  tar --zstd -tf "$dist/langplayer-$version-1-x86_64.pkg.tar.zst" > "$tmp/pacman.list"
  grep -qx usr/bin/langplayer "$tmp/pacman.list";;
esac; done
echo "Built in $dist:"; ls -1 "$dist"
