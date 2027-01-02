# User guide

- [Opening videos](#opening-videos)
- [The screen](#the-screen)
- [Keyboard shortcuts](#keyboard-shortcuts)
- [Subtitles](#subtitles)
- [Words and translation](#words-and-translation)
- [Practice](#practice)
- [History](#history)
- [Add-ons](#add-ons)
- [Settings](#settings)
- [Where LangPlayer keeps its files](#where-langplayer-keeps-its-files)
- [Command line](#command-line)

## First setup

The first time you open LangPlayer, setup goes one step at a time: pick the
language you are learning, then your own language (you can change both later
in Settings), then sign in with Google. If your account already has Pro, you
go straight to the main screen. Otherwise you can get Pro or **Start with
free**, then a short guide shows four keys: <kbd>A</kbd> previous subtitle,
<kbd>S</kbd> repeat subtitle, <kbd>D</kbd> next subtitle and <kbd>Space</kbd>
play / pause. You can skip the guide.

## Opening videos

![The home screen](images/home.png)

There are four ways to open a video:

- Drag a file onto the window.
- Press <kbd>Ctrl</kbd>+<kbd>O</kbd> (or the folder button at the top).
- Paste a path or a link into the box on the home screen and press **Play**. Links can be
  `http://` or `https://`, for example a file served by Jellyfin, Plex, a NAS, or
  `python -m http.server` on another computer.
- Start LangPlayer with the file: `langplayer movie.mkv`, or **Open with → LangPlayer** in your
  file manager.

The home screen lists the last videos you opened. <kbd>Ctrl</kbd>+<kbd>W</kbd> closes the current
video and goes back there. Watch history keeps the newest 200 things you opened — including
links and files that failed to play, so you can try them again (see [History](#history)).

LangPlayer plays everything mpv plays: MKV, MP4, WebM, AVI, MOV, TS, and most codecs. It is best with
**MKV files that contain text subtitles**, because then it can show the whole transcript (see
[Subtitles](#subtitles)).

## The screen

**The top bar** has the **Play / Practice** switch, the layout button, and buttons for
opening files, history, the shortcut list and settings. The **Translate** switch shows
only while a translation add-on is installed and switched on. Your languages live in
Settings: **I am learning** and **My language**.

**Layouts** (<kbd>L</kbd> or the layout button cycles through them):

| Layout | Shows |
|---|---|
| Clean | The video, a strip of nearby subtitles, and the current subtitle below the video |
| Study | Everything in Clean, plus the transcript on the right |
| Cinema | The video filling the window, with subtitles drawn on the picture |

Fullscreen (<kbd>F</kbd>, or pinch out on the touchpad) always uses the Cinema layout.

**Touchpad gestures** on the video are on by default; turn them off in
Settings → Watching. Tap pauses or resumes. Two-finger tap repeats the
subtitle. Swipe left goes to the next subtitle and swipe right to the previous. Double
tap toggles fullscreen. Two-finger scroll up or down changes volume, and
left or right moves 5 seconds. Pinch out for fullscreen and pinch in to
leave it. With the mouse, drag left for the next subtitle or right for the previous; click pauses or resumes and double click toggles fullscreen.

**Under the video**, in Clean and Study:

- **The cue strip** shows the subtitles from 10 seconds ago to 20 seconds ahead as separate
  part-by-part bars (darker in the light theme, lighter in the dark theme). The bright line
  is now. Click a bar to jump to that subtitle.
- **The subtitle panel** shows the current line in large text, with its translation underneath
  when translation is shown. The buttons on its sides are previous, repeat and next, and **Auto**
  (Auto repeat: play each line a chosen number of times, then continue).
- **The status row** says which subtitle track is shown and how many lines it has, whether
  hardware decoding is in use, and how many seconds of video are buffered ahead.

**The transcript** (Study layout) lists every subtitle line. The current one is highlighted and
kept in view; scroll away and it stops following you for a few seconds. Click a line to jump
there, or click a word in it.

**The controls** on the video appear when you move the mouse and hide again while playing. The
timeline shows what is buffered in a lighter colour. Click or drag it to seek. Separate
clean icon buttons open the **subtitle menu** and the **translation menu**; each menu has
its own search box, so a long language list is easy to filter.

**Finding subtitles online** is an add-on: install **OpenSubtitles** in
Settings → Add-ons under **Subtitles** (the same place as making subtitles
from speech), then use **Find subtitles…** at the
bottom of the subtitle menu to search by title and language and load a
result straight into the player. Only the title you search for is sent to
OpenSubtitles. No key is asked from you; LangPlayer's included key is
used, so the daily download limit is shared by LangPlayer users. See
downloads left and check the connection in Settings → Subtitles,
under **Find subtitles**. Without the add-on there is no search entry, and loading a
subtitle file from your computer always works.

When the video pauses, a small note in the video says how to resume — for example
**Paused · move mouse away to resume** when your mouse is on the subtitle, or
**Paused · press Space to resume** after clicking a word or pausing yourself.

## Keyboard shortcuts

Press <kbd>?</kbd> or <kbd>F1</kbd> in the app to see this list.

### Playback

| Key | Action |
|---|---|
| <kbd>Space</kbd> or <kbd>K</kbd> | Play / pause |
| <kbd>←</kbd> / <kbd>→</kbd> | Back / forward 5 seconds |
| <kbd>↓</kbd> / <kbd>↑</kbd> | Back / forward 1 minute |
| <kbd>,</kbd> / <kbd>.</kbd> | One frame back / forward |
| <kbd>[</kbd> / <kbd>]</kbd> | Slower / faster (0.5× to 2×) |
| <kbd>Backspace</kbd> | Normal speed |
| <kbd>9</kbd> / <kbd>0</kbd> | Volume down / up |
| <kbd>M</kbd> | Mute |
| <kbd>F</kbd> | Fullscreen (<kbd>Esc</kbd> leaves it) |
| <kbd>#</kbd> or <kbd>Shift</kbd>+<kbd>J</kbd> | Next audio track |

### Studying

| Key | Action |
|---|---|
| <kbd>A</kbd> | Previous subtitle |
| <kbd>S</kbd> | Repeat the current subtitle |
| <kbd>D</kbd> | Next subtitle |
| <kbd>Q</kbd> | Auto repeat: play each subtitle the chosen number of times, then continue |
| <kbd>T</kbd> | Show the translation of each line |
| <kbd>J</kbd> | Next subtitle track |
| <kbd>V</kbd> | Hide / show subtitles (test yourself, then peek) |
| <kbd>Z</kbd> / <kbd>X</kbd> | Subtitles 0.1 s earlier / later |
| <kbd>L</kbd> | Next layout |
| Click a word | Translation and dictionary |
| <kbd>G</kbd> | Save the word (while the dictionary card is open) |

### App

| Key | Action |
|---|---|
| <kbd>Ctrl</kbd>+<kbd>O</kbd> | Open a file |
| <kbd>Ctrl</kbd>+<kbd>W</kbd> | Close the video |
| <kbd>Ctrl</kbd>+<kbd>,</kbd> | Settings |
| <kbd>?</kbd> or <kbd>F1</kbd> | Shortcut list |
| <kbd>Ctrl</kbd>+<kbd>Q</kbd> | Quit |

Shortcuts don't fire while you are typing in a text box.

## Subtitles

Pick a track with <kbd>J</kbd> or the subtitle icon button on the controls. Type in the
menu's search box to filter the list. When a video opens,
LangPlayer picks a track in your **Study** language if there is one.

Where the subtitles come from decides what you get:

| Subtitles | Transcript | Clickable words |
|---|---|---|
| Text tracks inside an MKV file (SRT, ASS/SSA, WebVTT) | Complete, as soon as the file opens | Yes |
| Text tracks in other containers (MP4 `mov_text`, …) | Grows as the video plays | Yes |
| A file you load (`.srt`, `.vtt`, `.ass`, `.ssa`) | Complete | Yes |
| Image subtitles (Blu-ray PGS, DVD VobSub) | None | No: mpv draws them on the video |

**Loading a subtitle file.** Drag it onto the window, or use **Load subtitle file…** at the bottom
of the subtitle menu. It becomes a track like the others. Files in UTF-8, UTF-16 and your system's
legacy encoding all work.

**Using a subtitle track as the translation.** If the video already has subtitles in your
language, open the translation menu (the translate icon on the controls) and choose that track
or language. Both menus have a search box, so a long list of languages is easy to filter. It is shown under the study subtitle by its own timing, and LangPlayer remembers your
choice for that video. Manual translation tracks always stay, even with no translation
add-on. With a translation add-on installed, the **Translate** switch turns translation
on and off, and **Automatic (default)** in the menu goes back to automatic translation.
**Load translation file…** in the same menu loads a subtitle file directly as the translation.

**Auto repeat.** Turn **Auto** on (the Auto button, <kbd>Q</kbd>, or Settings → Subtitles) and
each subtitle plays again when it ends — 3, 5, 10 or 20 times, or it keeps repeating. Pick
the number in Settings → Subtitles → **Repeat each subtitle** (10 by default). After the last
play the video continues by itself.

**How the full transcript works.** For an MKV file, LangPlayer reads the subtitles from the same
bytes mpv downloads for the video, so streaming a film over HTTP doesn't download it twice. To show
the whole transcript right away, it also reads the file's index and fetches just the subtitle
blocks, a few kilobytes each. If a file has no index, the transcript fills in as you watch (or, for
local files, after a quick read through the file). Both can be switched off in
[Settings](#settings).

**Subtitles out of sync.** Press <kbd>X</kbd> if subtitles come too early and <kbd>Z</kbd> if they
come too late. Each press moves them by 0.1 s. Settings shows the current delay and can reset it.

## Words and translation

**Click a word** in the subtitle panel, the transcript or the on-video subtitles. The video pauses
and a card shows:

- the translation into your Native language, when a translation add-on is installed
  (a translation already shown before may stay);
- definitions from a downloaded dictionary pack, or from an online
  dictionary add-on when one is installed;
- a speaker button that speaks the word (auto-play can be turned off in
  Settings → Words). In Settings → Words under **Say the word aloud**
  you choose who speaks: **Computer voice** (the built-in voices on your
  computer) or **Piper voice**, shown while the Piper add-on
  is installed and switched on (install it in Settings → Add-ons under
  **Words & voices**). Download Piper's language voices one by one in Settings →
  Words; speaking a word never downloads a voice on its own, so
  if your Study language is not downloaded yet LangPlayer tells you where
  to get it. If Piper is removed or switched off, the computer voice
  speaks and your Piper choice is kept;
- a button to copy the word.

Press <kbd>Space</kbd>, <kbd>A</kbd>, <kbd>S</kbd> or <kbd>D</kbd> (or resume from the controls) to
close the card and keep studying from the keyboard.

Hovering a word in the subtitle under the video pauses and, when a downloaded dictionary
pack has the word, shows its meaning; hovering out hides the meaning and resumes. Clicking
still opens the dictionary card, and playback stays paused while it is open.

Settings → Words → **Only use downloaded dictionaries** makes word lookups use only
dictionary packs downloaded on this computer: no online dictionary, translation or
word-help service is asked for the clicked word. A translation that was already shown
before is kept, and saving the word saves the offline content, that translation and the
dictionary source. The source is shown on the word card and in the saved word details.

**Translate lines** with <kbd>T</kbd>, while a translation add-on is installed and
switched on. Each subtitle line is translated once and remembered, so going back with
<kbd>A</kbd> or watching again costs nothing. Translations also appear under lines in
the transcript.

**Translation add-on**: translation comes from an add-on you install in Settings →
**Add-ons** — online translation sends the word or line online, offline translation
works on this computer after its download. The Translate switch, automatic translation
and its settings in Settings → Languages show only while the add-on is installed and switched on;
switch it off or remove it and they disappear, with no restart. Updating the add-on
takes effect for new lines without restarting LangPlayer. **Translate this video
again** in Settings clears the translations already made for this video.

Word help under a word meaning likewise shows only with the **Context AI add-on**
installed and switched on (Settings → Add-ons). The AI service, key, model and prompt
are the add-on's own settings, shown in Settings → Words under
**Word help**; LangPlayer stores them on this computer (key hidden) and passes them only to
that add-on. With no Context AI add-on, there is no Word help section and no AI
settings to fill in. Make subtitles likewise shows only with the speech add-on.

## Practice

Switch from **Play** to **Practice** at the top to work on the words you saved.

The **Saved** filter at the top of Practice — **Today**, **Week**, **Month** or **All** —
applies to every Practice screen: Match Game, Context Recall, Word List and Stats only use
words saved in the chosen time. If a game says there are not enough words, widen the filter
or save more words first; games never quietly fill a round with older words.

Games are add-ons: install them in Settings → **Add-ons** → **Games**, and each
installed game gets its own Practice tab. With no game installed, Practice shows
only Word List and Stats and where to install a game. Switching a game off or
removing it hides its tab straight away.

- **Match Game** (add-on) shows four words; match each word with its meaning.
- **Context Recall** (add-on) shows a saved subtitle line with the word hidden; recall it, then check.
- Other people can make word games and statistics add-ons too; a game only sees
  the words in your current Practice filter and LangPlayer keeps the score.
- **Word List** shows every saved word in the filter. Search it, open a word to see its
  details (including which dictionary source its meaning came from), or delete words:
  choose the filtered words shown now or all words, check the exact count for each, and
  type "delete" to confirm. Cancel removes nothing. **Save my words to a file** and
  **Load words from a file** stay available after Pro ends, so your words are not
  trapped when backup add-ons pause. Loading merges with the words already on this
  computer.
- **Stats** counts your words in the chosen time by how well you know them.

## History

Press <kbd>H</kbd> or the clock button at the top to see watch history: the newest 200
links and files you opened, newest first, with search. A link or file is recorded when you
open it, even if it fails to play, so you can find it and try again. Click an entry to open
it again.

## Add-ons

Settings → **Add-ons** lists extra features you can add with **LangPlayer Pro**
(Settings → **Account**; the player, subtitles you add yourself, saved words and history
stay free): video sources (open links from a
website), Podcasts, subtitle search, Voices, Translation (online or offline), Dictionary,
Context AI, AI Tutor, Games, Themes (colours and font only), Backup, the speech add-on
(make subtitles from speech on this computer) and offline dictionary packs (word meanings
without internet). Use the type filter at the top to see one kind only. The Add-ons tab is
only for install, update, remove, and on/off; an add-on's own settings are under
the matching Settings section. Each video, podcast, subtitle, and backup service is
its own add-on. Online translation and Context AI send the word or line
online; Context AI also receives the key from its own settings. Offline translation
and dictionary packs work without internet after download. Install, update, switch off or remove
each add-on there. Add-ons are official LangPlayer add-ons, downloaded privately
with Pro; there is no install-from-file. Most add-ons are programs that run on your
computer. A theme is different — it only changes colours and font and cannot run
code. If Pro ends, add-ons pause and your saved words and history stay safe.

Pro is $3 a month or $24 a year (four months free: $24 instead of $36).
Pro works on up to 3 computers at a time; you can remove an old computer
in Settings → Account to use another. If a renewal payment fails, Pro stays
on for 7 extra days so you can update payment. Cancelling or a refund
does not add those 7 days.

With a theme installed, **Settings → Look** gains a **Theme** choice (Default is
the built-in look) and a **Style** choice when the theme has more than one, for example
Tokyo Night's Night, Storm, Light and Glass. Glass is liquid-glass with a bit more
opaque background colour, kept clearly readable. A theme changes colours and font only: buttons,
icons and layout stay the same. While a theme is chosen it decides light or dark;
choose Default to use Light, Dark or System again. Switching a theme off or removing it
brings the Default look back straight away.

## Settings

Open them with <kbd>Ctrl</kbd>+<kbd>,</kbd> or the gear button. At the top, the
**Settings / Add-ons / Account** buttons switch between the settings, the
add-on list and your account. One section is open at a time. Use
**Search settings** to find a setting by name; old names such as plugin,
Piper, hardware, cache, MKV, restore, code and billing still find it.
Live messages appear in the bar beside **Close**.

| Section | What is there |
|---|---|
| Languages | **I am learning**, **My language**, and showing your language under the subtitles |
| Watching | Picture size, starting quality for online videos, touchpad, and the closed **Video not playing well?** part |
| Subtitles | Text size, repeating each line, **Subtitles too early or too late?** (Earlier / Later / Reset), making subtitles and finding subtitles |
| Words | Meanings and downloaded dictionaries, saying the word aloud, voices and voice downloads, and word help |
| Practice | Game settings and AI tutor settings |
| Backup | One **Keep my words safe** card |
| Look | Light / Dark / Same as my computer, theme and style |
| Help & about | Guide, keyboard shortcuts, **Something not working?**, Contact, version, updates, and **Copy details for support** |
| Other add-ons | Shown only when an installed add-on of an unknown kind has settings |

**Video not playing well?** holds the less common video options:

| Option | What it does |
|---|---|
| Use the graphics card to play video | Turn it off if the picture is black or broken |
| Load more of the video ahead | Normal / More / Most. More helps on slow internet. A value you set before stays until you change it |
| Show subtitles sooner in online videos | Applies to the next video you open |
| Load all subtitles at the start | Applies to the next video you open |

Subtitle quality is **Fast**, **Good**, **Better** or **Best**. Better quality is a bigger download and takes longer.

**Copy details for support** copies the app version, your system, the
names and versions of your add-ons, and recent problems. Keys, sign-in
secrets, email addresses, video links, file names and your home folder
are removed. The details are kept only while the app is open.

Guide, Something not working? and Contact open the LangPlayer website.

## Backups

Backup is an add-on. Install one in Settings → Add-ons → **Backup**:

- **Local backup** keeps backups in a folder on this computer
  (latest 5 by default; change it in its settings) and adds
  **Export to file / Import from file** for moving words between
  computers.
- **Google backup** keeps backups in a hidden folder in your Google
  Drive. Sign in with Google in Settings → Backup; words from Google
  backups are merged with the words on this computer, so nothing is
  lost. Only the latest Google backup is kept.

The Backup settings page shows only while a backup add-on is
installed and switched on. Backups can run on a schedule (off, every
hour, twice a day, daily or weekly) with the add-on you choose.
Add-on settings and Google sign-in are never inside a backup file,
so keys and sign-in never travel. Restoring merges words; words on
this computer are kept.

If Pro ends, backup add-ons pause. Practice → Word List still has
**Save my words to a file** and **Load words from a file**, so you
can keep a copy of your saved words without a backup add-on. Load
also accepts a LangPlayer backup `.tar` from an earlier export.

Some builds (for example ones you compile yourself from source) have
no built-in Google sign-in, so Google backup cannot sign in there.
Local backup still works.

## Where LangPlayer keeps its files

| | Linux | Windows | macOS |
|---|---|---|---|
| Settings | `~/.config/LangPlayer/LangPlayer.conf` | Registry: `HKEY_CURRENT_USER\Software\LangPlayer\LangPlayer` | `~/Library/Preferences/com.langplayer.LangPlayer.plist` |
| Translation cache | `~/.local/share/LangPlayer/LangPlayer/translations.json` | `%APPDATA%\LangPlayer\LangPlayer\translations.json` | `~/Library/Application Support/LangPlayer/LangPlayer/translations.json` |

Delete them to start from scratch.

## Command line

```text
langplayer [options] [media]

  media          A file path or an http(s) link to open
  -h, --help     Show help
  -v, --version  Show the version
```

Environment variables:

| Variable | Effect |
|---|---|
| `LANGPLAYER_MPV_LOG=1` | Print mpv's log to the terminal (useful for bug reports) |
| `QT_QUICK_CONTROLS_MATERIAL_THEME`, `QT_SCALE_FACTOR` | Standard Qt variables work as usual |
