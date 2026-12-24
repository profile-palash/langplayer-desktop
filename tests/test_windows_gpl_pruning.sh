#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
bundle="$(mktemp -d)"
trap 'rm -rf "$bundle"' EXIT

touch "$bundle"/{libdvdnav-4.dll,libdvdread-8.dll,libx264-165.dll,libx265-224.dll,xvidcore.dll}
touch "$bundle"/{avcodec-61.dll,avformat-61.dll,avutil-59.dll,libass-9.dll,qffmpegmediaplugin.dll}
touch "$bundle"/{libmpv-2.dll,libcrypto-3-x64.dll}
cp "$root/THIRD-PARTY-NOTICES.txt" "$bundle/"

if bash "$root/packaging/check-lgpl-bundle.sh" "$bundle" >/dev/null 2>&1; then
  echo "LGPL check unexpectedly accepted GPL-only media DLLs" >&2
  exit 1
fi

bash "$root/packaging/windows/prune-gpl-media.sh" "$bundle"
bash "$root/packaging/check-lgpl-bundle.sh" "$bundle"

for dll in libdvdnav-4.dll libdvdread-8.dll libx264-165.dll libx265-224.dll \
           xvidcore.dll avcodec-61.dll avformat-61.dll avutil-59.dll \
           libass-9.dll qffmpegmediaplugin.dll; do
  if [ -e "$bundle/$dll" ]; then
    echo "GPL/unused media DLL remains in bundle: $dll" >&2
    exit 1
  fi
done

test -f "$bundle/libmpv-2.dll"
test -f "$bundle/libcrypto-3-x64.dll"
test -f "$bundle/THIRD-PARTY-NOTICES.txt"
