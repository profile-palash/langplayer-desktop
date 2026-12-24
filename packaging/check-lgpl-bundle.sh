#!/usr/bin/env bash
# Fail closed-source packaging if GPL-only media components are present.
set -euo pipefail
dir="${1:?usage: check-lgpl-bundle.sh <bundle-dir>}"
bad=$(find "$dir" -type f \( -iname '*x264*' -o -iname '*x265*' -o -iname '*dvdnav*' -o -iname '*dvdread*' -o -iname '*fdk-aac*' -o -iname '*xvid*' \) -print)
if [ -n "$bad" ]; then echo "GPL/nonfree media components found:" >&2; echo "$bad" >&2; exit 1; fi
find "$dir" -iname 'THIRD-PARTY-NOTICES*' -print -quit | grep -q . || { echo "THIRD-PARTY-NOTICES missing" >&2; exit 1; }
echo "LGPL bundle check passed: no x264/x265/GPL-only media files, notices present."
