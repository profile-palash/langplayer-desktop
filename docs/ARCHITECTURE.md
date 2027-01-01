# Architecture

LangPlayer is a Qt Quick application written in C++20 and QML. mpv does all the playing; LangPlayer
adds the study tools around it. This page explains how the parts fit together and why they are
built the way they are.

- [Overview](#overview)
- [Source layout](#source-layout)
- [Video: mpv inside Qt Quick](#video-mpv-inside-qt-quick)
- [Streaming and the subtitle tap](#streaming-and-the-subtitle-tap)
- [The full transcript: scanning the Cues index](#the-full-transcript-scanning-the-cues-index)
- [Session: subtitle sources and timing](#session-subtitle-sources-and-timing)
- [Clickable words](#clickable-words)
- [Translation and the dictionary](#translation-and-the-dictionary)
- [Threads](#threads)
- [Stable core in main, fast-changing in add-ons](#stable-core-in-main-fast-changing-in-add-ons)
- [Design decisions](#design-decisions)

## Overview

```mermaid
flowchart LR
    subgraph QML["QML (qml/)"]
        Main --> PlayerView --> VideoStage
        PlayerView --> SubtitlePanel & TranscriptPanel & CueStrip
        Main --> DictionaryPopup & SettingsDialog
    end
    subgraph Core["C++ (src/)"]
        Session --> CueModel
        Session --> TranslationService
        Session --> MkvTap
        Session --> MpvItem
        StreamRegistry --> ByteSource
        StreamRegistry --> MkvTap
    end
    VideoStage --- MpvItem
    MpvItem -- "lpstream://id" --> libmpv[(libmpv)]
    libmpv -- "read / seek" --> StreamRegistry
    ByteSource -- "file or HTTP Range" --> Media[(video file)]
```

- **`MpvItem`** owns an mpv instance and draws its video in the Qt Quick scene. It exposes mpv's
  state (position, tracks, pause, …) as Qt properties.
- **`Session`** is the controller behind the QML: what is open, which subtitles are shown, which
  line is active, translation, and the study keys. QML talks to it and to `MpvItem`, nothing else.
- **`MkvTap`** pulls subtitles out of Matroska bytes. It sees every byte mpv reads, and it can also
  fetch the subtitle blocks for the whole file through the index.
- **`StreamRegistry`** and **`ByteSource`** implement a custom mpv stream protocol, so the bytes mpv
  plays pass through LangPlayer on the way.

## Source layout

| Path | |
|---|---|
| `src/main.cpp` | Start-up: graphics API, command line, the screenshot harness |
| `src/mpvitem.*` | `MpvItem` (QML `MpvItem`): mpv instance, OpenGL rendering, properties |
| `src/mpvnode.*` | `mpv_node` ⇄ `QVariant` conversion |
| `src/session.*` | `Session` (QML `Session`): the controller |
| `src/cuemodel.*` | `CueModel`: the transcript as a list model |
| `src/subtitles.*` | Subtitle parsing (SRT, WebVTT, ASS), text cleaning, word splitting, cue lookup |
| `src/mkvtap.*` | `MkvTap`: push-mode Matroska subtitle demuxer and Cues scanner |
| `src/streamregistry.*` | The `lpstream://` protocol registered with mpv |
| `src/bytesource.*` | `FileByteSource`, `HttpByteSource`: what the stream protocol reads from |
| `src/randomreader.*` | Random-access reads for the scanner (file or parallel HTTP Range requests) |
| `src/translation.*` | `TranslationService` (line translation, caching), `WordLookup` (dictionary card) |
| `src/appsettings.*` | `AppSettings` (QML singleton `Settings`), stored with `QSettings` |
| `src/wordstore.*` | Saved words in SQLite (`QStandardPaths::AppDataLocation`); free save/load of a words file |
| `src/contextai.*` | Word help: sends word + dialogue to the Context add-on (no AI code/settings in main) |
| `src/googleauth.*` | Shared Google OAuth session (email + Drive `appDataFolder`) |
| `src/backup.*` | Backup archive make/restore, schedule, and the backup add-on contract runner (#134) |
| `src/learning.*` | Practice: Match Game, Context Recall, Word List and Stats over saved words |
| `src/plugins.*` | Source/voice/translate/speech add-ons: registry, install, update, running a plugin per link, word, or line |
| `src/dictionarypacks.*` | Offline dictionary packs (data only): install, update, lookup |
| `src/asr.*` | Speech add-on driver: model download, chunked local subtitle generation |
| `src/subtitlesearch.*` | Subtitle-search add-on host: dialog state, result validation/caps, applying downloaded subtitles (the service itself is an add-on, #141) |
| `src/updatechecker.*` | Checks the website's latest-release file for a newer version |
| `src/archive.*` | Zip reading for add-on packages; tar writing/reading for backups |
| `src/languages.*` | The language list and ISO 639-1 / 639-2 matching |
| `qml/` | The interface. `Main.qml` is the window and holds every keyboard shortcut. |
| `tests/` | Qt Test programs; `mkvbuilder.h` writes Matroska files, `rangeserver.h` is an HTTP server |

Everything except `main.cpp` is compiled into the static library `langplayer_core`, which is also
the QML module `LangPlayer`. The app and the tests link it, so the tests exercise the same code and
the same QML.

## Video: mpv inside Qt Quick

`MpvItem` is a `QQuickFramebufferObject`. On the render thread its renderer creates an mpv render
context with the **OpenGL render API** (`MPV_RENDER_API_TYPE_OPENGL`) and draws each frame into the
item's framebuffer object. mpv calls back when a new frame is ready; the item schedules an update.

Details that matter:

- **Qt Quick must use OpenGL.** `main.cpp` forces `QSGRendererInterface::OpenGL`, because Qt 6
  would otherwise pick Direct3D 11 on Windows and Metal on macOS. On macOS a 3.2 core profile is
  requested, since that is the only modern OpenGL available there.
- **Hardware decoding interop.** On Linux the X11 or Wayland display handle is passed to mpv, so
  VA-API and NVDEC frames stay on the GPU. `QT_XCB_GL_INTEGRATION=xcb_egl` is set because VA-API
  interop needs EGL, not GLX. The default `hwdec=auto-safe` only uses decoders known to be reliable.
- **Callbacks.** mpv calls `wakeup` and `update` from its own threads. They post to a small shared
  `MpvRelay` QObject that outlives the item, so a late callback never touches a destroyed object.
- **Teardown order.** The render context must be freed before the mpv handle. The handle lives in a
  `shared_ptr` held by both the item and its renderer; the renderer frees the render context in its
  destructor, then drops its reference.
- **State** comes from `mpv_observe_property` (position, duration, pause, tracks, cache, …) and
  arrives as `MPV_EVENT_PROPERTY_CHANGE` events on the GUI thread. Commands go out with
  `mpv_command_node_async`, so the interface never waits for mpv.
- **mpv draws nothing of its own.** No OSC, no default key bindings and `sub-visibility=no`: every
  control and every text subtitle is QML. Image subtitles (PGS, VobSub) are the exception, since
  they can't be turned into text; for them `sub-visibility` is switched on and mpv draws them.

## Streaming and the subtitle tap

LangPlayer's main problem: show the subtitles of an MKV file as a transcript, while the file is being
streamed over HTTP, without downloading it twice.

The answer is to put LangPlayer between mpv and the bytes. `StreamRegistry` registers a stream
protocol with `mpv_stream_cb_add_ro`. When `Session` opens an MKV file, it registers the real
location and loads `lpstream://<id>` instead. mpv's demuxer then calls our `read`, `seek` and `size`
callbacks, which read from a `ByteSource` and also hand each block of bytes to the `MkvTap`:

```text
mpv demuxer ──read(pos, n)──▶ StreamRegistry ──▶ ByteSource ──▶ file / HTTP
                                    │
                                    └──feed(pos, bytes)──▶ MkvTap ──▶ subtitle cues
```

**`HttpByteSource`** keeps one HTTP response open and reads it forward on its own network thread.

- A bounded buffer (8 MiB high-water mark, 2 MiB low) gives backpressure: when it is full the worker
  stops reading the socket and TCP slows the server down.
- A forward seek of up to 1 MiB skips bytes on the open response instead of starting a new request.
  Any other seek starts a new `Range` request; a generation counter makes late data from the old one
  harmless.
- If the connection drops, it resumes where it stopped, up to three times.
- Requests ask for `Accept-Encoding: identity`, so a server can't compress the response and shift
  the byte offsets.

mpv's own cache (`demuxer-max-bytes`, `demuxer-max-back-bytes`) sits above all this and is
configurable in Settings.

**`MkvTap`** is a push-mode Matroska parser that only cares about text subtitles. mpv reads the
file in several runs: the header, the Cues at the end, then from wherever playback seeks to. The tap
keeps a cursor per contiguous run. A block that continues a run resumes its cursor; any other block
starts a new cursor that scans forward to the next Cluster header, which is validated to avoid
false matches in compressed video. Inside clusters it skips video and audio without copying them and
decodes subtitle blocks (including zlib and header-stripping compression) into cues, deduplicated by
start time and text. Its notifications are throttled to one every 200 ms.

## The full transcript: scanning the Cues index

The tap only sees what mpv reads, which is the part around the playhead. To show the whole
transcript when the file opens, `Session` also starts `MkvTap::scan` on a background thread with a
`RandomReader`:

1. Read the first 64 KiB: EBML header, SeekHead, Info, Tracks.
2. Follow the SeekHead to the **Cues** element (usually at the end of the file) and read it.
3. Keep the CuePoints for subtitle tracks. Each gives a cluster position and, in files written by
   mkvmerge and FFmpeg, the block's position inside the cluster.
4. Read the cluster headers, then each subtitle block, about 4 KiB each, six HTTP requests at a
   time.

For a two-hour film that is a few hundred small requests and well under a megabyte, instead of the
gigabytes of video. Files without Cues for their subtitle tracks are walked cluster by cluster when
local, and left to the tap when remote. The scan runs at low priority and is cancelled when the
video closes.

## Session: subtitle sources and timing

Each subtitle track gets a **key**: `off`, `mpv:<track id>`, `file:<index>` or
`plugin:<index>` (a subtitle language a source plugin returned, downloaded on first use).
Its **source**
decides where the cues come from:

| Source | Used for | Cues come from |
|---|---|---|
| `tap` | Text tracks in an MKV opened through the stream | `MkvTap`, matching mpv's `src-id` to the Matroska track number |
| `live` | Other text tracks | mpv's `sub-text`, `sub-start`, `sub-end`, collected as they play |
| `file` | Files the user loads | `Subtitles::parse` |
| `bitmap` | PGS, VobSub | Nothing: mpv draws them |

On every position update `Session::updateTime` finds the active cue by binary search
(`Subtitles::findCueAt`), 40 ms early so text appears with the speech. The **delay** is applied by
looking up `t − delay`; mpv's own `sub-delay` is only used for image subtitles.

- **Previous / repeat / next** seek to a cue's start and play.
- **Auto repeat** replays the cue that was on screen when it ends naturally, until it has
  played the number of times chosen in Settings (3, 5, 10, 20, or keep repeating), then
  playback continues. Manual jumps and paused playback never count as a cue ending.
- After a seek, positions from before it are ignored for a moment, so a late position update can't
  trigger auto repeat or flash the old line.
- **Use as translation**: a second, independent cue list (`m_translationCues`) shown by its own
  timing under the study cue. The choice is stored per video in the `video_translation` table
  (same SQLite file as watch history) as a descriptor (plugin language/label, file name, or
  embedded track language/title/codec/ordinal), so it survives track numbers changing.
  `Automatic (default)` is the absence of a choice; automatic translation then owns the text.
- **Watch history** is written when a link or file is opened, before it is known to play, and
  is never removed because playback failed. The newest 200 entries are kept.

## Clickable words

A subtitle line is drawn as one rich-text `Text` item (`WordText.qml`). `Subtitles::tokenize` splits
the line with `QTextBoundaryFinder` (Unicode word boundaries, UAX #29), and `Subtitles::wordHtml`
wraps each word in a link whose href is its index. Hovering highlights the word; clicking resolves the
index back to the word. Because the line stays one text layout, shaping, right-to-left text and line
wrapping stay correct in every script.

## Translation and the dictionary

`TranslationService` translates single lines through an installed translate add-on only (plugin
type `translate`, issues #98/#131; one word or line per run, see [PLUGINS.md](PLUGINS.md)), so a
provider change ships as an add-on update and never needs a LangPlayer release. There is no
built-in translation or Context provider in main: with no enabled add-on, new lines/words get
one plain install message. Main keeps the cache, languages and the add-on machinery,
including generic add-on settings: an add-on declares fields in its manifest
(`settings`: text/password/textarea/choice/switch), core renders and stores them per
add-on (password fields masked, on this computer only, never in backups) and passes the
values to that add-on as request `settings`. AI provider/key/model/prompt are the Context
add-on's declared fields, so defaults change in an add-on update. Results are cached in memory and in `translations.json` (the 4,000 most recent, saved at
most every two seconds with `QSaveFile`); a cached translation stays usable offline and when
saving a word, whichever provider or add-on made it.

`WordLookup` fills the dictionary card: a translation of the word, plus definitions from a
downloaded offline pack when one has the word, otherwise an installed
online dictionary add-on (`dictionary` type, issue #142); no provider
code or endpoint stays in core and there is no built-in fallback. With
offline dictionary only on (Settings → Dictionary), no outside service is asked for a clicked
word: the pack content and any already-cached translation are what is shown and saved, together
with the dictionary source.

## Add-ons, dictionary packs and saved words

`Plugins`, `DictionaryPacks`, `WordStore`, `AppSettings`, `GoogleAuth` and `BackupService`
are singletons shared by QML and C++: `create()` returns the one `instance()` with C++
ownership, so the QML engine never deletes it. The add-on list comes from the community
registry (not built in); installs and updates download over HTTPS and verify the package
SHA-256 when the add-on's `latest.json` provides one (per-platform `sha256s` are supported
for multi-platform packages). Plugin packages are zip files; entry files must stay inside
the plugin folder, and plugin ids are restricted to a safe character set so an install can
never delete outside its own folder. Dictionary packs are data only: anything but
`pack.json`, `dictionary.db`, `ATTRIBUTION.md`, `README.md` and `LICENSE*` is rejected.

Saved words live in SQLite (`words.sqlite`, shared with watch history). Each word records
the dictionary `source` its meaning came from. Practice reads through one strict
saved-time filter (`day`/`week`/`month`/`all`): Match Game's SQL, Context Recall, Word
List and Stats all use the same range, with no widening to older words. Deleting words is
a single transaction over an exact id list snapshot taken when the dialog opens.

## Threads

| Thread | Runs |
|---|---|
| GUI | QML, `Session`, `MpvItem` properties and mpv events, `MkvTap` signals, translation requests |
| Qt Quick render thread | `MpvItem`'s renderer: mpv's OpenGL rendering |
| mpv's threads | Demuxing, decoding, audio; the stream callbacks run on mpv's demuxer thread |
| `HttpByteSource` worker | One per HTTP stream: the network reply feeding the buffer |
| Scanner | One per opened MKV: `MkvTap::scan` with its own network access manager |

`MkvTap` is shared between the demuxer thread (`feed`), the scanner (`scan`) and the GUI thread
(`cues`), so its state sits behind one mutex. It is held in a `shared_ptr` whose deleter calls
`deleteLater`, so the last owner can be any thread.

## Stable core in main, fast-changing in add-ons

The architecture rule (recorded in issue #96):

> **Stable + core + needed by everyone = main LangPlayer.**
> **Non-core, fast-changing, optional, or big download = add-on.**

Main LangPlayer changes slowly and stays dependable. Anything that can break
or need an update because an outside website, service, tool, model, or data
source changed must be updateable **without a LangPlayer release**: a separate
add-on in its own repository, listed through the registry (never
hardcoded), with one-click install/update/remove for Pro users from the
private signed download (docs/PRO.md), SHA-256 verified.

Decide for every new feature or dependency, in order:

1. Core to playing/studying for every user, and stable (changes rarely, on
   our schedule)? → main.
2. Depends on an outside website/service/tool whose behaviour, API, or terms
   can change at any time? → add-on.
3. Optional, per-language, or a big download most users will not need? →
   add-on, downloaded on demand only.
4. Would an urgent fix otherwise force a whole LangPlayer release? → add-on.
5. If it stays in main, keep the interface to it a small stable contract, so
   the fast-changing part can move out later without breaking users.

When unsure, prefer the add-on: main stays simple for a regular user, and the
add-on can move fast.

Examples: Qt/QML, mpv playback, subtitle parsing and transcript, clickable
words, saved words/Practice, watch history, Settings, backup archive/schedule and Google sign-in (secret in core, short-lived token to the Google backup add-on), Qt system
text-to-speech voices, and the add-on registry machinery are main. Video-source
plugins (sites change often; their tools update weekly), speech-to-text
(Whisper), natural speak voices (Piper — only Qt system voices are in main),
offline dictionary packs, translation providers (the `translate` plugin
type, issues #98/#131), Context AI provider code and backup storage
(Local/Google/cloud, the `backup` plugin type, issue #134) are add-ons, with no
built-in fallback. Add-on feature UI is installed-only (issue #133):
core QML binds the Translate switch/settings, Word help, Make
subtitles and downloaded-voice hints to installed + enabled state, so
they appear/disappear without a restart; manual translation tracks
and Qt voices are core and stay. The manifest JSON schema describes
only simple add-on settings fields, never core UI or player controls.
Online dictionary (#142) and subtitle search (#141) moved out the
same way. AI tutor (#148) and podcast (#149) hosts are installed-only
core screens over separate per-service add-ons; declared add-on
settings live under All settings → Installed plugins (#152), while
the Add-ons tab keeps install/update/remove/on-off and a type
filter (#151).

Pinned versions of the playback libraries and build tools, and how often
they are reviewed, are recorded in [DEPENDENCIES.md](DEPENDENCIES.md).

## Design decisions

**Why Qt Quick and C++?** mpv's render API is C, and the hard parts (rendering, threading, streaming)
want a language that calls it directly. Qt Quick gives a fast GPU-drawn interface, a mature
OpenGL integration that mpv's own documentation uses as its example, Unicode text layout for every
script, and good tools for packaging on all three platforms. A Rust interface toolkit with mpv
bindings was the alternative; its immediate-mode text and its younger mpv bindings would have meant
building more of this from scratch.

**Why a custom stream protocol instead of asking mpv for the subtitles?** mpv only decodes the
subtitle track that is selected, and only around the playhead. Reading the Matroska bytes ourselves
gives every track and the whole transcript, while mpv still downloads the file only once.

**Why not let mpv read HTTP itself?** It can (Settings → Stream engine off), and does for non-MKV
links. But the tap needs to see the bytes, and LangPlayer's HTTP reader adds backpressure and resume
on dropped connections, which helps with flaky home servers.

**Why OpenGL and not Vulkan, Metal or Direct3D?** mpv's render API supports OpenGL and software
rendering. OpenGL works on all three platforms today, and Qt Quick can use it everywhere.

## Pluggable core: capability/provider discovery

Every add-on type is a provider of a capability (`translate`,
`source:<host>`, `word-game:<kind>`, `dictionary:<from>><to>`, …).
`Plugins::providersFor(capability)` returns enabled, Pro-active,
policy-passing providers in preferred → manifest `priority` → install
order; the Preferred add-on picker in Settings persists only plugin ids,
and Automatic preserves the previous choice. Per-plugin state (voice
catalogues, subtitle quota/test, podcast feeds, game rounds, backup
sections) is keyed by plugin id, so two providers of one type never
share or overwrite each other's state. Manifest `capabilities`,
`category`, `modes`, `modelCatalogue`, `replaces`/`variantAliases`, and
`retiredSettings` replace type allowlists and id/name special cases;
unknown types group as Other, never as video sources.

Speech is a contract, not an engine: chunk-mode add-ons (Whisper, legacy
models dual-read) and session-mode add-ons (TinyASR: one process per
generation, cues chunk by chunk, exit afterwards) share the picker,
catalogue, and language-pack surfaces. Install policy: signed Pro
installs run; manually copied unsigned folders do not run in production
builds, and development env overrides (plugin dir, registry, python,
speech binaries) are gated out of production. Pro prices come from the
server account answer with a plain fallback; update metadata tries the
website mirror then the same signed files from the website repository,
with signature verification on both. Languages are data-driven from
QLocale beyond the original list, with full-locale matching.
