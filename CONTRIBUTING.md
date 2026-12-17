# Contributing to LangPlayer

Thanks for helping. Bug reports, translations of the interface, packaging for more systems, and code
are all welcome.

- [Reporting bugs and asking for features](#reporting-bugs-and-asking-for-features)
- [Setting up](#setting-up)
- [Making a change](#making-a-change)
- [Code style](#code-style)
- [Tests](#tests)
- [Screenshots](#screenshots)
- [Commit messages and pull requests](#commit-messages-and-pull-requests)

## Reporting bugs and asking for features

Use the [issue forms](https://github.com/profile-palash/langplayer-desktop/issues/new/choose). For a
bug, the most useful things are the steps to reproduce it, your system, and the log from
`LANGPLAYER_MPV_LOG=1 langplayer`. If a particular file triggers it, say what kind (container,
subtitle format, how it is served); please don't upload copyrighted videos.

Security problems: see [SECURITY.md](SECURITY.md).

## Setting up

Follow [docs/BUILDING.md](docs/BUILDING.md) for your system, then:

```sh
bin/build   # configure and build into build/
bin/test    # build and run every test offscreen
```

[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) explains how the code is organised. Read it before a
larger change.

## Making a change

- For anything bigger than a bug fix, open an issue first, so we can agree on the approach before
  you spend time on it.
- Keep a pull request to one change. Refactoring and behaviour changes are easier to review apart.
- Add or update tests for what you change (see [Tests](#tests)).
- Update `CHANGELOG.md` under **Unreleased** for anything a user would notice, and
  `docs/USER_GUIDE.md` if it changes how something is used.
- Every new keyboard shortcut goes in three places: `qml/Main.qml`, `qml/ShortcutsOverlay.qml` and
  the table in `docs/USER_GUIDE.md`.

## Code style

**C++**

- C++20, Qt 6 idioms: `QString`, Qt containers in Qt-facing APIs, signals and slots,
  `std::` where Qt has no equivalent.
- `clang-format` with the repository's `.clang-format` (`clang-format -i src/*.cpp src/*.h tests/*.cpp tests/*.h`). CI rejects unformatted code.
- Classes `PascalCase`, functions and variables `camelCase`, members `m_name`, constants `kName`.
- No compiler warnings with `-Wall -Wextra`.
- Comments say *why*, or state a constraint the code can't show. Don't narrate what the next line does.
- Anything that runs off the GUI thread says so in its header comment, and shares state only
  behind a mutex or an atomic.

**QML**

- One component per file in `qml/`, with typed `property` declarations and `required property` in
  delegates.
- Colours, radii and fonts come from `Theme`, settings from `Settings`. No hard-coded colours
  outside `Theme.qml`.
- Controls that aren't text inputs use `focusPolicy: Qt.NoFocus`, so the keyboard shortcuts keep
  working.
- `cmake --build build --target all_qmllint` must stay clean.

**User-facing text** is short and plain, in sentence case: "Load subtitle file…", not "Load Subtitle
File". Wrap every string in `qsTr()` (QML) or `tr()` (C++).

## Tests

Tests are Qt Test programs in `tests/`, one per area, run by CTest:

```sh
bin/test                  # all
bin/test -R session -V    # one, verbose
```

- Parsing and subtitle logic: `tst_subtitles.cpp`.
- Matroska: `tst_mkvtap.cpp`. Build test files with `Mkv::build()` from `tests/mkvbuilder.h`
  instead of adding binary fixtures.
- Streaming: `tst_httpsource.cpp`, against `RangeServer` from `tests/rangeserver.h`, which can
  disable Range support, drop or stall connections.
- Session behaviour: `tst_session.cpp`, using `Session::setCuesForTesting` and `updateTime` to
  drive the clock without mpv.
- Interface: `tst_ui.cpp` loads the real window offscreen, fails on any QML warning, and presses
  keys.

Tests must not need the network, a display or files outside the repository.

## Screenshots

LangPlayer can render itself offscreen and save a PNG, which is how the screenshots in the README
are made and how you can show a UI change in a pull request:

```sh
QT_QPA_PLATFORM=offscreen \
LANGPLAYER_SCREENSHOT=shot.png \
LANGPLAYER_SCREENSHOT_SIZE=1440x900 \
LANGPLAYER_SCREENSHOT_KEYS="D D D T Space" \
LANGPLAYER_SCREENSHOT_DELAY_MS=3000 \
build/langplayer video.mkv
```

| Variable | |
|---|---|
| `LANGPLAYER_SCREENSHOT` | Where to save the PNG. The app quits afterwards. |
| `LANGPLAYER_SCREENSHOT_SIZE` | Window size, default `1280x800` |
| `LANGPLAYER_SCREENSHOT_KEYS` | Shortcuts to press first, separated by spaces (`L`, `Space`, `Ctrl+,`, …) |
| `LANGPLAYER_SCREENSHOT_WORD` | Open the dictionary card for this word |
| `LANGPLAYER_SCREENSHOT_DELAY_MS` | Wait this long after the keys, default 1500 |
| `LANGPLAYER_SCREENSHOT_BACKDROP` | An image drawn where the video goes |

Offscreen rendering has no OpenGL, so the video itself stays black. For the README images, a frame
of the same video is extracted with `ffmpeg -ss 10.6 -i video.mkv -frames:v 1 frame.png` and passed
as `LANGPLAYER_SCREENSHOT_BACKDROP`.

Point `XDG_CONFIG_HOME` and `XDG_DATA_HOME` at a temporary folder to keep screenshot runs out of
your own settings and translation cache.

## Commit messages and pull requests

- Write the subject in the imperative, under about 70 characters: "Resume HTTP streams after a
  dropped connection".
- In the body, say why, when it isn't obvious from the subject.
- CI builds and tests on Linux, macOS and Windows; a pull request needs it green.

By contributing you agree that your contribution is licensed under the
[GPL-3.0-or-later](LICENSE), like the rest of the project.

Please follow the [code of conduct](CODE_OF_CONDUCT.md).
