#!/usr/bin/env bash
# Downloads the pinned LGPL libmpv for Windows release/MSIX builds:
#
#   packaging/windows/fetch-libmpv-lgpl.sh [dir]   # default: build-windows/libmpv
#
# media-kit/libmpv-win32-video-build 2023-09-24 (mpv 0.36, FFmpeg 6) is built
# with mpv -Dgpl=false and FFmpeg --disable-gpl --disable-nonfree, so the
# single self-contained libmpv-2.dll carries no x264/x265/dvdnav. This is
# used instead of the MSYS2 mpv package, whose libmpv/FFmpeg are GPL.
# Pass the folder as MPV_ROOT; deploy.sh copies libmpv-2.dll into the bundle
# and packaging/check-lgpl-bundle.sh then asserts no GPL media DLLs shipped.
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
dest="${1:-$root/build-windows/libmpv}"

archive="mpv-dev-x86_64-20230924-git-652a1dd.7z"
archive_sha256=dce982222d7a23e4a1c6f0fb6cc39f6e899a6714624b95ea49cff6558ee97572
url="https://github.com/media-kit/libmpv-win32-video-build/releases/download/2023-09-24/$archive"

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

# Archive layout: include/mpv/*.h, libmpv.dll.a, libmpv-2.dll at the root.
for required in include/mpv/client.h libmpv.dll.a libmpv-2.dll; do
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

echo "LGPL libmpv in $dest"
