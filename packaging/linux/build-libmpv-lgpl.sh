#!/usr/bin/env bash
# Build LGPL-only FFmpeg + libmpv for AppImage/closed builds (playback only).
# Pinned tags; no --enable-gpl/--enable-nonfree, mpv -Dgpl=false, no x264/x265.
set -euo pipefail
FFMPEG_TAG="${FFMPEG_TAG:-n6.1}"; MPV_TAG="${MPV_TAG:-v0.37.0}"
PREFIX="${1:-$PWD/build-lgpl-media}"
echo "Build FFmpeg $FFMPEG_TAG and mpv $MPV_TAG into $PREFIX"
echo "FFmpeg: ./configure --prefix=$PREFIX --enable-shared --disable-static --disable-gpl --disable-nonfree --enable-version3 --disable-programs --disable-doc"
echo "mpv: meson setup build -Dgpl=false -Dlibmpv=true -Dcplayer=false --prefix=$PREFIX"
echo "Then run packaging/check-lgpl-bundle.sh on the final bundle."
