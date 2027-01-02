# Changelog

All notable changes are listed here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added

- The online dictionary is now included free for everyone: it installs
  and updates by itself after sign-in, with an on/off switch in
  Settings → Words. Other add-ons, including downloaded dictionaries,
  stay part of Pro.

### Fixed

- Voice downloads are back in Settings: each language your voice add-on
  offers is listed again with Download and Remove. With two voice
  add-ons, each one's Refresh button now checks its own voices.
- Whisper subtitle making works again when TinyASR is also installed:
  generated lines now appear in the player and transcript.
- TinyASR language packs can now be selected by tapping a downloaded
  language; the choice is remembered, mirrored in Settings, and
  defaults to your learning language.
- Switching to another video while subtitles are being made stops the
  old job at once instead of hanging, and no lines from the old video
  appear in the new one.
### Changed

- Settings is split into eight sections: Languages, Watching, Subtitles,
  Words, Practice, Backup, Look, and Help & about. Old links still open
  the right section, and search still finds old names.
- Text across the app uses plain words. Plugins are called add-ons,
  subtitle quality is Fast / Good / Better / Best, and technical reasons
  are no longer shown.
- **Video not playing well?** in Watching holds the less common video
  options. The player no longer shows "hw" and "cache" readings.
- Help & about has **Copy details for support**. It copies the version,
  system, add-ons and recent problems, with keys, email addresses, links,
  file names and home folder paths removed.
- Guide, Something not working? and Contact open the LangPlayer website.
- Add-on settings and downloads are in the section for their job:
  translation in Languages, dictionary and voices in Words, theme
  settings in Look, and subtitle-maker settings in Subtitles. The
  Add-ons list no longer shows a Pro price banner; tapping Install
  without Pro opens the Account page. First setup is unchanged:
  languages, Google sign-in, Pro or Start with free, then the
  four-keys guide.
- tools/check_ui_text.py fails the tests when on-screen text uses a
  banned technical word.

- Podcasts now open on **Top podcasts** from Apple Podcasts
  instead of a built-in list. Search still finds any podcast.

## [0.1.17] - 2027-01-02

### Added

- Every kind of add-on can now have more than one provider installed,
  with a **Preferred add-on** choice in Settings → Installed plugins.
  Automatic keeps the usual choice, and if your preferred add-on is
  removed or switched off, LangPlayer plainly uses the next one.
- A second way to make subtitles: the TinyASR speech add-on downloads
  a small language pack only for the language you pick (94 languages),
  makes subtitles chunk by chunk while the video plays, and uses
  memory only while it is working.

### Changed

- Podcasts now show channels on one side and roomier episode
  cards on the other, with the published date when the feed
  provides one. Opening a
  podcast shows the latest 10 episodes; search still looks deeper.

- First setup is now one step at a time: pick the language you are
  learning, then your own language (both changeable later in
  Settings), sign in with Google, and only then choose Pro or start
  free. If your account already has Pro, you go straight to the
  main screen. A short guide shows the A, S, D and Space keys.
- Add-ons copied in by hand no longer run; add-ons installed through
  LangPlayer keep working as before.

## [0.1.16] - 2027-01-01

### Fixed

- The yearly Pro card now says four months free ($24 instead of $36),
  matching the settled yearly price.
- Signing out while a video is playing now pauses the video, so it
  no longer keeps playing behind the account and welcome screens.
  It stays paused after signing in again until you press play.

### Added

- LangPlayer now starts with a short account setup: choose Free or
  Pro and sign in with Google (internet is needed for this first
  sign-in), then a simple guide you can skip. Free is the core app
  without add-ons and has no computer limit. Every add-on needs
  LangPlayer Pro — $3 a month or $24 a year (four months free), no
  free trial, on up to 3 computers, working offline for up to
  30 days. Add-ons are downloaded privately for Pro accounts; there
  is no install-from-file. If Pro ends, add-ons pause and your
  saved words, history and settings stay safe, and buying Pro again
  turns add-ons back on without reinstalling them.
- Practice → Word List can **Save my words to a file** and **Load
  words from a file**. This stays available after Pro ends, even
  though Local backup pauses with the other add-ons. Loading merges
  with the words already on this computer. A LangPlayer backup
  `.tar` can still be loaded so an earlier export is not trapped.
- The Pro page now manages your subscription and account in plain
  words: see whether Pro renews or is cancelled (and until when),
  cancel Pro (it stays on until the end of the paid period), keep
  Pro to undo a cancellation, open Paddle billing for your payment
  method and invoices, download a copy of your account data, and
  delete your account. Deleting asks you to type your email, and a
  subscription must be cancelled first so you are never charged for
  a deleted account. Saved words and history in the app are never
  touched.

## [0.1.15] - 2026-12-31

### Fixed

- Looking up a new word no longer writes its meaning or translation
  onto a word you saved earlier, and a message like "install a
  translation add-on" is never saved as a word's translation (old
  saved copies of those messages are cleaned up).
- Updating an add-on or dictionary pack is safer: the new version is
  prepared beside the old one and only swapped in when complete, so a
  failed update keeps the working version. Downloads from the add-on
  list must now carry a checksum, and a stalled download times out
  with a plain message instead of leaving buttons stuck.
- Restoring a backup can also bring back your settings and watch
  history: tick "Also restore settings and history" in the restore or
  import dialog. History is merged with this computer's, and sign-in
  and add-on secrets never travel in a backup.
- Quitting while subtitles are being made from speech now waits for
  that work to stop cleanly instead of risking a crash.
- Large downloads use far less memory: speech models, dictionary
  packs and add-ons are now saved to disk as they arrive and checked
  along the way, instead of being held whole in memory first. A
  cancelled or interrupted download leaves nothing half-installed
  behind. Checking for add-on updates also reuses one connection
  instead of opening a fresh one every time, and an add-on that
  floods LangPlayer with output (or hangs) is now stopped together
  with anything it started, with a plain message, instead of being
  able to slow the whole app down.

- LangPlayer starts faster and uses less memory: Practice, Settings
  and the other panels are only built when you first open them, saved
  words are loaded a page at a time instead of all at once, translated
  lines appear as each one arrives instead of waiting for the whole
  batch, and hovering a word no longer reopens the dictionary every
  time the mouse moves.
- The subtitle strip under the video redraws less often while playing,
  and the transcript only rebuilds the lines that actually changed
  when subtitles stream in, so long transcripts stay smooth.
- Your saved words and watch history database is set up the same way
  everywhere now, so saving a word while history is being written can
  no longer fail with a "database is busy" error.
- Add-on keys (like an AI provider key) and your Google sign-in are
  kept in this computer's keychain when one is available — Windows
  Credential Manager, the macOS Keychain, or the Linux keyring. Keys
  stored by older versions move there automatically. If no keychain
  is available they stay in LangPlayer's settings file on this
  computer only, and Settings → Installed plugins says so plainly.
  Either way they never go into a backup file.

### Added

- Checking for updates is safer: LangPlayer now only trusts the
  latest-version information when it carries LangPlayer's own digital
  signature, so changed or fake update information is ignored with a
  plain "could not check" message instead of offering a download.
- Subtitle translation is faster: when the translation add-on supports
  it, LangPlayer sends the current line and the next lines together
  (up to 10) in one request instead of asking line by line, so the
  transcript fills in sooner. Older translation add-ons keep working
  exactly as before, and if a combined request ever fails, LangPlayer
  quietly asks line by line instead.

- Choose who speaks a word in Settings → Dictionary → Pronunciation:
  Computer voice (always there) or Piper voice (shown while the Piper
  add-on is installed and switched on). Download or remove Piper's
  language voices one by one in Settings → Installed plugins, where each
  language shows its size and whether it is downloaded. Speaking a word
  never downloads a voice on its own: if that language is not downloaded
  yet, LangPlayer says so and points to Installed plugins. If Piper is
  removed or switched off, the computer voice speaks and your Piper
  choice is kept.
- Add-ons are simpler to browse, with fewer, plainer groups in
  Settings → Add-ons. Everything subtitle-related sits under one
  **Subtitle** filter and heading — making subtitles from speech
  (Whisper), finding subtitles online (OpenSubtitles and the like), and
  any other subtitle add-on. Context AI, the AI Tutor and the Piper
  voice sit together under **AI**. The online dictionary add-on and the
  offline dictionary packs sit together under **Dictionary**. Podcasts
  sit under **Video sources**. The separate Speech, Subtitle search,
  Context AI, AI Tutor, Voices, Podcasts and offline-dictionary groups
  are gone; the add-ons themselves work exactly as before.

- Glass is a separate data-only theme add-on with a bit opaque
  liquid-glass main background inside the app. Panels, settings and
  dropdown lists stay clearly readable, and video and fullscreen are
  unchanged.
- OpenSubtitles settings (All settings → Installed plugins) now show
  **Downloads left today** beside a **Test connection** button. The
  counter updates after each subtitle download; if the daily limit is
  reached, LangPlayer says so plainly with the reset time instead of
  looking like search is broken. No OpenSubtitles key is asked from
  you: LangPlayer's included key is always used, so that daily limit
  is shared by LangPlayer users, and any key saved by an older version
  is removed and ignored.

### Fixed

- Settings → Look could show Default in the theme picker while a theme
  add-on (such as Tokyo Glass) was actually active. The picker now always
  shows the theme that is really in use.
- The Linux .deb now says it needs Qt 6.8 or newer, so it installs on
  Debian 13 and refuses cleanly on Ubuntu 24.04, whose Qt is too old,
  instead of installing an app that cannot start. On Ubuntu 24.04, use
  the AppImage.
- Glass is now its own theme add-on. If you were using the Glass variant
  of Tokyo Night or Catppuccin and an update removed that variant,
  LangPlayer moves you to the Glass theme when it is installed and
  switched on, or to that theme's first variant otherwise. Dropdown
  lists also stay clearly readable over Glass.

## [0.1.14] - 2026-12-30

### Added

- Theme add-ons: install a theme in Settings → Add-ons → Themes, then
  pick it in Settings → Look. A theme changes colours and font only —
  buttons, icons and layout stay the same, and a theme cannot run code.
  Tokyo Night (Night, Storm, Light and a translucent Glass) and
  Catppuccin (Mocha, Macchiato, Frappe, Latte and Glass) are the first
  themes, each its own add-on. Glass is liquid-glass with a bit more
  opaque background colour, kept clearly readable over bright and dark video. Choosing,
  switching variant, updating, switching off or removing a theme applies
  straight away, with no restart; Default brings back the built-in look.

- Bilingual offline dictionary packs: a pack can give meanings in
  your own language (for example an English word with Bangla
  meanings). When your language matches, that pack is used first for
  hover and click lookups, before a same-language pack.
- Online dictionary meanings now come from an add-on too: install it
  in Settings → Add-ons → Dictionary. Offline dictionary packs still
  work first and on their own; with no online dictionary add-on, no
  online service is asked for a clicked word.
- Add-ons can be filtered by type in Settings → Add-ons, and add-on
  settings now live under All settings → Installed plugins. The
  Add-ons tab keeps only install, update, remove, and on/off.
- New add-on kinds for makers: AI tutor (Practice tab), podcasts
  (home button), and example templates for video sources, subtitle
  sources, and cloud backup. Each service stays its own add-on.

### Changed

- OpenSubtitles is now an add-on, not part of the main app: install it
  in Settings → Add-ons → Subtitle search and "Find subtitles…" appears
  in the subtitle menu, searching and downloading exactly as before.
  An OpenSubtitles change can now be fixed by updating the add-on,
  with no LangPlayer update. Loading a subtitle file from your
  computer always works, with or without the add-on.

## [0.1.13] - 2026-12-30

### Fixed

- Playing a video from Watch history no longer leaves the keyboard in
  the home video link box: Space, A, S, D and the other player shortcuts
  control the video straight away, whether history was opened from home
  or while another video was already playing.
- Backup files no longer include Google sign-in state, so a backup
  cannot carry your Google sign-in to another computer.

### Changed

- The player sound bar is light in light mode, like the other player
  controls. The video size button is now one click to switch between
  Fit, Fill and Original, with just its icon changing — no menu.
- Practice now shows the same small copyright line at the bottom centre
  as the home screen and player.
- In Cinema mode, the three top-bar groups (title, Play/Practice, and
  the right-hand controls) each sit on their own rounded, slightly
  transparent background, so they stay readable over bright video.
  Fullscreen still has no top bar.
- Touchpad swipe and mouse drag now go the other way: left for the
  next subtitle, right for the previous one.
- Translation and Word help are now add-on only: the built-in
  translation and Context providers were removed from the main app, so
  a provider change is fixed by updating the add-on, with no LangPlayer
  update. Install a translation add-on in Settings → Add-ons to
  translate new lines, and the Context AI add-on for word help.
  Updating an add-on takes effect for new lines and words without
  restarting LangPlayer; lines already translated may stay as shown,
  and the dictionary keeps working with no add-on.
- AI settings now belong to the Context AI add-on, not the main app:
  the add-on declares its own service, key, model and prompt settings,
  LangPlayer shows and stores them under Settings → Add-ons (the key
  masked, on this computer only), and an add-on update can change them
  with no LangPlayer update. Settings you already saved move over
  automatically. With no Context AI add-on installed, there are no AI
  settings to fill in.
- Backup is now an add-on too: install Local backup for backups on
  this computer (keeps the latest 5 by default, and Export/Import to
  a file), or Google backup for your Google Drive, in
  Settings → Add-ons → Backup. Other cloud backup add-ons can use the
  same open entry later. The Backup settings page shows only while a
  backup add-on is installed and switched on. Google sign-in stays in
  LangPlayer and the Google backup add-on never sees your sign-in
  secret; existing Google backups stay visible. The old
  bring-your-own Google client option is removed.
- Practice games are now add-ons too: install Match Game or Context
  Recall in Settings → Add-ons → Games, and each installed game gets
  its own Practice tab. Word List and Stats always stay in LangPlayer.
  With no game installed, Practice shows just those two and where to
  install a game. Switching a game off or removing it hides its tab
  straight away, and updating a game takes effect for the next round
  with no LangPlayer update or restart. Other people can make their
  own word games and statistics add-ons from your saved words — a game
  only ever sees the words in your current Practice filter, read-only,
  and LangPlayer keeps the score.
- Add-on features now show only while their add-on is installed and
  switched on: the Translate switch and Translation settings, Word
  help, Make subtitles, and downloaded-voice hints appear when you
  install the add-on and disappear when you switch it off or remove
  it, with no restart. Manual translation subtitle tracks and Load
  translation file always stay, and built-in voices stay listed under
  Settings → Dictionary.

## [0.1.12] - 2026-12-29

### Fixed

- Choosing an auto-generated (or manual) YouTube subtitle or
  translation now shows "Loading subtitles: …" on the player until
  the track arrives or fails, instead of a notice that vanished
  after a moment while the download was still running — a click no
  longer looks like nothing happened. If it cannot load, the warning
  stays up long enough to read. Auto-generated tracks are downloaded
  by the YouTube add-on even when the video was opened before the
  add-on was updated, and picking another track while one is still
  downloading is no longer overridden when the first one arrives.
- Auto-generated YouTube subtitles that YouTube serves directly
  through its caption playlist load directly. Dead auto-translated
  entries YouTube refuses to download (such as Auto-generated
  Bangla on many videos) are hidden from the subtitle and
  translation menus instead of appearing as choices that never
  load; manual subtitles, original auto-generated captions, and
  direct languages such as Spanish and Arabic stay.

## [0.1.11] - 2026-12-29

### Fixed

- YouTube subtitles load again instead of showing "Couldn't load those
  subtitles" with an empty transcript: auto-generated captions, and
  uploaded (manual) subtitles such as English and Arabic, which the
  YouTube add-on now downloads itself when a direct fetch comes back
  empty. Switching between manual and auto-generated subtitles and
  translations in the menus works repeatedly, and J cycles through
  them.
- A subtitle track chosen as the translation now also shows in the
  transcript, under each subtitle line; with no study subtitle picked,
  the transcript shows the translation lines themselves.
- Add-on install status (like "Setting up…") now shows at the bottom of
  Settings beside the Close button, where it is always visible, instead
  of at the end of the add-on list, and clears itself when finished.
- Generate subtitles (local) can start for YouTube/plugin videos:
  its Start button no longer stays off for their separate audio tracks.
- Transcript words are hover-only now (hover shows the meaning);
  clicking a transcript line still seeks. Subtitle words keep both
  hover and click.
- The Auto repeat state now clearly says **Auto ON** or **Auto OFF** in
  the subtitle line, so it is easy to see whether it is on.
- Cinema mode has a transparent top bar over the video. Fullscreen and
  the other layouts are unchanged, and player controls still hide
  themselves after a few seconds as before. New video size switcher
  (icon) in the player controls and Settings → Video: Fit (whole
  picture, default), Fill (crop the edges), or Original size
  (unscaled, centred).
- Windows: add-ons no longer fail with "needs python installed" on a
  computer without Python. If Python is already installed it is used
  as-is; only when it is missing does installing your first add-on
  download Python once (about 11 MB). The LangPlayer download itself
  stays the same size, and nothing is downloaded if you never install
  an add-on.

### Changed

- Touchpad gestures changed: tap pauses or resumes, two-finger tap repeats
  the subtitle, and swipe left/right goes to the previous/next subtitle.
  Double tap toggles fullscreen. Mouse drag left/right also goes to the
  previous/next subtitle; mouse click still pauses or resumes and double
  click toggles fullscreen.

## [0.1.10] - 2026-12-28

### Changed

- Playback on Windows now uses the current official mpv LGPL build
  (0.42) instead of the old 2023 one, so online streams use its newer
  network code with certificate checking on. The Windows download is
  larger because of it. Build tools and libraries are pinned to exact
  verified versions on every platform (docs/DEPENDENCIES.md).

### Added

- Voices: words are spoken by the built-in voices on your computer, listed
  in Settings → Word help, and more voices can be downloaded in
  Settings → Add-ons under **Voices**. When a downloaded voice is installed
  for your study language it speaks first; if it cannot speak, LangPlayer
  falls back to a built-in voice.
- Offline translation and Context AI are separate add-ons too: offline
  translation downloads only the languages you need and then works without
  internet; Context AI explains a word in its line using an AI service you
  choose, and that add-on receives the API key you selected for it.
- Translation add-ons: Settings → Add-ons now has a **Translation** group.
  When a translation add-on is installed, LangPlayer uses it first to
  translate words and subtitle lines, so it can be fixed or updated without
  a LangPlayer update; if it cannot translate, the built-in translator is
  used instead. The online translation add-on sends the word or line online
  to translate it. Offline dictionary packs and translations already shown
  keep working with no add-on installed.

## [0.1.9] - 2026-12-27

### Added

- Touchpad gestures on the video, on by default (Settings → Video to turn
  them off): tap repeats the subtitle, double tap or two-finger tap pauses
  or resumes, swipe left/right goes to the previous/next subtitle,
  two-finger scroll changes volume (up/down) and moves 5 seconds
  (left/right), and pinch enters or leaves fullscreen. Each gesture shows
  a small note in the video. With gestures off, clicking the video pauses
  and double clicking toggles fullscreen, as before.
- The player controls now have separate clean icon buttons for subtitles
  and for translation. Each opens its own menu with a search box, so long
  language lists are easy to filter. Loading a subtitle file, finding one
  online and generating subtitles stay in the subtitle menu; choosing a
  subtitle track as the translation, going back to Automatic, and loading
  a translation file are in the translation menu.

### Changed

- Add-ons now finish setting up right after you install or update them, so
  the first video you open with one starts faster. You will see a plain
  "Setting up …" note while that happens; if it cannot finish, the add-on
  stays installed and setup simply tries again when you first use it.
  Opening a link through an add-on also gets more time before LangPlayer
  gives up, so a slow first try is not cut off early.
- Pausing now shows a small note in the video: "Paused · move mouse away
  to resume" for hover pause, and "Paused · press Space to resume" for
  clicking a word or pausing yourself.
- Settings is cleaner: the All settings / Add-ons switch is now the same
  pill as Play / Practice, with no Settings title above it, a Search
  settings box, grouped sections and plain labels like "I am learning"
  and "My language".
- The prompt template box in Settings now wraps long text inside the box
  with proper padding, instead of overflowing its edge.
- The part-by-part subtitle flow under the video now stands out in both
  themes: the individual parts are darker in the light theme and lighter
  in the dark theme, with the gaps between parts kept.

## [0.1.8] - 2026-12-27

### Added

- Auto repeat: with Auto on (the Auto button, Q, or Settings → Subtitles),
  the same subtitle plays 3, 5, 10, 20 times or keeps repeating — your
  choice in Settings → Subtitles, 10 by default — then the video continues.
  This replaces the old pause-after-each-line behaviour.
- In the player's subtitle menu you can now choose "Use as translation":
  pick any subtitle track or language to show as the translation instead
  of the automatic one. It follows its own timing, the Translate switch
  still turns it on and off, and LangPlayer remembers your choice for
  each video. Choose "Automatic (default)" to go back. You can also load
  a subtitle file directly as the translation.
- Settings → Dictionary has a "Use offline dictionary only" switch. When it
  is on, clicking a word uses only dictionary packs downloaded on this
  computer: no online dictionary, translation or word-help service is
  asked, a translation already shown before is kept, and saving the word
  saves the offline content, that translation and the dictionary source.
  The source is also shown on the word card and in the saved word details.
- Word List can delete saved words: choose the filtered words shown now or
  all words, see the exact count for each, and type "delete" to confirm.
  Cancel removes nothing.

### Changed

- The Saved filter (Today, Week, Month, All) now sits at the top of the
  whole Practice window and applies everywhere: Match Game, Context Recall,
  Word List and Stats only use words saved in the chosen time. Match Game no
  longer fills a round with older words outside the filter.
- Practice screens use cleaner monochrome glass with stronger text contrast
  and more spacing, and fewer borders and separator lines.
- Transcript translations now use the same colour as the translation under
  the current subtitle.
- Hovering a word in the subtitle under the video now pauses and shows its
  offline meaning together; hovering out hides the meaning and resumes.
  Clicking a word still opens the dictionary, playback stays paused while
  it is open, and Space / A / S / D still take priority.

### Fixed

- AppImages can play HTTPS streams, including videos provided by source plugins.
- Watch history now records a link or file when you open it, even if it
  fails to play — typed or pasted links, files from the open dialog, and
  dragged links and files all stay in history so you can retry them.
- Add-on downloads must now come over HTTPS, per-platform add-on packages
  can publish a checksum for each platform, and unsafe plugin ids or entry
  files are refused.

## [0.1.7] - 2026-12-26

### Added

- Videos from source plugins now list every audio track and every
  subtitle language in the player menus, so you can choose. Playback
  starts with the original audio instead of a dubbed track.

### Fixed

- Installed offline dictionaries now show their switch, Update and
  Remove controls in Settings → Add-ons, just like other add-ons.
  Switching a dictionary off keeps it downloaded but stops word
  lookups using it.

- The copyright line at the bottom of the player now sits in the exact
  centre of the window.
- The word details page (opened from the Word List or Context Recall) now
  has a Back button at the top, so you are no longer stuck there.
- Match Game option cards now use the full game area instead of leaving
  empty space below, the four words sit centred in their cards, and the
  game text A-/A+ buttons change only the font size, not the layout.
- Settings dropdowns with plain text options (such as Video → Hardware
  decoding and Default video quality) show their options again instead of
  blank rows.
- Watch history now keeps the newest 200 entries in a database (like the
  word list) instead of the settings file, recording the link or file you
  opened with its file name, or the video title for source-plugin videos.
  Older entries are removed as new ones arrive, and a video that played
  keeps its history entry even if its stream later drops.
- Videos from source plugins recover when the stream drops: the app asks
  the plugin for fresh stream URLs and resumes where playback stopped
  (twice, with a short pause), instead of ending with an error. Brief
  network drops reconnect in place first.

## [0.1.6] - 2026-12-25

### Added

- Watch history popup (H key or the clock icon in the header) with search;
  history now keeps up to 50 entries. Continue watching left the home screen.
- Translate on/off switch in the header, beside the layout switcher.

### Changed

- Play/Practice switcher moved to the centre of the header bar on every
  screen; Study/Native languages moved into Settings, with the translation
  toggle beside them. The start-screen hero block was removed.
- Settings gained a left quick-navigation column of headings; add-on controls
  (enable, update, remove) now sit in line with each installed add-on,
  including dictionary packs, and Install from a file sits beside the
  add-on search bar.
- Translation text is bold and high-contrast in light and dark themes, the
  hover-dictionary tooltip uses inverse colours, and the copyright line now
  also sits in the player footer.

### Fixed

- Match Game definition text stays inside its own box and scrolls there when
  long. Removed the separator line between the subtitle list and the player.
- Google Drive backup: release and Store packages are built with the Google
  sign-in again, so Back up now and Refresh list are enabled when signed in.
  The build now fails if that sign-in is missing instead of shipping
  disabled backup.

## [0.1.5] - 2026-12-25

### Added

- Add-ons list from the community registry: one-click install, search, and
  grouping by type in Settings → Add-ons. Video sources, speech subtitles and
  offline dictionaries (Spanish, English, Bangla, Hindi, Urdu, Japanese,
  German, Chinese, Arabic) are available.
- Play and Practice tabs under the header; Practice is the former Learning
  area. Clean liquid-glass monochrome look, plain dropdowns, header languages
  centred.
- Offline dictionary hover: with a pack enabled, hovering a subtitle word
  instantly shows its meaning without pausing; hover-out hides it. Clicking a
  word works as before.

### Changed

- Completely free: account, server, Premium, coupons and bring-your-own-key
  removed. Google Drive backup only. Settings simplified with plain words,
  icons and info in two tabs (All settings, Add-ons).
- History shows the file name for local and web files, and the title only for
  plugin sources. Weakest-word tab removed; use the Word List filter instead.
- Match Game deals 4 larger, colourful word tiles automatically (picked by
  SQL, widening past the selected saved range when needed), with a Cues
  section beside the game showing the selected word's subtitle lines.
- Game words now shrink to fit their tiles, and a Text A−/A+ control beside
  the Practice language picker sets the game text size (remembered).

### Fixed

- Source-plugin videos (e.g. YouTube) now get their separate audio track:
  it is passed in the `loadfile` options instead of as a property mpv
  silently rejects, so audio plays and Generate subtitles (local) can
  detect and transcribe the track.
- Videos from source plugins play again on newer libmpv (0.38+), whose
  `loadfile` command needs a playlist index before the options.
- Playback errors no longer show the full signed stream URL.
- A failed scheduled backup no longer retries every minute, and failed
  backup archives are cleaned up.

## [0.1.4] - 2026-12-24

### Added

- Closed-source-ready packaging: LGPL media bundle checks (no x264/x265),
  third-party notices and EULA shipped in packages and shown in About.

- Speech add-on: local subtitle generation now runs in the separate Whisper
  plugin instead of inside the app, so the app binary is smaller. Install the
  plugin in Settings → Plugins and choose a model size in Settings → Local ASR.
- Offline dictionary packs: install a data-only dictionary pack in Settings →
  Dictionary; lookups use it first and fall back online. Packs are separate
  downloads, never part of the app binary.
- Check for updates in Settings → About: LangPlayer tells you when a newer version
  is available and opens the download page. Nothing is downloaded automatically.

### Fixed

- Windows and Microsoft Store packages now ship the LGPL media-kit libmpv
  instead of the MSYS2 GPL build, so no x264/x265/dvdnav DLLs are bundled.
  The packaging dependency walk no longer copies the MSYS2 FFmpeg stack that
  `ldd` reports transitively when that package is installed.

- The .deb package now depends on the QtQuick Dialogs and Shapes QML modules, so
  LangPlayer starts on a clean Debian/Ubuntu install.

## [0.1.3] - 2026-12-24

### Added

- Native Linux packages: .deb, .rpm and Arch .pkg.tar.zst, alongside the AppImage.
- Online videos from plugins now start at 720p by default (nearest lower quality if 720p is unavailable, otherwise nearest higher); change it in Settings → Playback.
- Source plugins: install a plugin package in Settings → Plugins to open links from
  a website, with update checks. History shows Local, Web, or the plugin name.

### Fixed

- Online videos now show their real title in the player and in Recent, instead of the
  link's last part ("watch").
- History is written to disk as soon as a video opens, failed opens no longer take a
  Recent slot, and dropping a video together with subtitle files (or dragging a link
  from a browser) now opens the video.

- Moving the pointer from a subtitle word to the dictionary popup no longer resumes the
  video: playback stays paused while the dictionary is open, wherever the pointer goes.
  Space and A/S/D still take priority, closing the dictionary and playing.

## [0.1.2] - 2026-12-23

### Changed

- Release builds now use Qt 6.12.1 (AppImage and macOS; Windows and Linux CI already tracked
  6.12). The macOS build now requires macOS 14.4 or newer, which Qt 6.12 requires.

### Fixed

- The Windows app now opens after install. The bundle was missing `qt.conf`, so Qt could not
  find its QML modules and the app exited silently before showing a window. Startup failures
  are now also written to a log file instead of disappearing.
- The Linux AppImage now bundles CA certificates and uses them when the system certificate
  store is empty, so translation, dictionary, and other HTTPS features work on systems whose
  certificate layout Qt cannot find.

## [0.1.1] - 2026-12-23

### Added

- Bring your own Google client: Settings → Backups can import a Google Cloud
  Desktop app client JSON (or paste client ID + secret) to enable Drive backup
  in builds without a built-in secret, such as the Flathub build. Builds with
  no usable client hide Google sign-in instead of failing at Google; Export /
  Import always works.
- Windows one-click installer (`LangPlayer-<version>-windows-x64-setup.exe`) built with Inno Setup,
  alongside the portable zip.
- Pronunciation in the dictionary popup: a speaker button, and optional auto-play when a word is
  clicked (Settings → Dictionary), spoken with Qt text-to-speech.
- Context AI under each dictionary entry, a local word list (SQLite), a four-pair matching game,
  Google sign-in for the free translation channels, and scheduled Drive backups.
- A Flatpak manifest (`packaging/linux/flatpak.sh`) that bundles mpv, FFmpeg and whisper.cpp.

### Changed

- Dropdowns use the default Qt Quick Controls look again, without the custom flat styling.
- The dictionary stays docked above the subtitle. Shortcuts still close when you press
  <kbd>Space</kbd> / <kbd>A</kbd> / <kbd>S</kbd> / <kbd>D</kbd>.
- The free translators are labeled Channel 1 and Channel 2 and require a Google sign-in.

### Fixed

- Google Drive backup Refresh no longer fails silently: errors are shown with their HTTP status
  and reason, an empty list says so, an expired access token is refreshed and retried once, and
  the macOS bundle now explicitly includes Qt's TLS backend so HTTPS works in the release app.
- The word library now orders words saved within the same millisecond deterministically, newest
  first, instead of leaving their order to SQLite.
- macOS packaging no longer prints ERROR lines about missing SQL client libraries (ODBC,
  PostgreSQL, Mimer) that LangPlayer does not use.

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

[Unreleased]: https://github.com/profile-palash/langplayer-desktop/compare/v0.1.17...HEAD
[0.1.17]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.17
[0.1.16]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.16
[0.1.15]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.15
[0.1.14]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.14
[0.1.13]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.13
[0.1.12]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.12
[0.1.11]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.11
[0.1.10]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.10
[0.1.9]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.9
[0.1.8]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.8
[0.1.7]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.7
[0.1.6]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.6
[0.1.5]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.5
[0.1.4]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.4
[0.1.3]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.3
[0.1.2]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.2
[0.1.1]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.1
[0.1.0]: https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.0

