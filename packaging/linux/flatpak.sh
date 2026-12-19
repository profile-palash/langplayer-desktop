#!/usr/bin/env bash
# Builds a Flatpak of LangPlayer and a single-file bundle.
#
# One-time setup (Flathub remote and the pinned KDE runtime):
#   flatpak remote-add --if-not-exists --user flathub https://flathub.org/repo/flathub.flatpakrepo
#   flatpak install --user -y flathub org.kde.Platform//6.8 org.kde.Sdk//6.8
#
# Then, from anywhere:
#   packaging/linux/flatpak.sh
#
# Output:
#   build-flatpak/LangPlayer.flatpak
# Install it with:
#   flatpak install --user build-flatpak/LangPlayer.flatpak
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
work="$root/build-flatpak"
manifest="$root/packaging/linux/io.github.profile_palash.LangPlayer.yml"

command -v flatpak-builder >/dev/null
mkdir -p "$work"

flatpak-builder --force-clean --user --install-deps-from=flathub \
  --repo="$work/repo" --state-dir="$work/state" \
  "$work/build" "$manifest"

flatpak build-bundle "$work/repo" "$work/LangPlayer.flatpak" io.github.profile_palash.LangPlayer
echo "Built: $work/LangPlayer.flatpak"
