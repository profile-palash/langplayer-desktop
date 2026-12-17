#!/usr/bin/env bash
# Downloads a prebuilt universal (Apple silicon + Intel) libmpv for macOS release builds:
#
#   packaging/macos/fetch-libmpv.sh [dir]     # default: build-macos/libmpv
#
# Homebrew only ships mpv for the Mac it runs on, and no longer for Intel at all, so releases use
# the LGPL libmpv from https://github.com/media-kit/libmpv-darwin-build (mpv 0.36, FFmpeg 6,
# VideoToolbox) plus the matching API headers from mpv itself. Pass the folder as MPV_ROOT.
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
dest="${1:-$root/build-macos/libmpv}"

build_tag=v0.7.3
mpv_tag=v0.36.0
archive="libmpv-libs_${build_tag}_macos-universal-video-full"
archive_sha256=f570695d8ba8534835dd4cba0b6e275579c1c22c01a9da0442748ca37e2daac1
headers=(
  "client.h 287181025de368777fa30f6f636c1915e77cc551ffe132993528f08ff4a64ae4"
  "render.h 0a93aa38bd3994f96860c1d68adafeba87c97b174456d13ec0b18a855180bd19"
  "render_gl.h 7bb28b46420b7c85247ac316cec5e2146469418f03d4c78d7b268beeeb9882f2"
  "stream_cb.h 5d835aedd37cf76c14b7bfdcf91741bdf5fe052623d1ae1253d8de09a7f9bc34"
)

check() { # file sha256
  local actual
  actual="$(shasum -a 256 "$1" | cut -d' ' -f1)"
  if [ "$actual" != "$2" ]; then
    echo "Checksum mismatch for $1: got $actual, expected $2" >&2
    exit 1
  fi
}

rm -rf "$dest"
mkdir -p "$dest/lib" "$dest/include/mpv"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

curl -fsSL -o "$tmp/libmpv.tar.gz" \
  "https://github.com/media-kit/libmpv-darwin-build/releases/download/$build_tag/$archive.tar.gz"
check "$tmp/libmpv.tar.gz" "$archive_sha256"
tar xzf "$tmp/libmpv.tar.gz" -C "$tmp"
cp "$tmp/$archive"/*.dylib "$dest/lib/"

for entry in "${headers[@]}"; do
  read -r name sha <<<"$entry"
  curl -fsSL -o "$dest/include/mpv/$name" "https://raw.githubusercontent.com/mpv-player/mpv/$mpv_tag/libmpv/$name"
  check "$dest/include/mpv/$name" "$sha"
done

echo "libmpv in $dest"
