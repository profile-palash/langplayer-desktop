#!/usr/bin/env bash
# Downloads the pinned official Python embeddable package for Windows:
#
#   packaging/windows/fetch-python-embed.sh [dir]  # default: build-windows/python
#
# Every official add-on is a Python entry point, and a normal Windows PC
# has no Python, so add-ons failed with "needs python installed" (issue
# #113). The add-on cannot download Python itself -- it needs Python just
# to start -- so LangPlayer ships the official python.org embeddable
# runtime (PSF licence, LICENSE.txt inside) in python/ beside
# langplayer.exe; deploy.sh copies it into the portable zip, installer
# and MSIX bundle, and the plugin runner prefers it over system Python.
# Stdlib-only add-ons run as-is; the offline-translation add-on inserts
# its own engine path into sys.path, so the embeddable runtime's
# no-pip/no-site-packages limits do not affect it.
#
# The archive is downloaded and SHA-256-verified on every run; an
# existing copy is never trusted as-is.
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
dest="${1:-$root/build-windows/python}"

version="3.13.17"
archive="python-$version-embed-amd64.zip"
archive_sha256=9e35319bffedab8b36ad44d8f377cb4f1733bcec257a0b6d04d94f01486ddb38
url="https://www.python.org/ftp/python/$version/$archive"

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

for required in python.exe python313.dll python313.zip LICENSE.txt; do
  if [ ! -f "$dest/$required" ]; then
    echo "Python embeddable archive is missing $required" >&2
    exit 1
  fi
done

echo "Python $version embeddable in $dest"
