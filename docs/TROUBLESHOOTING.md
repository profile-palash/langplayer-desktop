# Troubleshooting

If something here doesn't help, [open an issue](https://github.com/profile-palash/langplayer-desktop/issues/new/choose)
with the log from `LANGPLAYER_MPV_LOG=1 langplayer` (on Windows, run
`set LANGPLAYER_MPV_LOG=1` first in a Command Prompt, then `langplayer.exe`).

## The video is black, but there is sound

The video is drawn through OpenGL.

- **Switch hardware decoding off** in Settings. If that fixes it, the GPU driver's video decoder
  doesn't cooperate with mpv; *Automatic (safe)* usually avoids this, *Automatic (any)* doesn't.
- **Linux:** make sure Mesa or your GPU vendor's OpenGL driver is installed. If you set
  `QT_XCB_GL_INTEGRATION` yourself, unset it: LangPlayer needs `xcb_egl` on X11.
- **Linux in a VM or over remote desktop:** try `LIBGL_ALWAYS_SOFTWARE=1 langplayer`.
- **Windows:** update the graphics driver. Remote Desktop sessions often lack OpenGL; use the
  computer directly.

## The window doesn't open, or closes at once

Run LangPlayer from a terminal to see the error.

- `Could not initialize GLX` or `Failed to create OpenGL context`: see the previous section.
- `module "QtQuick.Controls" is not installed` (or Shapes, Dialogs, Layouts): your distribution
  splits Qt's QML modules into separate packages. Install them; [Building](BUILDING.md#linux) lists
  them for Debian and Ubuntu.
- `libmpv.so.2: cannot open shared object file`: install mpv's library (`mpv`, `libmpv2`,
  `mpv-libs`, depending on the distribution).
- The `.deb` will not install on Ubuntu 24.04, saying a Qt package needs a newer version:
  that is expected — Ubuntu 24.04's Qt is too old for the .deb. Download the AppImage
  instead and run that; the .deb is for Debian 13 and other systems with Qt 6.8 or newer.

## There are no subtitles

- Press <kbd>J</kbd> to cycle through the tracks, or open the subtitle menu on the controls to see
  what the file has.
- The status row under the video says what the file contains. *No subtitles in this file* means
  there are none: drop an `.srt` file on the window.
- Press <kbd>V</kbd> if you hid them.

## Subtitles show up, but words can't be clicked and there is no transcript

The track holds **images** (Blu-ray PGS or DVD VobSub), which mpv draws on the video. They can't be
read as text. The status row says *image subtitles, drawn by mpv*. Look for a text track, or an
`.srt` file for the same release.

## The transcript only fills in as I watch

LangPlayer shows the whole transcript at once for **MKV files with text subtitles** that have an
index (almost all do). For other containers (MP4, WebM, AVI), subtitles are collected as they play.

For MKV files, check that **Stream engine** and **Full transcript** are on in Settings. The status
row shows *full transcript* when the scan has finished. If it says *transcript fills in as the video
buffers*, the file has no index (Cues) for its subtitles; remuxing it with
`mkvmerge -o fixed.mkv original.mkv` adds one.

## Subtitles are early or late

<kbd>X</kbd> delays subtitles by 0.1 s, <kbd>Z</kbd> brings them 0.1 s earlier. Settings shows the
total and has a reset button. For a file that is off by a lot, a subtitle editor such as Subtitle
Edit or Aegisub can shift it permanently.

## Words in the subtitles look wrong (Ã©, â€™, boxes)

An external file in an unusual encoding. LangPlayer reads UTF-8, UTF-16 and your system's legacy
encoding. Re-save the file as UTF-8 in a text editor.

## Streaming over HTTP stutters or stops

- Raise **Read-ahead cache** in Settings, for example to 256 MiB.
- The server must support HTTP `Range` requests to seek. Most do (Apache, nginx, Caddy, Jellyfin,
  Plex, `python -m http.server`). Without them, the video plays from the start and can't seek.
- If the error says *The server ignored a Range request*, the server or a proxy in between strips
  range support.
- For servers that need special headers or cookies, turn **Stream engine** off; mpv then reads the
  link itself.

## Translation says *Translating…* forever, or shows an error

- Translation needs a translation add-on: install or switch one on in
  Settings → **Add-ons** (online or offline). With none ready, new lines
  show a plain message asking you to install one.
- If the add-on cannot translate, update it in Settings → **Add-ons**, or
  try the other translation add-on (online ↔ offline). Updating takes
  effect for new lines without restarting LangPlayer.
- Check that **Study** is the language of the subtitles: translating "from Spanish" text that is
  actually English gives odd results.

## A link says it needs a source plugin

That link is a web page, not a video file. Add a source plugin for that site in
Settings → **Add-ons**, then open the link again — it is already in your watch history
(<kbd>H</kbd>), even though it did not play.

## Auto repeat keeps replaying, or does not replay

Auto repeat only replays a subtitle that ends while the video is playing. Press
<kbd>Q</kbd> or the **Auto** button to turn it off, or pick a smaller number in
Settings → Subtitles → **Repeat each subtitle**. Hovering a word, opening the dictionary
or pausing stops the replay until playback continues.

## The translation subtitle is wrong, or shows nothing

If you chose a track in the translation menu, it follows that track's own timing, so
it can be empty while the study subtitle is showing, and the other way round. Choose
**Automatic (default)** in the translation menu to go back to automatic translation. The
choice is remembered per video.

## Word lookups find nothing offline

With **Use offline dictionary only** on (Settings → Dictionary), only downloaded
dictionary packs are asked. Install a pack for your study language in Settings →
**Add-ons**, or turn the switch off to use the online dictionary again.

## A Practice game says there are not enough words

The **Saved** filter at the top of Practice (Today, Week, Month, All) applies to every
Practice screen. Widen it to **All**, or save more words, and the game can start.

## The video paused and will not resume

Read the small note in the video: **Paused · move mouse away to resume** means
your mouse is on the subtitle — move it away and playback continues.
**Paused · press Space to resume** means a word was clicked or you paused it
yourself — press <kbd>Space</kbd>. While the dictionary card is open, playback
stays paused on purpose.

## I cannot find a subtitle or translation language

The subtitle and translation menus are separate icon buttons on the player
controls, and each has a search box at the top. Type part of the language name
to filter the list. The same goes for Settings: use **Search settings** at the
top of **All settings**.

## Touchpad gestures do something I did not expect

Touchpad gestures on the video are on by default: tap pauses or resumes,
two-finger tap repeats the subtitle, swipe left goes to the next
subtitle and swipe right to the previous, two-finger scroll changes volume and moves
5 seconds, and pinch or double tap enters or leaves fullscreen. Turn them
off in Settings → Video → **Touchpad gestures on the video**. With the
mouse, drag left for the next subtitle or right for the previous; click pauses
or resumes and double click toggles fullscreen.

## Keyboard shortcuts don't work

Shortcuts are off while a text box has the keyboard focus (the link box on the home screen, the
settings). Click the video, then try again.

## Settings got into a bad state

Delete the settings file (see [where LangPlayer keeps its files](USER_GUIDE.md#where-langplayer-keeps-its-files))
and start again.
