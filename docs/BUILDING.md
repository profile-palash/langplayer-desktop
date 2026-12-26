# Building from source

LangPlayer needs:

| | Version |
|---|---|
| C++ compiler | C++20: GCC 11+, Clang 14+, Apple Clang 15+, MinGW-w64 GCC 12+ |
| CMake | 3.21+ |
| Qt | 6.5+ to build (releases use 6.12.1; macOS 14.4+ comes from Qt 6.12) with Qt Quick, Qt Quick Controls, Qt Quick Shapes, Qt Quick Dialogs, Qt Network, Qt OpenGL, Qt Sql, Qt TextToSpeech, Qt Multimedia (and Qt Test for the tests) |
| libmpv | client API 2.0+ (mpv 0.35 or newer) |
| zlib | any |

Ninja is optional but makes builds faster.

- [Linux](#linux)
- [Windows](#windows)
- [macOS](#macos)
- [Build options](#build-options)
- [Running the tests](#running-the-tests)
- [Working on the code](#working-on-the-code)

## Linux

Install the dependencies:

```sh
# Arch Linux, Manjaro, EndeavourOS
sudo pacman -S --needed base-devel cmake ninja qt6-base qt6-declarative qt6-speech qt6-multimedia mpv zlib

# Fedora 40+
sudo dnf install gcc-c++ cmake ninja-build qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtspeech-devel qt6-qtmultimedia-devel mpv-libs-devel zlib-devel

# openSUSE Tumbleweed
sudo zypper install gcc-c++ cmake ninja qt6-base-devel qt6-declarative-devel mpv-devel zlib-devel

# Debian 13 (trixie), Ubuntu 24.10+
sudo apt install g++ cmake ninja-build qt6-base-dev qt6-declarative-dev qml6-module-qtquick-controls \
  qml6-module-qtquick-shapes qml6-module-qtquick-dialogs qml6-module-qtquick-layouts \
  qml6-module-qtquick-templates qml6-module-qtqml-workerscript libmpv-dev zlib1g-dev
```

Ubuntu 24.04 ships Qt 6.4, which is too old. Install a newer Qt with the
[Qt online installer](https://www.qt.io/download-qt-installer-oss) or
[aqtinstall](https://github.com/miurahr/aqtinstall), and pass its path with
`-DCMAKE_PREFIX_PATH=$HOME/Qt/6.12.1/gcc_64`.

Build and run:

```sh
git clone https://github.com/profile-palash/langplayer-desktop.git
cd langplayer-desktop
bin/build
build/langplayer
```

`bin/build` is a thin wrapper around `cmake -S . -B build && cmake --build build`; extra arguments
go to the configure step (`bin/build -DCMAKE_BUILD_TYPE=Debug`).

Install system-wide, with a menu entry and icon:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
sudo cmake --install build
```

On Wayland, install `qt6-wayland` (Arch) / `qt6-wayland` (Fedora) / `qt6-wayland` (Debian) so
LangPlayer opens as a native Wayland window.

## Windows

LangPlayer builds with [MSYS2](https://www.msys2.org), which provides Qt, mpv and a compiler as
packages.

1. Install MSYS2 and open the **MSYS2 UCRT64** shell from the Start menu.
2. Install the dependencies:

   ```sh
   pacman -Syu
   pacman -S --needed git zip mingw-w64-ucrt-x86_64-{toolchain,cmake,ninja,qt6-base,qt6-declarative,qt6-speech,qt6-tools,mpv,zlib}
   ```

3. Build:

   ```sh
   git clone https://github.com/profile-palash/langplayer-desktop.git
   cd langplayer-desktop
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
   cmake --build build
   ./build/langplayer.exe
   ```

   It runs from the UCRT64 shell, which has the DLLs on its `PATH`. To get a folder that runs on any
   Windows computer, see [Packaging](PACKAGING.md#windows).

Visual Studio (MSVC) works too if you have Qt for MSVC and a libmpv development package
(`libmpv-2.dll`, `mpv.lib` and the `mpv/` headers, for example from
[shinchiro's builds](https://github.com/shinchiro/mpv-winbuild-cmake/releases)). Point CMake at them:

```bat
cmake -S . -B build -DCMAKE_PREFIX_PATH=C:\Qt\6.12.1\msvc2022_64 -DMPV_ROOT=C:\libmpv
```

`MPV_ROOT` is searched for `include/mpv/client.h` and `mpv.lib` / `libmpv.dll.a`.

## macOS

With [Homebrew](https://brew.sh):

```sh
brew install qt mpv cmake ninja pkg-config
git clone https://github.com/profile-palash/langplayer-desktop.git
cd langplayer-desktop
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build build
open build/LangPlayer.app
```

To get a self-contained `.app` and `.dmg`, see [Packaging](PACKAGING.md#macos).

## Build options

| Option | Default | |
|---|---|---|
| `CMAKE_BUILD_TYPE` | `Release` with `bin/build` | `Debug`, `RelWithDebInfo`, `Release` |
| `LANGPLAYER_BUILD_TESTS` | `ON` | Build the test programs (needs Qt Test) |
| `MPV_ROOT` | — | Where to look for libmpv when pkg-config can't find it |
| `CMAKE_PREFIX_PATH` | — | Where to look for Qt |

## Running the tests

```sh
bin/test                 # builds, then runs every test offscreen
bin/test -R mkvtap -V    # one test, with its output
```

| Test | Covers |
|---|---|
| `subtitles` | SRT, WebVTT and ASS parsing, text cleaning, encodings, word splitting, cue lookup |
| `mkvtap` | The Matroska subtitle demuxer: chunked and out-of-order input, compression, the Cues scanner, the cluster walk, corrupt data |
| `httpsource` | HTTP streaming against a local server: seeking, backpressure, dropped connections, servers without Range support, cancellation |
| `session` | Active subtitle, delay, previous / repeat / next, track selection, Auto repeat, use-as-translation, history on failed opens |
| `dictionarypacks` | Offline pack install/lookup, data-only rejection, offline-only lookups |
| `updatechecker` | Latest-release parsing and version comparison |
| `ui` | Loads every QML file with no warnings, drives the keyboard shortcuts, layouts and dialogs |
| `words` | Saved-word database, context window, dictionary source, strict Saved filter, deleting words, backup schedule, archive round-trip |

The tests need no network, no display and no video files: Matroska test files are generated in
memory by `tests/mkvbuilder.h`.

## Working on the code

- Read [ARCHITECTURE.md](ARCHITECTURE.md) first.
- `cmake --build build --target all_qmllint` checks the QML.
- CI checks formatting with pinned clang-format 23.1.8:
  `clang-format --dry-run --Werror src/*.cpp src/*.h tests/*.cpp tests/*.h`.
- `LANGPLAYER_MPV_LOG=1 build/langplayer` prints mpv's log.
- `QT_QPA_PLATFORM=offscreen LANGPLAYER_SCREENSHOT=out.png build/langplayer video.mkv` saves a
  screenshot without opening a window. See [CONTRIBUTING.md](../CONTRIBUTING.md#screenshots).
