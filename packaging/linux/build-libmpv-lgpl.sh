#!/usr/bin/env bash
# Build LGPL-only FFmpeg and libmpv for the AppImage.
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
work="$root/build-appimage/lgpl-media-src"
prefix="${1:-$root/build-appimage/lgpl-media}"
# Pinned exact commits (docs/DEPENDENCIES.md). Tags are kept for reading;
# the build fails if a tag ever points at a different commit. No environment
# override: updating playback libraries is a deliberate, reviewed change.
ffmpeg_tag=n7.1.1
ffmpeg_commit=db69d06eeeab4f46da15030a80d539efb4503ca8
mpv_tag=v0.40.0
mpv_commit=e48ac7ce08462f5e33af6ef9deeac6fa87eef01e
jobs="${JOBS:-$(nproc)}"

for tool in git make meson ninja pkg-config nasm; do
  command -v "$tool" >/dev/null || { echo "error: $tool is required to build LGPL media libraries" >&2; exit 1; }
done

rm -rf "$work"
mkdir -p "$work"
clone_pinned() { # url tag commit dir
  git clone --depth 1 --branch "$2" "$1" "$4"
  local head
  head="$(git -C "$4" rev-parse HEAD)"
  if [ "$head" != "$3" ]; then
    echo "error: $2 resolved to $head, expected pinned commit $3" >&2
    exit 1
  fi
}
clone_pinned https://github.com/FFmpeg/FFmpeg.git "$ffmpeg_tag" "$ffmpeg_commit" "$work/ffmpeg"
clone_pinned https://github.com/mpv-player/mpv.git "$mpv_tag" "$mpv_commit" "$work/mpv"

(
  cd "$work/ffmpeg"
  ./configure \
    --prefix="$prefix" \
    --libdir="$prefix/lib" \
    --shlibdir="$prefix/lib" \
    --pkgconfigdir="$prefix/lib/pkgconfig" \
    --enable-shared \
    --disable-static \
    --disable-gpl \
    --disable-nonfree \
    --enable-version3 \
    --enable-openssl \
    --disable-autodetect \
    --disable-programs \
    --disable-doc \
    --disable-debug \
    --disable-avdevice \
    --disable-libx264 \
    --disable-libx265 \
    --disable-libxvid \
    --enable-pic \
    --enable-zlib
  grep -qx '#define CONFIG_GPL 0' config.h
  grep -qx '#define CONFIG_NONFREE 0' config.h
  grep -qx '#define CONFIG_OPENSSL 1' config.h
  grep -qx '#define CONFIG_HTTPS_PROTOCOL 1' config_components.h
  grep -qx '#define CONFIG_TLS_PROTOCOL 1' config_components.h
  make -j"$jobs"
  make install
)

export PKG_CONFIG_PATH="$prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
for library in libavcodec libavfilter libavformat libavutil libswresample libswscale; do
  libdir="$(pkg-config --variable=libdir "$library")"
  if [ "$libdir" != "$prefix/lib" ]; then
    echo "error: $library resolved outside the LGPL FFmpeg prefix: $libdir" >&2
    exit 1
  fi
done
if ! ldd "$prefix/lib/libavformat.so" | grep -q 'libssl\.so'; then
  echo "error: installed libavformat does not link to OpenSSL in $prefix/lib" >&2
  exit 1
fi

meson setup "$work/mpv-build" "$work/mpv" \
  --prefix="$prefix" \
  --libdir=lib \
  --buildtype=release \
  -Dgpl=false \
  -Dlibmpv=true \
  -Dcplayer=false \
  -Ddvdnav=disabled
meson compile -C "$work/mpv-build" -j "$jobs"
meson install -C "$work/mpv-build"

mpv_library="$(find "$prefix/lib" -maxdepth 1 -type f -name 'libmpv.so*' -print -quit)"
if [ -z "$mpv_library" ]; then
  echo "error: libmpv was not installed in $prefix/lib" >&2
  exit 1
fi
forbidden_media="$(find "$prefix" -type f \( -iname '*x264*' -o -iname '*x265*' -o -iname '*xvid*' \
  -o -iname '*dvdnav*' -o -iname '*dvdread*' \) -print -quit)"
if [ -n "$forbidden_media" ]; then
  echo "error: GPL media components found in $prefix" >&2
  exit 1
fi

echo "Built LGPL-only FFmpeg $ffmpeg_tag and libmpv $mpv_tag in $prefix"
