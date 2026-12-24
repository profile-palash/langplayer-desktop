#!/usr/bin/env bash
set -euo pipefail

dir="${1:?usage: prune-gpl-media.sh <bundle-dir>}"
[ -d "$dir" ] || { echo "Bundle directory not found: $dir" >&2; exit 1; }

# Remove GPL-only codecs and the unused MSYS2 FFmpeg stack that can accompany
# them. Windows playback uses the self-contained LGPL libmpv-2.dll instead.
find "$dir" -type f \( \
  -iname '*x264*' -o -iname '*x265*' -o -iname '*dvdnav*' \
  -o -iname '*dvdread*' -o -iname '*fdk-aac*' -o -iname '*xvid*' \
  -o -iname 'avcodec*.dll' -o -iname 'avformat*.dll' \
  -o -iname 'avutil*.dll' -o -iname 'avfilter*.dll' \
  -o -iname 'avdevice*.dll' -o -iname 'swscale*.dll' \
  -o -iname 'swresample*.dll' -o -iname 'postproc*.dll' \
  -o -iname 'libass*.dll' -o -iname 'qffmpegmediaplugin.dll' \
\) -delete
