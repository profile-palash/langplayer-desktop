#!/usr/bin/env bash
# Regression guard for issue #99 (stable core pinning): CI and packaging
# must never go back to floating downloads, and mpv's ytdl hook must stay
# disabled. Run from anywhere; checks the repository this script lives in.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"
fail=0
note() { echo "check_pinned_dependencies: $*" >&2; fail=1; }

# 1. No moving "continuous" download URLs in workflows or packaging scripts.
if grep -rn 'releases/download/continuous\|/continuous/' .github/workflows packaging \
     --include='*.yml' --include='*.sh' >/dev/null; then
  grep -rn 'releases/download/continuous\|/continuous/' .github/workflows packaging \
    --include='*.yml' --include='*.sh' >&2
  note "continuous download URL found (pin an exact version + SHA-256)"
fi

# 2. Every GitHub Action is pinned to a full 40-character commit SHA.
while IFS= read -r line; do
  case "$line" in
    *@[0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f]*) ;;
    *) note "action not SHA-pinned: $line" ;;
  esac
  sha="$(printf '%s' "$line" | sed -n 's/.*@\([0-9a-f]\{40\}\).*/\1/p')"
  [ -n "$sha" ] || note "action pin is not a full 40-char SHA: $line"
done < <(grep -rh 'uses:' .github/workflows | sed 's/^ *//')

# 3. No floating runner labels.
if grep -rn 'runs-on:.*-latest' .github/workflows >/dev/null; then
  grep -rn 'runs-on:.*-latest' .github/workflows >&2
  note "floating *-latest runner found (pin ubuntu-24.04/macos-15/windows-2025)"
fi

# 4. The GPL MSYS2 mpv package must not come back in any job.
if grep -rn 'mpv:p' .github/workflows >/dev/null; then
  grep -rn 'mpv:p' .github/workflows >&2
  note "MSYS2 mpv:p (GPL) found in a workflow"
fi

# 5. PKGBUILD must carry a real checksum, never SKIP.
if grep -q "sha256sums=('SKIP')" packaging/arch/PKGBUILD; then
  note "PKGBUILD sha256sums is SKIP"
fi

# 6. mpv ytdl hook stays disabled in both libmpv instances.
for file in src/mpvitem.cpp src/asr.cpp; do
  grep -q '"ytdl", "no"' "$file" || note "$file no longer sets ytdl=no"
done
if grep -rn '"ytdl", "yes"\|ytdl-format' src/ >/dev/null; then
  note "ytdl appears to be enabled in src/"
fi

[ "$fail" -eq 0 ] && echo "Pinned-dependency checks passed."
exit "$fail"
