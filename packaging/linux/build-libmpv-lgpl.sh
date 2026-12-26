#!/usr/bin/env bash
# Build LGPL-only FFmpeg and libmpv for the AppImage.
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
work="$root/build-appimage/lgpl-media-src"
prefix="${1:-$root/build-appimage/lgpl-media}"
ffmpeg_tag="${FFMPEG_TAG:-n7.1.1}"
mpv_tag="${MPV_TAG:-v0.40.0}"
jobs="${JOBS:-$(nproc)}"

for tool in git make meson ninja pkg-config nasm; do
  command -v "$tool" >/dev/null || { echo "error: $tool is required to build LGPL media libraries" >&2; exit 1; }
done

rm -rf "$work"
mkdir -p "$work"
git clone --depth 1 --branch "$ffmpeg_tag" https://github.com/FFmpeg/FFmpeg.git "$work/ffmpeg"
git clone --depth 1 --branch "$mpv_tag" https://github.com/mpv-player/mpv.git "$work/mpv"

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
