# Packaging

Each platform has a script in `packaging/` that turns a build into something people can download
and run without installing Qt or mpv. The [release workflow](../.github/workflows/release.yml)
runs all of them when a version tag is pushed.

- [Making a release](#making-a-release)
- [Linux: AppImage](#linux-appimage)
- [Linux: Arch package](#linux-arch-package)
- [Linux: other distributions](#linux-other-distributions)
- [Windows](#windows)
- [Windows: Microsoft Store (MSIX)](#windows-microsoft-store-msix)
- [macOS](#macos)
- [Licences of bundled libraries](#licences-of-bundled-libraries)
- [Pinned dependency versions and update cadence](DEPENDENCIES.md)

## Making a release

1. Update the version everywhere it is written down: `CMakeLists.txt`
   (`project(langplayer VERSION x.y.z …)`), `packaging/windows/langplayer.rc`
   (`FILEVERSION`/`PRODUCTVERSION` and the two version strings),
   `packaging/windows/langplayer.iss` (the example in its header comment),
   `packaging/arch/PKGBUILD` (`pkgver` and the `sha256sums` of the new
   tag's source archive — never `SKIP`), the `<releases>` list and screenshot
   tag in `packaging/linux/io.github.profile_palash.LangPlayer.metainfo.xml`,
   and the MSIX four-part version `x.y.z.0` in
   `packaging/windows/msix/AppxManifest.xml`, `build-msix.ps1`,
   `build-msix.sh` and `packaging/windows/msix/README.md`. The MSIX version
   substitution is anchored to the Identity `Version` attribute and the
   scripts fail if `MinVersion` changes — never let a version edit rewrite
   `MinVersion="10.0.17763.0"`.
2. Move the **Unreleased** section of `CHANGELOG.md` under the new version
   and date, and check every claim in it against the built app.
3. Commit, then tag and push:

   ```sh
   git tag -a v0.2.0 -m "LangPlayer 0.2.0"
   git push origin main v0.2.0
   ```

4. The **Release** workflow builds the AppImage, the .deb, .rpm and pacman packages
   (each smoke-installed in its own distribution container), a universal macOS disk image
   (Apple silicon and Intel) and the Windows zip plus installer, and attaches them to a
   **draft** release. The Microsoft Store MSIX is built separately by the **MSIX** workflow
   and uploaded to Partner Center by hand. Check the files, edit the notes, and publish it.
   Before publishing, run a downloaded package and check the features the notes claim —
   including Google Drive backup buttons, which need the release secret (below).

## Linux: AppImage

```sh
bash packaging/linux/appimage.sh
# or, with a Qt from the online installer or aqtinstall:
QMAKE=$HOME/Qt/6.12.1/gcc_64/bin/qmake bash packaging/linux/appimage.sh
```

The script downloads [linuxdeploy](https://github.com/linuxdeploy/linuxdeploy) and its Qt plugin
into `build-appimage/tools/`, builds LangPlayer, installs it into an AppDir, and bundles Qt, the QML
modules, libmpv and their dependencies. Output: `build-appimage/LangPlayer-<version>-x86_64.AppImage`.

An AppImage runs on distributions with the same or a newer glibc than the one it was built on. The
release workflow builds on Ubuntu 24.04. Build on an older system with a newer Qt and libmpv for
wider reach.

The AppImage bundles only Qt's X11 platform plugin; on Wayland desktops it runs through XWayland.

## Linux: Arch package

```sh
cd packaging/arch
makepkg -si
```

The PKGBUILD builds the tagged release from GitHub, verifies it against the pinned
`sha256sums`, and runs the tests in `check()`. For an AUR package, copy it and generate
`.SRCINFO` (`makepkg --printsrcinfo > .SRCINFO`).

## Linux: other distributions

`cmake --install` puts everything a distribution package needs in place:

```text
/usr/bin/langplayer
/usr/share/applications/langplayer.desktop
/usr/share/metainfo/io.github.profile_palash.LangPlayer.metainfo.xml
/usr/share/icons/hicolor/scalable/apps/langplayer.svg
/usr/share/licenses/langplayer/LICENSE
/usr/share/licenses/langplayer/THIRD-PARTY-NOTICES.txt
/usr/share/licenses/langplayer/EULA.md
```

Runtime dependencies: Qt 6 Base, Qt 6 Declarative (the QtQuick, Controls, Layouts, Shapes and
Dialogs QML modules), Qt 6 Speech, Qt 6 Multimedia, libmpv, zlib. Recommend the Qt Wayland plugin.

## Linux: .deb, .rpm and pacman packages

Build on the distribution the package is for, so it links that distribution's
Qt 6 and libmpv:

```sh
bash packaging/linux/build-linux-packages.sh deb     # Debian/Ubuntu -> dist/*.deb
bash packaging/linux/build-linux-packages.sh rpm     # Fedora        -> dist/*.rpm
bash packaging/linux/build-linux-packages.sh pacman  # Arch          -> dist/*.pkg.tar.zst
```

Each package installs `/usr/bin/langplayer`, the desktop file, icon, metainfo
and licence, and declares its Qt 6 / libmpv dependencies. The .deb names
every Qt library and QML module it needs with a `>= 6.8` version, so apt
refuses it on a system whose Qt is too old instead of installing an app
that cannot start: Debian 13 is new enough, Ubuntu 24.04 (Qt 6.4) is not —
Ubuntu 24.04 users take the AppImage instead. The release workflow builds
all three and checks the package contents before publishing.

Release builds compile in the Google client secret from the
`LANGPLAYER_GOOGLE_CLIENT_SECRET` GitHub Actions secret: every packaging
script passes `-DLANGPLAYER_REQUIRE_GOOGLE_CLIENT_SECRET=ON`, so a build
without the secret fails instead of shipping with Drive backup disabled.
The secret value itself never appears in the repository or workflow files.
Every packaging script also passes `-DLANGPLAYER_PRODUCTION_BUILD=ON`:
the build fails unless the Pro licence/plugin public keys pinned in
`CMakeLists.txt` are present and not sandbox/test keys, and the shipped
binary ignores key/server environment overrides (docs/PRO.md). Until the
key ceremony is done, packaging therefore fails on purpose.
Closed-source builds must use LGPL libmpv/FFmpeg (no x264/x265);
packaging/check-lgpl-bundle.sh enforces this and requires
THIRD-PARTY-NOTICES.txt in every bundle. Note the Linux AppImage and the
native .deb/.rpm/pacman packages still link the distribution's libmpv/FFmpeg:
check their licences before treating those builds as closed-source.

## Windows

From an MSYS2 UCRT64 shell (see [Building](BUILDING.md#windows)):

```sh
bash packaging/windows/deploy.sh
```

It builds a release, runs `windeployqt6` to copy Qt and the QML modules next to `langplayer.exe`,
fetches the pinned LGPL libmpv from
the official mpv LGPL build
(mpv 0.42, `-Dgpl=false`; checksum-verified by
`packaging/windows/fetch-libmpv-lgpl.sh`) instead of the MSYS2 mpv package, whose
libmpv/FFmpeg are GPL with x264/x265. The single self-contained `libmpv-2.dll` is copied
next to the exe first, then every other DLL the program needs (MinGW runtime, ICU, …) is
copied from the MSYS2 prefix by following `ldd`; `packaging/check-lgpl-bundle.sh` fails
the build if x264/x265/dvdnav or MSYS2 FFmpeg DLLs are present. If [Inno Setup](https://jrsoftware.org/isinfo.php) 6 is
installed, it also compiles `packaging/windows/langplayer.iss` into a one-click installer. Output:

```text
build-windows/LangPlayer/                                    # the portable folder
build-windows/LangPlayer-<version>-windows-x64.zip
build-windows/LangPlayer-<version>-windows-x64-setup.exe     # when iscc is available
```

The installer copies LangPlayer under Program Files (or the user’s chosen folder), adds a Start
Menu shortcut, optional desktop icon, and an uninstaller. It runs without admin rights by default
(`PrivilegesRequired=lowest`); Windows prompts to elevate only if the user picks a protected
folder.

Test the folder or the installed app on a Windows computer that has never had MSYS2 installed; a
missing DLL shows up as an error dialog naming it.

Code signing (with `signtool`) stops SmartScreen from warning about an unknown publisher.

## Windows: Microsoft Store (MSIX)

The Store package is the portable folder above, wrapped as a Desktop Bridge
MSIX (full-trust, `langplayer.exe` as the entry point). Reserve the app name
in Partner Center first, then copy the three identity values from
**Product management → Product identity** — the package must match them
exactly:

```powershell
bash packaging/windows/deploy.sh   # in MSYS2, makes build-windows/LangPlayer
.\packaging\windows\msix\build-msix.ps1 `
  -DistDir build-windows\LangPlayer `
  -IdentityName "<Package/Identity/Name>" `
  -Publisher "<Package/Identity/Publisher>" `
  -PublisherDisplayName "<Package/Properties/PublisherDisplayName>"
```

Output: `build-windows/LangPlayer-<version>.0_x64.msix` (four-part version,
trailing `0` — the Store reserves the fourth part). Upload it to Partner
Center **unsigned**; Microsoft signs Store packages, so no code-signing
certificate is needed. Tile assets in `packaging/windows/msix/assets/` are
generated from `resources/langplayer.png` by
`packaging/windows/msix/generate-assets.py`. Details, sideload testing and
the `runFullTrust` explanation for the submission form:
[packaging/windows/msix/README.md](../packaging/windows/msix/README.md).

## macOS

The script makes `packaging/macos/langplayer.icns` from the PNG icon if it isn't there yet, builds
`LangPlayer.app`, runs `macdeployqt` to copy Qt, the QML modules, libmpv and their dependencies into
the bundle, signs it ad hoc, and wraps it in a disk image in `build-macos/`.

**Universal (Apple silicon and Intel), as releases are built.** This needs the official Qt (from the
[Qt online installer](https://www.qt.io/download-qt-installer-oss) or
[aqtinstall](https://github.com/miurahr/aqtinstall)), whose libraries contain both architectures, and
a universal libmpv. `fetch-libmpv.sh` downloads a pinned, checksummed LGPL build from
[libmpv-darwin-build](https://github.com/media-kit/libmpv-darwin-build) (mpv 0.36, FFmpeg 6,
VideoToolbox hardware decoding) with mpv's API headers:

```sh
brew install cmake ninja
bash packaging/macos/fetch-libmpv.sh
QT_ROOT_DIR=~/Qt/6.12.1/macos MPV_ROOT=build-macos/libmpv ARCHS="arm64;x86_64" bash packaging/macos/deploy.sh
```

Output: `build-macos/LangPlayer-<version>-macos-universal.dmg`, for macOS 14.4 and newer (Qt 6.12 requires it).

**With Homebrew, for your own Mac.** Simpler, but Homebrew builds only for the Mac it runs on (and
no longer ships Intel packages), so the app runs only on Macs with the same CPU and the same or a
newer macOS:

```sh
brew install qt mpv cmake ninja pkg-config
bash packaging/macos/deploy.sh
```

Output: `build-macos/LangPlayer-<version>-macos-<arm64|x86_64>.dmg`. With Homebrew's full `qt`
package, `macdeployqt` may print "Cannot resolve rpath" for modules LangPlayer doesn't use
(Qt 3D, PDF, Virtual Keyboard, State Machine); they are harmless. The release build uses the
official Qt and hides SQL plugins so those ERROR lines do not appear.

**Signing and notarising.** Without them, macOS says the app "can't be checked for malicious
software" and people have to right-click → **Open** the first time. With an Apple Developer ID:

```sh
codesign --force --deep --options runtime --timestamp \
  --sign "Developer ID Application: Your Name (TEAMID)" build-macos/LangPlayer.app
hdiutil create -volname LangPlayer -srcfolder build-macos/LangPlayer.app -ov -format UDZO LangPlayer.dmg
xcrun notarytool submit LangPlayer.dmg --apple-id you@example.com --team-id TEAMID --wait
xcrun stapler staple LangPlayer.dmg
```

## Licences of bundled libraries

Versions already released under GPL-3.0-or-later stay under that licence; the
bundled `EULA.md` covers future closed-source versions, and
`THIRD-PARTY-NOTICES.txt` ships in every package. The packages bundle:

- **Qt** (LGPL-3.0): dynamically linked, so it can be replaced.
- **libmpv/FFmpeg**: LGPL builds (mpv `-Dgpl=false`, FFmpeg without
  `--enable-gpl`/`--enable-nonfree`, no x264/x265) in the Windows, MSIX and
  universal macOS packages, enforced by `packaging/check-lgpl-bundle.sh`.
  The Linux AppImage and native packages link the distribution's
  libmpv/FFmpeg, which may be GPL builds — a blocker to check before
  closing the source of those builds.
- **libass** (ISC), **zlib** (zlib licence), **SQLite** (public domain) and
  the other libraries mpv uses, under their permissive or LGPL licences.

When you publish binaries, offer the corresponding source for the LGPL
libraries: link to the tagged source on GitHub and to the upstream
projects' sources in the release notes.
