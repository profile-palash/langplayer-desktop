#!/usr/bin/env bash
# Downloads the pinned LGPL libmpv for Windows release/MSIX builds:
#
#   packaging/windows/fetch-libmpv-lgpl.sh [dir]   # default: build-windows/libmpv
#
# Official mpv v0.42.0 LGPL build (mpv-player/mpv release asset
# libmpv-v0.42.0-x86_64-w64-mingw32-lgpl.zip): built with mpv -Dgpl=false
# against the LGPL FFmpeg variant, so the single self-contained
# libmpv-2.dll carries no x264/x265/dvdnav. This replaces the old
# media-kit 0.36 / FFmpeg 6 (2023) build and is used instead of the MSYS2
# mpv package, whose libmpv/FFmpeg are GPL. See docs/DEPENDENCIES.md.
# Pass the folder as MPV_ROOT; deploy.sh copies libmpv-2.dll into the bundle
# and packaging/check-lgpl-bundle.sh then asserts no GPL media DLLs shipped.
#
# The archive is downloaded and SHA-256-verified on every run; an existing
# copy is never trusted as-is.
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
dest="${1:-$root/build-windows/libmpv}"

archive="libmpv-v0.42.0-x86_64-w64-mingw32-lgpl.zip"
archive_sha256=8e5f77430efc53ef175804ba6618527e3af0448a0dcabf04d3cc72659d1a6fce
url="https://github.com/mpv-player/mpv/releases/download/v0.42.0/$archive"

check() { # file sha256
  local actual
  if command -v sha256sum >/dev/null 2>&1; then
    actual="$(sha256sum "$1" | cut -d' ' -f1)"
  else
    actual="$(shasum -a 256 "$1" | cut -d' ' -f1)"
  fi
  if [ "$actual" != "$2" ]; then
    echo "Checksum mismatch for $1: got $actual, expected $2" >&2
    exit 1
  fi
}

sevenzip=""
for candidate in 7z 7za 7zz "/c/Program Files/7-Zip/7z.exe" "/c/Program Files (x86)/7-Zip/7z.exe"; do
  if command -v "$candidate" >/dev/null 2>&1 || [ -x "$candidate" ]; then
    sevenzip="$candidate"
    break
  fi
done
if [ -z "$sevenzip" ]; then
  echo "7-Zip not found; install p7zip (MSYS2: pacman -S p7zip) to unpack $archive" >&2
  exit 1
fi

rm -rf "$dest"
mkdir -p "$dest"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

curl -fsSL -o "$tmp/$archive" "$url"
check "$tmp/$archive" "$archive_sha256"
"$sevenzip" x -y -o"$dest" "$tmp/$archive" >/dev/null

# Archive layout: include/mpv/*.h, libmpv.dll.a, libmpv-2.dll, LICENSE.LGPL
# at the root, plus libbluray BD-J jars we do not ship (no Blu-ray Java menus
# in LangPlayer) — remove them so they can never ride along into a bundle.
rm -f "$dest"/libbluray*.jar
for required in include/mpv/client.h libmpv.dll.a libmpv-2.dll LICENSE.LGPL; do
  if [ ! -f "$dest/$required" ]; then
    echo "LGPL libmpv archive is missing $required" >&2
    exit 1
  fi
done
# Nothing GPL-only may ride along in the archive.
if find "$dest" -type f \( -iname '*x264*' -o -iname '*x265*' -o -iname '*dvdnav*' \
     -o -iname '*dvdread*' -o -iname '*fdk-aac*' -o -iname '*xvid*' \) | grep -q .; then
  echo "GPL-only media files found in LGPL libmpv archive" >&2
  exit 1
fi
# The DLL is one static binary, so filename checks are not enough: read the
# FFmpeg configuration string embedded in it. A plain "x264" search would
# false-positive on option names and SEI parsing, so assert the exact
# configure switches instead. The LGPL build must explicitly disable the
# GPL-only pieces and must not enable GPL at all.
for disabled in --disable-libx264 --disable-libx265 --disable-libxvid \
                --disable-libdvdnav --disable-libdvdread --disable-libfdk-aac; do
  if ! grep -a -q -- "$disabled" "$dest/libmpv-2.dll"; then
    echo "libmpv-2.dll does not contain $disabled; not the LGPL build?" >&2
    exit 1
  fi
done
for enabled in --enable-gpl --enable-libx264 --enable-libx265 --enable-libxvid \
               --enable-libdvdnav --enable-libdvdread --enable-libfdk-aac \
               --enable-nonfree; do
  if grep -a -q -- "$enabled" "$dest/libmpv-2.dll"; then
    echo "libmpv-2.dll contains $enabled; GPL/nonfree build, refusing" >&2
    exit 1
  fi
done

echo "LGPL libmpv in $dest"
