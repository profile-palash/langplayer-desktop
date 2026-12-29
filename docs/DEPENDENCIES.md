# Pinned dependencies and update cadence

LangPlayer's main app is the stable core (issue #96): playback libraries and
build tools update **deliberately, on our schedule**, never by surprise.
Every downloaded build tool or library is pinned to an exact version and
verified by SHA-256 (or an exact git commit) on every run, including cached
copies. There are no `continuous` or "latest" download URLs in CI or
packaging; `tests/check_pinned_dependencies.sh` enforces that in CI.

Last reviewed: 2026-12-28 (issue #99).

## Playback libraries (shipped)

| Platform | libmpv / FFmpeg | Source | Pin |
|---|---|---|---|
| Linux AppImage | mpv v0.40.0 / FFmpeg n7.1.1, built by us, LGPL only (`-Dgpl=false`, `--disable-gpl --disable-nonfree`) | `packaging/linux/build-libmpv-lgpl.sh` | exact commits `e48ac7ce…` (mpv) and `db69d06e…` (FFmpeg); build fails if a tag moves |
| Windows zip/installer/MSIX | mpv v0.42.0 official LGPL build (FFmpeg inside it, libcurl network backend, TLS verify on by default) | `packaging/windows/fetch-libmpv-lgpl.sh` | `libmpv-v0.42.0-x86_64-w64-mingw32-lgpl.zip`, SHA-256 `8e5f7743…`, verified every run; embedded FFmpeg config asserted free of `--enable-gpl`/x264/x265/dvdnav |
| macOS universal dmg | mpv 0.36 / FFmpeg 6 (2023), media-kit universal build — **known stale, kept for now** (see below) | `packaging/macos/fetch-libmpv.sh` | `libmpv-libs_v0.7.3_macos-universal-video-full.tar.gz`, SHA-256 `f570695d…`, plus per-header SHA-256 |
| Linux .deb/.rpm/pacman | the distribution's own Qt/libmpv, by design | `packaging/linux/build-linux-packages.sh` | distro release pinned (`debian:trixie`, `fedora:42`); Arch is rolling on purpose (below) |

### Python for add-ons (downloaded, not shipped)

Official add-ons are Python programs. Python is **not** bundled, so the
app download does not grow for everyone (issue #113, option B): a usable
system Python is used as-is, and only on Windows with no Python installed
(the Microsoft Store stub does not count) does installing or first using
a Python add-on download the official embeddable runtime once, into app
data (`python/<version>/`), where later add-ons reuse it. Pin, in
`src/plugins.cpp`: Python 3.13.17,
`python-3.13.17-embed-amd64.zip` from python.org, SHA-256 `9e35319b…`
verified before anything is extracted; about 11 MB download, standard
library only (PSF licence, `LICENSE.txt` inside the archive). Bump the
version and hash together, from python.org only.

### Windows size note

The official v0.42.0 `libmpv-2.dll` is about 120 MB uncompressed (54 MB
download) against about 8 MB for the old media-kit 0.36 archive: it is a
full-featured static build. The Windows zip/installer grows by roughly that
amount. That is the price of a maintained LGPL build; revisit only if mpv
publishes a smaller LGPL variant or we build our own.

### Why macOS stays on 0.36 for now

No maintained LGPL **universal** (Apple silicon + Intel) libmpv exists to
pin: official mpv macOS release assets are per-architecture `mpv.app`
bundles (no libmpv dylib set), need macOS 15 or newer, and are not an LGPL
libmpv distribution. Homebrew mpv is single-architecture and floating.
Follow-up, in order of preference: (1) build libmpv/FFmpeg LGPL ourselves
for both architectures like the Linux AppImage does, or (2) drop Intel and
pin a per-architecture build — a product decision, not a silent change.
Until then the pinned, hash-verified 0.36 build stays, and its age is
recorded here rather than hidden.

### mpv `ytdl` stays off

Both libmpv instances are created with `ytdl=no`
(`src/mpvitem.cpp`, `src/asr.cpp`): mpv never shells out to a
a downloader found on the system. A past mpv advisory around the
`ytdl_hook` therefore does not affect LangPlayer, and video-source add-ons
resolve streams themselves. `tests/check_pinned_dependencies.sh` fails CI
if either `ytdl=no` disappears.

## Build tools and CI

| Thing | Pin |
|---|---|
| Qt | 6.12.1 everywhere it is downloaded (`install-qt-action`, itself SHA-pinned) |
| linuxdeploy | `1-alpha-20251107-1`, SHA-256 `c20cd71e…`, verified every run incl. cache |
| linuxdeploy-plugin-qt | `1-alpha-20250213-1`, SHA-256 `15106be8…`, verified every run incl. cache |
| GitHub Actions | every `uses:` pinned to a full 40-character commit SHA (version in a comment); Dependabot proposes bumps monthly |
| Runners | `ubuntu-24.04`, `macos-15`, `windows-2025` — never `*-latest` |
| clang-format | `23.1.8` (pip) |
| Pillow (MSIX tiles) | `13.0.0` (pip) |
| Inno Setup | Chocolatey `innosetup --version=6.7.1` (6.x: `deploy.sh` looks in the Inno Setup 6 folder) |
| Arch PKGBUILD source | real `sha256sums` for the tagged tarball, updated each release, never `SKIP` |

## Deliberate exceptions (bounded, not floating downloads)

- **Distribution packages** (apt, dnf, pacman, MSYS2 pacboy, Homebrew
  build tools like ninja): these come from the pinned runner image or
  pinned distro container and are not version-pinnable in any durable way
  (old package versions disappear from the repos). They are build-time
  only except the native Linux packages, where matching the distribution
  is the point. MSYS2's mpv package is GPL and is **not** installed in any
  CI, release, or MSIX job any more.
- **`archlinux:latest` container**: the pacman package must build against
  current Arch libraries, so this one image intentionally rolls. Pinning
  it would produce a package for an Arch that no longer exists.
- **Release publishing** uses `--latest` / `releases/latest` to mark and
  read the newest published release for the homepage. That is release
  metadata, not a downloaded dependency.

## Update cadence

- **Playback libraries (mpv/FFmpeg/libass/…):** review at each LangPlayer
  release and on security advisories; update one platform at a time, then
  verify the *packaged* artifact (launch, local file, HTTPS stream,
  subtitle/audio switching, Backup enabled) before it ships.
- **Qt:** on our schedule, with a full packaged-artifact check; never
  auto-bumped.
- **linuxdeploy / plugin-qt, Actions, Inno Setup, pip tools:** when a new
  exact release is needed or Dependabot proposes an Action bump; update
  version + SHA-256 together in the same commit as this table.
- **OpenSSL/zlib/ICU** (bundled transitively): urgent only on security
  fixes, otherwise they move with the playback/Qt update above.
- Any pin change must keep `tests/check_pinned_dependencies.sh` green and
  update this file in the same pull request.
