# Changelog

All notable changes are listed here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

### Changed

- Clean and Study show the video as a rounded card sized to the picture, with the cue strip under it.
- The subtitle area under the video has a fixed height; long subtitles shrink to fit instead of
  moving the video.
- The link field on the home screen has the cursor when the app starts.

### Fixed

- Video was drawn upside down.
- Local files sometimes played without a picture, when mpv started the file before the video
  view had been drawn.
- After opening a link from the home screen, keyboard shortcuts typed into the hidden link field.

## [0.1.0] - 2026-12-17

First release: the language-learning features of the LangPlayer web app, as a desktop application
built on mpv and Qt Quick.

### Added

- Playback of everything mpv plays, rendered through mpv's OpenGL API with hardware decoding.
- mpv-style keyboard shortcuts, and <kbd>A</kbd> / <kbd>S</kbd> / <kbd>D</kbd> for previous,
  repeat and next subtitle, <kbd>Q</kbd> to pause after each line.
- Clickable words with translation and Wiktionary definitions.
- Line translation with Google Translate, MyMemory, DeepL, Gemini or an OpenAI-compatible API,
  cached on disk.
- Full transcript of embedded MKV text subtitles as soon as a file opens, locally or over HTTP,
  read from the bytes mpv plays and the file's Cues index.
- Subtitles from other containers collected as they play; image subtitles drawn by mpv.
- External `.srt`, `.vtt`, `.ass` and `.ssa` files; subtitle delay with <kbd>Z</kbd> / <kbd>X</kbd>.
- Clean, Study and Cinema layouts, fullscreen, a cue strip and a following transcript.
- HTTP streaming with backpressure and resume after dropped connections.
- Packages: AppImage, Windows zip, macOS disk images, Arch PKGBUILD.

[Unreleased]: https://github.com/profile-palash/langplayer-desktop/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.0
