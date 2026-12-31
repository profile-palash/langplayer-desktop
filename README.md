<p align="center">
  <img src="resources/langplayer.svg" width="96" alt="LangPlayer icon">
</p>

<h1 align="center">LangPlayer</h1>

<p align="center">
  A desktop video player for learning languages from films and series.<br>
  Built on <a href="https://mpv.io">mpv</a> and Qt Quick. Linux, Windows and macOS.
</p>

<p align="center">
  <a href="https://github.com/profile-palash/langplayer-desktop/actions/workflows/ci.yml"><img src="https://github.com/profile-palash/langplayer-desktop/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0--or--later-blue" alt="License: GPL-3.0-or-later"></a>
</p>

![Study layout: the video, the current subtitle with its translation, and the full transcript](docs/images/study.png)

## What it does

- **Every word is clickable.** Click a word in a subtitle for its translation and dictionary
  definitions, without leaving the video.
- **Move by sentence, not by seconds.** <kbd>A</kbd> goes to the previous subtitle, <kbd>S</kbd>
  repeats the current one, <kbd>D</kbd> goes to the next. <kbd>Q</kbd> turns on Auto repeat: each line plays
  3, 5, 10 or 20 times (or keeps repeating), then the video continues.
- **The whole transcript, right away.** Subtitles embedded in MKV files appear as a scrolling
  transcript next to the video, all of them, as soon as the file opens. This works for files on
  your disk and for files streamed over HTTP from a home server.
- **Translation line by line.** Press <kbd>T</kbd> to show each line in your language, with a
  translation add-on installed from Settings → Add-ons (online or offline). Or pick another subtitle track in the translation menu (the translate icon) and read that instead — LangPlayer remembers it for each video.
- **Your subtitle files too.** Drop an `.srt`, `.vtt` or `.ass` file on the window. Fix subtitles
  that are early or late with <kbd>Z</kbd> and <kbd>X</kbd>.
- **A real player underneath.** mpv plays almost any format, with hardware decoding, and the
  keyboard works like mpv's: <kbd>Space</kbd>, arrows, <kbd>[</kbd> <kbd>]</kbd> for speed,
  <kbd>,</kbd> <kbd>.</kbd> for frame steps, <kbd>F</kbd> for fullscreen.
- **Save words and practise.** Clicked words can be saved, then practised in Practice: Match
  Word List and Stats, plus a tab for each installed game add-on (Match Game, Context
  Recall and games other people make — Settings → Add-ons → Games), filtered by when you
  saved them (Today, Week, Month, All).
- **Works offline if you want.** Download dictionary packs in Settings → Add-ons, then turn on
  **Use offline dictionary only** so word lookups never ask an online service.
- **Hear every word.** Choose who speaks a word in Settings → Dictionary →
  Pronunciation: the built-in computer voice, or the Piper voice add-on
  (Settings → Add-ons under **AI**) with language voices you download one
  by one in Settings → Installed plugins.
- **Themes, if you want them.** Install a theme add-on (Settings → Add-ons → Themes,
  for example Tokyo Night or Catppuccin) and pick it in Settings → Look. A theme changes
  colours and font only — buttons, icons and layout stay the same, and a theme cannot
  run code. Default brings back the built-in look.
- **Separate subtitle and translation menus.** Clean icon buttons on the controls open
  separate menus, each with a search box for long language lists.
- **Touchpad gestures.** Tap the video to pause or resume, two-finger tap to
  repeat the subtitle, swipe left for the next subtitle or right for the previous, scroll for
  volume and seeking, pinch or double tap for fullscreen. On by default;
  Settings → Video turns them off. With the mouse, drag left for
  the next subtitle or right for the previous; click pauses or resumes and double click
  toggles fullscreen.
- **Three layouts.** *Clean* (video and subtitle), *Study* (plus the transcript) and *Cinema* (the
  video edge to edge, subtitles on the picture). <kbd>L</kbd> switches between them.

| Click a word | Cinema layout |
|---|---|
| ![Dictionary popup for the word "pescador"](docs/images/dictionary.png) | ![Cinema layout with subtitle and translation over the video](docs/images/cinema.png) |

## Install

Download the latest build from the [releases page](https://github.com/profile-palash/langplayer-desktop/releases):

| System | File | Notes |
|---|---|---|
| Windows 10 and 11 (64-bit) | `LangPlayer-<version>-windows-x64-setup.exe` | Run the installer; Start Menu shortcut is created. Portable zip also available. |
| macOS 14.4 or newer | `LangPlayer-<version>-macos-universal.dmg` (Apple silicon and Intel) | Not notarised yet: right-click the app and choose **Open** the first time. |
| Linux | `LangPlayer-<version>-x86_64.AppImage` | `chmod +x` it and run it. |
| Debian 13 | `langplayer_<version>_amd64.deb` | Install with your software centre or `sudo apt install ./langplayer_*.deb`. The .deb needs Qt 6.8 or newer, which Debian 13 has. |
| Ubuntu 24.04 | `LangPlayer-<version>-x86_64.AppImage` | Use the AppImage, not the .deb: Ubuntu 24.04's Qt is too old for the .deb, so it will not install there. `chmod +x` the AppImage and run it. |
| Fedora | `langplayer-<version>-1.x86_64.rpm` | `sudo dnf install ./langplayer-*.rpm`. |
| Arch Linux | [`packaging/arch/PKGBUILD`](packaging/arch/PKGBUILD) | `makepkg -si` in that folder. |

Or [build it yourself](docs/BUILDING.md): it takes a C++ compiler, CMake, Qt 6.5+ (releases
use Qt 6.12) and libmpv.

## Quick start

1. Open a video: drag it onto the window, press <kbd>Ctrl</kbd>+<kbd>O</kbd>, or paste a link
   (`http://…/movie.mkv`) on the home screen.
2. Pick the language you are learning (**I am learning**) and your own (**My language**)
   in Settings. Use **Search settings** there to find any setting quickly.
3. Press <kbd>J</kbd> until the subtitles in the language you are learning show up.
4. Click any word you don't know. Press <kbd>T</kbd> for the translation of the whole line, or
   choose another subtitle track in the translation menu (the translate icon) instead.
   Both the subtitle and translation menus have a search box for long language lists.

Press <kbd>?</kbd> in the app for every shortcut. The [user guide](docs/USER_GUIDE.md) explains
everything else.

## Documentation

| | |
|---|---|
| [User guide](docs/USER_GUIDE.md) | Layouts, shortcuts, subtitles, translation, settings |
| [Troubleshooting](docs/TROUBLESHOOTING.md) | Black video, missing subtitles, streaming problems |
| [Building from source](docs/BUILDING.md) | Linux, Windows (MSYS2) and macOS (Homebrew) |
| [Packaging](docs/PACKAGING.md) | AppImage, .deb/.rpm/pacman, Windows zip, installer and Store MSIX, macOS app and dmg, releases |
| [Plugins](docs/PLUGINS.md) | Building source plugins, voice, theme and other add-ons, dictionary packs and the speech add-on |
| [Architecture](docs/ARCHITECTURE.md) | How the pieces fit: rendering, the stream tap, the transcript scanner |
| [Contributing](CONTRIBUTING.md) | Setting up, code style, tests, screenshots |

## Privacy

The core app is free; add-ons need **LangPlayer Pro** ($3/month or $24/year, four
months free on yearly, no free trial). A Google account is required for Free and
Pro — Google sign-in only, internet needed the first time — and the account
service saves your Google name and email only. Pro works on up to 3 computers
and offline for up to 30 days; if Pro ends, add-ons pause and your saved words,
history and settings stay on your computer. There are no analytics or telemetry,
and your videos, subtitles and saved words are not sent to the account service.
LangPlayer talks to the internet to sign in and check Pro, to play a link, to
translate with an online translation add-on you installed (the text of the
subtitle line goes to that add-on's service), to look up a word (the word goes
to Wiktionary or dictionaryapi.dev, unless you turn on **Use offline dictionary
only**), to download add-ons you choose, and to back up with a backup add-on you
installed (Local backup on this computer, or Google backup to your own Google
Drive if you sign in for that). Translations are cached on your computer.
Sign-in tokens and add-on keys are kept in this computer's keychain when one is
available, otherwise in LangPlayer's settings file on this computer only; they
are shown hidden and never included in backups. Pricing and the 7-day refund:
[langplayer.palashh.com.bd/pricing.html](https://langplayer.palashh.com.bd/pricing.html).

Full policy: [Privacy](https://langplayer.palashh.com.bd/privacy.html) · [Terms](https://langplayer.palashh.com.bd/terms.html)

## Credits

LangPlayer stands on [mpv](https://mpv.io) and [Qt](https://www.qt.io). Definitions come from
[Wiktionary](https://www.wiktionary.org) (CC BY-SA) and the
[Free Dictionary API](https://dictionaryapi.dev). Icons are [Material Symbols](https://fonts.google.com/icons)
(Apache 2.0).

## License

LangPlayer is free software under the [GNU General Public License v3.0 or later](LICENSE).

