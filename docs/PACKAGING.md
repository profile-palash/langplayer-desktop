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

## Making a release

1. Update the version in `CMakeLists.txt` (`project(langplayer VERSION x.y.z …)`),
   `packaging/windows/langplayer.rc`, `packaging/arch/PKGBUILD` and the `<releases>` list in
   `packaging/linux/io.github.profile_palash.LangPlayer.metainfo.xml`.
2. Move the **Unreleased** section of `CHANGELOG.md` under the new version.
3. Commit, then tag and push:

   ```sh
   git tag -a v0.2.0 -m "LangPlayer 0.2.0"
   git push origin main v0.2.0
   ```

4. The **Release** workflow builds the AppImage, a universal macOS disk image (Apple silicon
   and Intel) and the Windows zip plus installer, and attaches them to a **draft** release. Check the
   files, edit the notes, and publish it.

## Linux: AppImage

```sh
packaging/linux/appimage.sh
# or, with a Qt from the online installer or aqtinstall:
QMAKE=$HOME/Qt/6.12.1/gcc_64/bin/qmake packaging/linux/appimage.sh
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

The PKGBUILD builds the tagged release from GitHub and runs the tests in `check()`. For an AUR
package, copy it, set `sha256sums` (`updpkgsums`), and generate `.SRCINFO`
(`makepkg --printsrcinfo > .SRCINFO`).

## Linux: other distributions

`cmake --install` puts everything a distribution package needs in place:

```text
/usr/bin/langplayer
/usr/share/applications/langplayer.desktop
/usr/share/metainfo/io.github.profile_palash.LangPlayer.metainfo.xml
/usr/share/icons/hicolor/scalable/apps/langplayer.svg
/usr/share/licenses/langplayer/LICENSE
```

Runtime dependencies: Qt 6 Base, Qt 6 Declarative (the QtQuick, Controls, Layouts, Shapes and
Dialogs QML modules), libmpv, zlib. Recommend the Qt Wayland plugin.

## Linux: .deb, .rpm and pacman packages

Build on the distribution the package is for, so it links that distribution's
Qt 6 and libmpv:

```sh
packaging/linux/build-linux-packages.sh deb     # Debian/Ubuntu -> dist/*.deb
packaging/linux/build-linux-packages.sh rpm     # Fedora        -> dist/*.rpm
packaging/linux/build-linux-packages.sh pacman  # Arch          -> dist/*.pkg.tar.zst
```

Each package installs `/usr/bin/langplayer`, the desktop file, icon, metainfo
and licence, and declares its Qt 6 / libmpv dependencies (the .deb works its
library dependencies out with `dpkg-shlibdeps`). The release workflow builds
all three and checks the package contents before publishing.

The Google client secret lives only on the LangPlayer server, never in the
app binary or release workflows. Closed-source builds must use LGPL
libmpv/FFmpeg (no x264/x265); packaging/check-lgpl-bundle.sh enforces this
and requires THIRD-PARTY-NOTICES.txt in every bundle.

## Windows

From an MSYS2 UCRT64 shell (see [Building](BUILDING.md#windows)):

```sh
packaging/windows/deploy.sh
```

It builds a release, runs `windeployqt6` to copy Qt and the QML modules next to `langplayer.exe`,
fetches the pinned LGPL libmpv from
[media-kit/libmpv-win32-video-build](https://github.com/media-kit/libmpv-win32-video-build)
(mpv 0.36, FFmpeg 6, `-Dgpl=false`, `--disable-gpl --disable-nonfree`; checksum-verified by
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
packaging/windows/deploy.sh   # in MSYS2, makes build-windows/LangPlayer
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
packaging/macos/fetch-libmpv.sh
QT_ROOT_DIR=~/Qt/6.12.1/macos MPV_ROOT=build-macos/libmpv ARCHS="arm64;x86_64" packaging/macos/deploy.sh
```

Output: `build-macos/LangPlayer-<version>-macos-universal.dmg`, for macOS 14.4 and newer (Qt 6.12 requires it).

**With Homebrew, for your own Mac.** Simpler, but Homebrew builds only for the Mac it runs on (and
no longer ships Intel packages), so the app runs only on Macs with the same CPU and the same or a
newer macOS:

```sh
brew install qt mpv cmake ninja pkg-config
packaging/macos/deploy.sh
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

LangPlayer is GPL-3.0-or-later. The packages bundle:

- **Qt** (LGPL-3.0): dynamically linked, so it can be replaced.
- **mpv** (GPL-2.0-or-later in the MSYS2, Ubuntu and Homebrew builds, which enable GPL parts;
  LGPL-2.1-or-later in the universal macOS build) and **FFmpeg**, **libass** and the other
  libraries mpv uses, under GPL or LGPL.
- **zlib** (zlib licence).

All are compatible with distributing LangPlayer under the GPL. When you publish binaries, the GPL
asks you to offer the corresponding source: link to the tagged source on GitHub and to the upstream
projects' sources in the release notes.
