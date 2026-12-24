#!/usr/bin/env bash
# Windows LGPL libmpv: use media-kit libmpv-win32-video-build 2023-09-24
# (mpv 0.36, FFmpeg n6.0, LGPL, no GPL features) instead of MSYS2 GPL mpv.
# Verify archive SHA-256 against the release before use; set MPV_ROOT to it,
# copy libmpv-2.dll only (no x264/x265 DLLs), then check-lgpl-bundle.sh.
set -euo pipefail
echo "Fetch mpv-dev-x86_64-20230924-git-652a1dd.7z from media-kit/libmpv-win32-video-build release 2023-09-24, verify SHA-256, set MPV_ROOT."
