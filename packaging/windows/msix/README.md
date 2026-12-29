# Microsoft Store (MSIX) packaging

LangPlayer ships to the Microsoft Store as a Desktop Bridge MSIX: the same
portable folder `packaging/windows/deploy.sh` builds (`langplayer.exe`,
`qt.conf`, Qt and libmpv DLLs), wrapped with `AppxManifest.xml` and tile
assets. Nothing in the app changes; it runs full-trust
(`runFullTrust` restricted capability), like the zip and the installer.

## What is here

- `AppxManifest.xml` — manifest template. The three
  `__PARTNER_CENTER_…__` placeholders are replaced at packaging time with the
  exact identity Partner Center assigns (see below). Version is four-part
  with a trailing `0` (`0.1.13.0`); the Store reserves the fourth part.
- `generate-assets.py` — makes every tile/logo PNG in `assets/` from
  `resources/langplayer.png` (needs Pillow). Run it once and commit the
  PNGs, or let the packaging scripts run it.
- `build-msix.ps1` — Windows/CI: portable folder → layout → unsigned
  `.msix` via `makeappx` from the Windows SDK. Optional `-SignCert` signs
  for sideload testing only.
- `build-msix.sh` — same layout assembly on Linux/macOS/MSYS2; packs too if
  `makeappx` happens to be on PATH.

## Before the first package: reserve the name

1. Open a developer account at <https://storedeveloper.microsoft.com>
   (individual accounts are free; identity check with a government ID and a
   selfie).
2. In Partner Center: **Apps and games → New product → MSIX or PWA app**,
   check `LangPlayer`, **Reserve product name**.
3. Open the app → **Product management → Product identity** and copy:
   `Package/Identity/Name`, `Package/Identity/Publisher` (`CN=…`), and
   `Package/Properties/PublisherDisplayName`. These three values must match
   the package exactly or the upload is rejected.

## Build the package

```powershell
# After packaging/windows/deploy.sh has made build-windows\LangPlayer
.\packaging\windows\msix\build-msix.ps1 `
  -DistDir build-windows\LangPlayer `
  -IdentityName "<Package/Identity/Name>" `
  -Publisher "<Package/Identity/Publisher>" `
  -PublisherDisplayName "<Package/Properties/PublisherDisplayName>"
# -> build-windows\LangPlayer_0.1.13.0_x64.msix
```

**Upload the `.msix` unsigned.** Microsoft re-signs Store packages; you do
not need a code-signing certificate, and signing it yourself makes Partner
Center reject it. Only sign (with a certificate whose subject equals the
publisher) to sideload-test on your own machine, or register the layout
directly with Developer Mode on:
`Add-AppxPackage -Register build-windows\msix-layout\AppxManifest.xml`.

In Partner Center, explain the restricted capability under **Submission
options**: LangPlayer is a desktop program that opens video and subtitle
files the user picks anywhere on disk and keeps settings/saved words in the
user profile, so it cannot run in an app container.

## Updates

Bump the version in `CMakeLists.txt` as usual, pass the matching four-part
version (`-Version 0.1.13.0`), build a new package, and start a new
submission. The Store delivers the update; the zip/installer channels are
unaffected.

## Licences in the bundle

The MSIX contains the same DLLs as the portable zip: Qt from MSYS2 plus the
pinned LGPL `libmpv-2.dll` from media-kit (fetched by
`packaging/windows/fetch-libmpv-lgpl.sh`), never the MSYS2 GPL
libmpv/FFmpeg. `packaging/check-lgpl-bundle.sh` runs during packaging and
fails if x264/x265/dvdnav or MSYS2 FFmpeg DLLs are present. See the licence
section in `docs/PACKAGING.md`.
