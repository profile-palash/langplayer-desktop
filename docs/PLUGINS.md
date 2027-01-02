# Building a LangPlayer plugin

A source plugin teaches LangPlayer to open links from one website, a voice
plugin speaks words in one or more languages, a translate plugin
translates a word or a subtitle line, a subtitle-search plugin finds
subtitles on one outside service (OpenSubtitles first), a backup plugin
stores backups (Local, Google, or another cloud), and a theme plugin
changes colours and font only, with no code at all. Each service is its
own plugin — never combine two services into one. LangPlayer core stays
stable; when a site, a voice, or a translation provider changes, only
its plugin needs an update — users install/update the plugin without
waiting for a LangPlayer release. This guide covers source plugins
first, then voice and translate add-ons, dictionary packs and the
speech add-on below.

That is the architecture rule for all of LangPlayer (issue #96, and
[ARCHITECTURE.md](ARCHITECTURE.md#stable-core-in-main-fast-changing-in-add-ons)):
**stable + core + needed by everyone stays in main LangPlayer; non-core,
fast-changing, optional, or big-download functionality is an add-on** in its
own repository, listed through the registry, so it can be fixed and
updated on its own schedule without a LangPlayer release.

This guide is for plugin authors. It describes contract **apiVersion 1**.

## Every type is pluggable: providers, capabilities, preference

Every add-on type works with one **or many** installed providers — speech,
voice, translate, word help (`context`), AI tutor, online dictionary,
subtitle search, video source (per host), podcast, backup, Practice games
(per game kind), and themes. Core never special-cases a plugin id or name:
labels come from your manifest `name`, and selection is generic.

- **Preferred add-on picker.** the matching Settings section lists a
  Preferred add-on choice for every capability with an installed provider
  (for example `translate`, `source:example.com`, `word-game:match`).
  Automatic keeps today's choice: manifest `priority` (lower first), then
  install order. A stored preference is only a plugin id; if that add-on
  is removed or switched off, the next provider is used and the choice is
  kept. Feature UI stays installed-only: no provider, no surface.
- **Fallback.** When the chosen provider fails, core tries the next
  enabled provider for the same job before showing a plain error. That
  means a request (a line to translate, a word to explain) may be sent to
  a second provider you installed if the first one fails; providers must
  still never log or store request text or keys.
- **Capabilities, not type allowlists.** Declare what you can do:
  `"capabilities": ["setup", "downloadableVoices"]` (or an object of
  booleans). Known capabilities include `setup`, `downloadableVoices`,
  `downloadableModels`, `quota`, `testConnection`, `authProvider`,
  `batchTranslate`, `hideUndirectTranslated`, `pluginSubtitleDownload`,
  and `directPlaylist`. A manifest that declares capabilities is taken at
  its word; old manifests without them get type defaults for one release.
  Setup after install runs only for add-ons declaring `setup`.
  `voice-catalogue` means the same as `downloadableVoices`, and
  `model-catalogue` the same as `downloadableModels`.
- **Category.** `"category": "video|subtitle|translation|dictionary|ai|
  games|themes|backup|other"` (or your own word) decides the Add-ons
  filter/group. Unknown types land in Other or their own group, never
  under Video sources. `dictionary-pack` is the registry spelling of the
  dictionary-pack kind; online dictionary add-ons use type `dictionary`.
- **Modes.** Tutor/context-style add-ons declare
  `"modes": [{"id": "chat", "label": "Chat"}]`; core renders those labels
  and sends the chosen `id`. Old tutor add-ons default to
  chat/grammar/correction.
- **Replaces / aliases / retired settings.** A successor add-on may declare
  `"replaces": ["old-id"]`; a theme may declare `variantAliases` mapping an
  old variant to `{pluginId, variant}` so a stored choice moves across.
  `"retiredSettings": ["apiKey"]` deletes that stored setting/secret on
  refresh — use it when an update stops asking for a key.
- **Model catalogue.** Any add-on may declare
  `"modelCatalogue": [{"id","label","file","url","sha256","sizeBytes",
  "languages","maxVersion"}]`, or the same list as
  `{"models": [...]}`; `size` works as well as `sizeBytes`. URLs must be
  HTTPS with a SHA-256; core's generic installer streams, verifies, and
  stores files under `plugin-data/<id>/models/`, with Download/Remove in
  the matching Settings section (speech models are under Make subtitles instead). An
  item without its own `url` and `file` is left to the add-on and gets no
  row.
- **Install policy.** Add-ons installed through LangPlayer (signed Pro
  download) carry a signed marker and run. A folder copied in by hand is
  unsigned and **does not run in production builds**; it is listed with a
  plain explanation and can be removed. Development builds may run
  unsigned add-ons for testing; the override is ignored in production.
- **Languages.** Declare `"languages": ["en", "pt-BR"]` with full locales
  where they matter. Core routes translate/dictionary by language pair,
  voice by exact locale first, and sends `nativeLang` to dictionary
  add-ons. An empty list means "claims all languages" and loses to a
  provider that names the language.

## How it works

1. The user opens a link. If an enabled plugin claims the link's host,
   LangPlayer runs that plugin as a separate process.
2. LangPlayer sends one JSON request on the plugin's **stdin**:

   ```json
   { "action": "resolve", "url": "https://example.com/watch/123", "qualityHeight": 720 }
   ```

   `qualityHeight` is `0` for Auto/best, or a height the user picked
   (e.g. `720`; LangPlayer's default quality setting is 720p). For a
   non-zero height, return that exact height when available, otherwise
   the nearest lower height, or the nearest higher height if none is
   lower, and report the chosen stream's real `height`. LangPlayer asks
   again when the user changes quality, so stream URLs may be short-lived.
3. The plugin prints **one JSON object** on **stdout** and exits:

   ```json
   {
     "title": "The video title",
     "durationSeconds": 596,
     "qualities": [
       { "label": "1080p", "height": 1080 },
       { "label": "720p", "height": 720 }
     ],
     "streams": [
       { "kind": "video", "url": "https://cdn.example.com/v720.mp4", "height": 720,
         "headers": { "Referer": "https://example.com/" } },
       { "kind": "audio", "url": "https://cdn.example.com/a.m4a", "language": "en" }
     ],
     "subtitles": [
       { "language": "en", "label": "English", "url": "https://cdn.example.com/en.srt",
         "format": "srt", "auto": false },
       { "language": "es", "label": "Spanish (auto)", "url": "https://cdn.example.com/es.vtt",
         "format": "vtt", "auto": true }
     ]
   }
   ```

   On failure, print an error object instead (still exit normally):

   ```json
   { "error": "message", "message": "This video needs a login." }
   ```

   The `message` is shown to the user as-is: one simple sentence.

Right after your plugin is installed or updated in Settings → Add-ons,
LangPlayer also runs it once with a setup request, so first playback does
not pay for one-time preparation:

```json
{ "action": "setup" }
```

Prepare whatever you need, print `{ "ok": true }`, and exit. You have
**five minutes**; LangPlayer shows a plain "Setting up …" status while
you run. Setup failure is never fatal: the plugin stays installed, the
user is told setup will finish on first use, and your first `resolve`
should simply retry the preparation. Your setup output is not shown to
the user, so keep tool names and other internals out of anything you
would not want on screen anyway. Plugins that do not know the `setup`
action should answer with the error object above; LangPlayer treats that
the same as any other setup failure. Voice and translate plugins get the same setup run
(see below); the speech add-on has no setup step.

When the user picks a subtitle track marked `impersonate`, or a direct
fetch of a track comes back empty, LangPlayer runs your plugin again
with:

```json
{ "action": "subtitle", "url": "https://www.youtube.com/watch?v=…",
  "language": "en", "auto": false, "translated": false }
```

Download that one track (uploaded when `auto` is false, auto-generated
when true) and print its text:

```json
{ "ok": true, "text": "1\n00:00:01,000 --> 00:00:02,000\nHello\n",
  "format": "srt", "language": "en", "auto": false }
```

You have **120 seconds**. On failure print the error object with one
plain sentence. Plugins that do not know the `subtitle` action simply
answer with the error object; LangPlayer then shows its usual
"Couldn't load those subtitles" message, exactly as before.

An auto-generated track the site translated on demand from its
original auto captions (for example YouTube's Auto-generated Bangla
from English) should carry `"translated": true` and
`"sourceLanguage": "en"` (the original language) on its subtitle
entry, and the subtitle request then carries `"translated": true`.
That on-demand translated download can be refused even though the
original auto captions work. If the track also has an HLS caption
playlist entry, return that URL: its segments are served directly
in that language, and the entry stays in the menus. If a translated
track has no such direct playlist — its caption URL only names a
translation target (`tlang`) — do not return it: LangPlayer hides
those dead entries instead of offering menu choices that never
load, including entries from older plugins detected from the
caption URL. This is a direct metadata marker only; never probe or
download every subtitle entry to test whether it is dead. Manual
tracks and original auto-generated captions are always returned.
Hiding is for now and reversible: if a direct on-demand translated
subtitle stream becomes available later, those entries should be
returned again.

## Contract rules

- `title` is required and becomes the player and history name. Never return
  a URL fragment like `watch`.
- `streams[].kind` is `video`, `audio`, or `video+audio`. Return the streams
  for the requested quality: one video (or combined) stream, plus a separate
  audio stream if the video stream has no sound. URLs must be plain
  http(s) URLs a media player can open. Put any required request headers in
  `headers` (e.g. `Referer`, `User-Agent`).
- `qualities` lists every height the video offers, best first. LangPlayer
  shows Auto plus these in the quality menu. Omit it (or return one entry)
  when there is only one quality.
- `subtitles[].format` is `srt`, `vtt`, or `ass`. `language` is a language
  code (`en`, `es`, `pt-BR`…). Set `auto: true` for auto-generated captions.
  LangPlayer prefers an uploaded subtitle in the user's learning language,
  then auto-generated, then others — return every loadable track you
  found and let LangPlayer choose (dead tlang-only translated entries
  above are the exception). Return URLs; LangPlayer downloads the chosen track
  itself. Exception: if a track's URL only works when your plugin
  downloads it (for example it needs browser impersonation, and a plain
  fetch returns an empty body), set `"impersonate": true` on that
  subtitle entry and answer the subtitle request below. LangPlayer also
  asks the plugin as a fallback when a direct subtitle fetch comes back
  empty, so implementing it makes every track more reliable.
- Answer a `resolve` within **180 seconds** (setup gets five minutes, above)
  and keep stdout under **8 MB**. Print nothing else to stdout (logs go to
  stderr). Aim to answer far sooner: the long limit only covers a plugin
  that needs several attempts, or a first use that retries setup.
- Your plugin only ever receives the link the user opened (a voice plugin
  only the word to speak and its language; a translate plugin only the word
  or line to translate and its source/target languages). It never receives
  the user's library, saved words, or account data.

## Package layout

```
my-plugin/
  plugin.json   manifest (required)
  main.py       entry file (name/type from the manifest)
  README.md     optional, for your repo/users
```

`plugin.json`:

```json
{
  "id": "org.example.mysite",
  "name": "MySite",
  "version": "1.0.0",
  "apiVersion": 1,
  "author": "Your name",
  "homepage": "https://example.com/my-plugin",
  "hosts": ["mysite.example", "*.mysite.example"],
  "entry": { "type": "python", "file": "main.py" },
  "permissions": ["network"],
  "updateUrl": "https://example.com/my-plugin/latest.json"
}
```

- `id`: stable, unique, reverse-domain style, using only lowercase letters, digits,
  `.`, `_` and `-` (starting with a letter or digit). Changing it makes a new plugin.
  Unsafe ids are refused, because the id names the plugin's folder.
- `name`: shown in Settings and as the history source label. Keep it short.
- `version`: your own semantic version. Bump it for every release.
- `apiVersion`: the contract version. LangPlayer refuses plugins built for a
  different API version.
- `hosts`: exact hosts, or `*.example.com` for subdomains (not the bare
  domain — list both if you want both). Voice, translate and speech add-ons
  use `"hosts": []`.
- `type`: omit it (or use `"source"`) for a source plugin, `"voice"` for a
  voice add-on, `"translate"` for a translate add-on, `"context"` for a
  Context AI add-on, `"backup"` for a backup add-on, `"speech"` for the
  speech add-on.
- `languages`: voice and translate add-ons — for a voice, the language codes
  it can speak, e.g. `["en", "es"]`; for a translator, the codes it can
  translate between (both the source and the target must be named). Base
  codes are compared, so `"en"` also covers `en-US`. Omit it (or use
  `["*"]`) to claim every language; an add-on naming the language(s) is
  preferred over a claim-everything one.
- `shortcuts`: optional list of keyboard shortcuts this add-on adds while it is installed and switched on. Each item is `{"key": "P", "action": "openPodcasts", "label": "Podcasts"}`. LangPlayer registers the key, shows it in the keyboard shortcut list, and runs the named action. The shortcut is removed when the add-on is removed or switched off. It does not fire while typing, and it is ignored when the key is already a built-in app shortcut or another add-on already claimed it. `openPodcasts` opens the Podcasts dialog, and closes it if that dialog is already open. An action the app does not know is ignored.
- `entry.type`: `python` (Python 3), `node` (system Node), or
  `executable` (a program file in the package, run directly). `entry.file`
  must be a path inside the package. LangPlayer bundles no interpreter, so
  the app download does not grow for add-on users: a usable system Python
  is used as-is and nothing is downloaded, and only on Windows with no
  Python installed does installing (or first using) a Python add-on
  download the pinned official embeddable runtime once (about 11 MB,
  SHA-256 verified, into app data). That runtime is standard-library
  only — no pip and no site-packages — so ship any extra code inside
  your package. If Node is missing, the user gets a simple message.
- `permissions`: declare what you use — `network`, `run-external-tool`
  (you run another program the user installed), `cookies` (you ask the user
  for their cookies). These are shown to the user in the add-on list.
- `updateUrl`: optional; enables the Update button (see Publishing).

## Example plugin (Python)

```python
#!/usr/bin/env python3
import json, sys, urllib.request

def main():
    request = json.load(sys.stdin)
    if request.get("action") == "setup":
        # One-time preparation after install/update, if you need any.
        print(json.dumps({"ok": True}))
        return
    url = request["url"]
    height = request.get("qualityHeight", 0)
    # ... fetch the page / call the site's API, find streams + subtitles ...
    print(json.dumps({
        "title": "…",
        "qualities": [{"label": "720p", "height": 720}],
        "streams": [{"kind": "video+audio", "url": "https://…/video.mp4", "height": 720}],
        "subtitles": [{"language": "en", "label": "English",
                       "url": "https://…/en.srt", "format": "srt", "auto": False}],
    }))

if __name__ == "__main__":
    main()
```

Handle errors by printing `{"error": "message", "message": "…"}` — never a
traceback on stdout.

## Testing your plugin

1. Test the contract directly:

   ```sh
   echo '{"action":"resolve","url":"https://mysite.example/watch/123","qualityHeight":720}' \
     | python3 main.py
   ```

   Check the title, streams, qualities and subtitles, and the error case
   (bad link, missing tool, login wall). Also check setup:
   `echo '{"action":"setup"}' | python3 main.py` should print `{"ok": true}`.
2. Package it (below) and install it through the Pro private signed
   download in a sandbox build (docs/PRO.md; there is no
   install-from-file for users), open a link from your site, and check playback,
   quality switching, subtitles, and the history entry (title + your plugin
   name as the source label).
3. Test with the tool/interpreter missing, if you depend on one: the user
   should see one clear sentence, not a crash.

## Packaging

Zip the package files at the zip root (or inside one top folder):

```sh
zip -r my-plugin.zip plugin.json main.py README.md
```

Users install add-ons from Settings → **Add-ons** with LangPlayer Pro.
Packages are delivered by the private signed download (docs/PRO.md);
there is no install-from-file and no community plugin upload. The
add-on's declared permissions are shown in the list after installing.

## Publishing and updates

Official add-ons are published to the private Pro download service
(docs/PRO.md): the account server returns a short-lived signed
download, and LangPlayer verifies the package signature and SHA-256
before installing. Manifest `updateUrl` / `latest.json` public links
are no longer fetched. The public registry entry still provides the
name, help text, type and languages for the Add-ons list; only
`official: true` entries are listed, and example/template entries
are not shown.

A voice or translate add-on's registry entry is a normal plugin entry with
its type and languages named, so Settings can list it under **AI** (the
voice add-on sits with Context AI and the AI Tutor) or **Translation**
(a translate entry uses `"type": "translate"`). The Add-ons filter groups
are user-facing only and merge related types under one plain name —
**Subtitle** (speech, subtitle-search and any other subtitle type),
**AI** (context, ai-tutor, voice), **Dictionary** (the online dictionary
add-on and offline dictionary packs together) and **Video sources**
(video sources and podcasts) — while every internal type and contract
below stays separate and unchanged:

```json
{
  "id": "org.example.voice-en",
  "name": "Example English Voice",
  "help": "Speaks English words.",
  "author": "Your name",
  "kind": "plugin",
  "type": "voice",
  "languages": ["en"],
  "official": false,
  "latestUrl": "https://example.com/voice-en/latest.json"
}
```

## Security rules

Plugins run as the user, like any program they install. LangPlayer warns
users to only install plugins from people they trust. As an author:

- **Never bundle or download other programs** (tools, binaries) inside your
  plugin or at runtime. If you need an external tool, use the copy the user
  installed themselves and declare `run-external-tool`. If it is missing,
  return a simple install message.
- **No silent anything**: no background daemons, no auto-updating yourself,
  no phoning home except the requests needed to resolve the user's link.
- **Cookies/login**: only with the `cookies` permission declared, and only
  cookies the user gives you themselves. Never read browser cookie stores.
- **Least data**: you receive one link (for a voice, one word and its
  language; for a translator, one word or line and its languages). An
  online translator necessarily sends that word or line to its provider —
  say so plainly in your registry `help` text. Do not collect or send any
  other user data.
- LangPlayer strips secret-looking environment variables before running your
  plugin and runs it in its own folder with a timeout — do not rely on
  environment secrets or on writing outside your plugin folder (use a cache
  folder inside it if you must).
- Respect the site's terms and the law in the user's country. A plugin that
  breaks them can be removed from any curated listing.

## Versioning and compatibility

- `apiVersion` only changes when the contract breaks. Plugins for
  apiVersion 1 keep working across LangPlayer releases that support it.
- Additive contract fields may appear; ignore fields you do not know, and
  LangPlayer ignores extra fields you return.

## Voice add-ons

A voice add-on speaks a word when the user taps a word's speaker button (or
auto-play speaks a clicked word). Who speaks is the user's choice in
**Settings → Words → Say the word aloud**: **Computer voice** (the built-in
voices on the computer, always offered) or **Piper voice** (offered only
while a voice add-on is installed and switched on). No voice engine or
voice model is ever bundled in LangPlayer.

- Computer voice chosen: LangPlayer uses its built-in text-to-speech only
  and never runs your add-on.
- Piper voice chosen and your add-on is installed and switched on:
  LangPlayer asks it to speak (20-second limit). If it fails, crashes,
  answers without `ok`, or takes too long, the user sees one plain error
  pointing at **the matching Settings section** — the computer voice does
  not silently cover for it, so the user learns the downloaded voice needs
  attention. Keep diagnostics on stderr; your message is only used to tell
  "not downloaded yet" apart from other failures (include the word
  "download" in that message).
- Piper voice chosen but the add-on was removed or switched off: the
  computer voice speaks instead, and the Piper choice is kept for when the
  add-on returns.

Manifest: `"type": "voice"`, `"hosts": []`, and the languages you speak:

```json
{
  "id": "org.example.voice-en",
  "name": "Example English Voice",
  "version": "1.0.0",
  "apiVersion": 1,
  "author": "Your name",
  "type": "voice",
  "hosts": [],
  "languages": ["en"],
  "entry": { "type": "python", "file": "main.py" },
  "permissions": [],
  "updateUrl": "https://example.com/voice-en/latest.json"
}
```

For each word, LangPlayer runs your entry file and sends one JSON request
on stdin. `lang` is the base language code (`es` for `es-MX`):

```json
{ "action": "speak", "text": "hola", "lang": "es" }
```

Speak the text out loud — through the computer's speakers, finishing before
you answer — then print one JSON object on stdout and exit:

```json
{ "ok": true }
```

On failure, print the usual error object instead (still exit normally):

```json
{ "error": "speak", "message": "This voice is not ready yet." }
```

### Downloadable language voices (status / download / remove)

A voice add-on whose voices are per-language downloads (Piper) also
answers three more actions. LangPlayer shows one row per language under
**the matching Settings section** for the enabled voice add-on, with the
size in MB, whether it is downloaded, and a Download or Remove button.
Nothing is downloaded until the user taps Download there: `speak` must
**never** download a voice on its own. If the language voice is not
downloaded, `speak` answers an error whose message contains the word
"download" (for example `"The Spanish voice is not downloaded yet."`), and
LangPlayer tells the user to download it in the matching Settings section.

`{ "action": "status" }` — list every language voice you offer. This runs
when Settings opens and after each download/remove, so keep it a quick
local check with no network:

```json
{ "ok": true,
  "languages": [
    { "code": "en", "name": "English", "sizeBytes": 63201234, "downloaded": true },
    { "code": "es", "name": "Spanish", "sizeBytes": 61234567, "downloaded": false }
  ] }
```

`code` is the base language code `speak` will receive, `name` is shown to
the user, `sizeBytes` is the download size shown in MB, and `downloaded`
says whether that voice is ready to speak now. LangPlayer keeps only sane
rows (plain language codes, capped counts and sizes) and ignores extra
fields.

`{ "action": "download", "lang": "es" }` — download that one language
voice (and, on first use, the small program that plays it) from the
official download links named in your repository, checksum-verified, into
your own plugin folder. The user asked for this download, so it gets a
generous **10 minutes**. Answer `{ "ok": true }` when the voice is ready,
or the error object; LangPlayer refreshes the list either way and shows
one plain result message.

`{ "action": "remove", "lang": "es" }` — delete that language voice's
files (2-minute limit), then answer `{ "ok": true }` or the error object.
Removing a voice that is not downloaded should still answer `ok`.

Right after install or update, LangPlayer also sends `{ "action": "setup" }`
with the same five-minute budget as source plugins. Prepare your program
there if you must, but do **not** download language voices in setup —
voices download only from the user's own tap above. Print `{ "ok": true }`
and exit; setup failure is not fatal. A voice with nothing to prepare may
answer setup with the error object.

Test the contract directly, then package and install it like a source
plugin (above), choose the Piper voice in Settings → Words, download a
language voice there, and
tap a word's speaker button:

```sh
echo '{"action":"status"}' | python3 main.py
echo '{"action":"download","lang":"es"}' | python3 main.py
echo '{"action":"speak","text":"hola","lang":"es"}' | python3 main.py
echo '{"action":"remove","lang":"es"}' | python3 main.py
echo '{"action":"setup"}' | python3 main.py
```

A voice plugin only ever receives the word to speak and its language (plus
the language code for download/remove). The security rules above apply,
with one narrow exception: a user-requested `download` may fetch the voice
files (and the small program that plays them) from the official download
links named in your repository, checksum-verified, into your own plugin
folder — never bundled in LangPlayer itself. No daemons (answer and exit —
an idle voice must use no memory), and no phoning home.

## Translate add-ons

A translate add-on translates a clicked word and subtitle lines. Online
translation providers change behaviour, limits, terms and endpoints without
notice, so their code lives in the add-on, not in LangPlayer: a provider fix
ships as an add-on update, with no LangPlayer release. Translation is
add-on only — there is no built-in provider. When an enabled translate
plugin covers the language pair, LangPlayer asks it, one word or line per
run — or, for subtitle lookahead, up to 10 lines in one run when the
add-on declares batch support (below). If it fails, crashes, answers
without `ok`/text, or takes longer than **30 seconds** (45 for a batch),
the user sees one plain failure message; with no enabled
add-on for the pair, one plain install message. The offline dictionary
packs and translations already shown keep working either way. A translate
add-on owns its service choice; if it needs settings, it declares them
(see "Add-on settings" below).
Updating the add-on takes effect for new words/lines without restarting
LangPlayer; translations already shown may stay cached. Your error message
is not shown, so keep diagnostics on stderr.

Manifest: `"type": "translate"`, `"hosts": []`, and the languages you can
translate between (omit `languages`, or use `["*"]`, for every language):

```json
{
  "id": "org.example.translate",
  "name": "Example Translator",
  "version": "1.0.0",
  "apiVersion": 1,
  "author": "Your name",
  "type": "translate",
  "hosts": [],
  "entry": { "type": "python", "file": "main.py" },
  "permissions": ["network"],
  "updateUrl": "https://example.com/translate/latest.json"
}
```

For each word or line, LangPlayer runs your entry file and sends one JSON
request on stdin. `source` and `target` are language codes as LangPlayer
uses them (`en`, `bn`, `pt-BR`, …):

```json
{ "action": "translate", "text": "Hello, how are you?", "source": "en", "target": "bn" }
```

Print one JSON object on stdout and exit:

```json
{ "ok": true, "text": "…" }
```

On failure, print the usual error object instead (still exit normally) and
LangPlayer shows one plain failure message (your message is not shown):

```json
{ "error": "translate", "message": "Translation is not available right now." }
```

Optional batch translation: declare `"batchTranslate": true` in the
manifest and LangPlayer may send subtitle lookahead lines together
(up to 10 lines, 8,000 characters total) in one run:

```json
{ "action": "translateMany", "texts": ["Hello", "Good night"], "source": "en", "target": "bn" }
```

Answer with exactly the same count, in the same order, every entry
non-empty:

```json
{ "ok": true, "texts": ["…", "…"] }
```

Any other answer — wrong count, an empty entry, an error, a timeout —
makes LangPlayer quietly ask the same lines one by one with the normal
`translate` action, so batch support can never lose a translation.
Add-ons without `batchTranslate` keep the one-line contract unchanged.
Only declare it when your provider can truly keep the lines aligned;
the official online add-on does this with one Google request and a
marker between lines, accepted only when it splits back into the same
count.

Never return a provider's warning or quota text as if it were the
translation — treat it as a failure. Right after install or update,
LangPlayer also sends `{ "action": "setup" }` with the same five-minute
budget as source plugins; an add-on with nothing to prepare may answer
`{ "ok": true }` at once. Setup failure is not fatal.

Test the contract directly, then package and install it like a source
plugin (above), click a word, and watch a subtitle line translate:

```sh
echo '{"action":"translate","text":"hello","source":"en","target":"es"}' | python3 main.py
echo '{"action":"setup"}' | python3 main.py
```

An online translate add-on sends the word or line to its provider over
HTTPS, with a timeout, and nothing else; say that in your registry `help`
text so users can choose. An offline translate add-on downloads only the
language pair the user needs, shows the size before downloading, and works
offline after that. The security rules above apply: no daemons (translate
and exit — an idle add-on must use no memory), and no phoning home beyond
the translation request itself. The official online add-on lives in its own
repository: `langplayer-plugin-translate`.

## Word help (context) add-ons

Separate from translation: a context add-on explains a clicked word in its
subtitle lines, using an outside AI service of its own choosing. Manifest
`"type": "context"`, `"hosts": []`, permissions `["network"]`. Word help
is add-on only — there is no built-in Context provider and no AI settings
in LangPlayer itself. Declare your service/key/model/prompt fields as
add-on settings (below); LangPlayer shows them under the matching Settings section, stores them on the user's computer, and passes
them as request `settings`. Word help UI shows only while a context
add-on is installed and enabled. Request:
`{"action":"explain","word":...,"lines":[...],"studyLang":...,"nativeLang":...,"settings":{...}}`
— never store or log a key from `settings`. Answer
`{"ok":true,"text":...}`. Setup `{"action":"setup"}` may answer
`{"ok":true}`. Official add-on: `langplayer-plugin-context`. Offline
translation is a separate translate add-on
(`langplayer-plugin-translate-offline`); the engines do not share code.

## Add-on settings

Any add-on may declare settings in its manifest. LangPlayer renders them
in the matching Settings section, stores values per add-on on
the user's computer (kept across update/remove/reinstall), and passes
them on every request as `"settings": {key: value, ...}` with your
defaults applied. Core does not know what the fields mean, so choices and
defaults can change in an add-on update with no LangPlayer release:

```json
"settings": [
  { "key": "provider", "label": "AI service", "type": "choice",
    "default": "gemini",
    "options": [{ "value": "gemini", "label": "Google Gemini" },
                { "value": "openai", "label": "OpenAI-compatible" }] },
  { "key": "apiKey", "label": "API key", "type": "password", "default": "",
    "help": "Stored on this computer only." },
  { "key": "prompt", "label": "Prompt", "type": "textarea",
    "default": "Explain '{word}'..." }
]
```

Field types (schema v2): `text`, `password`, `textarea`, `choice` (with
`options`), `switch`, `number`, `slider`, `file`, `folder`, and `url`.
Validation: `required`, `min`/`max`/`step`, `pattern`, `maxLength`;
an invalid value is refused and the old value stays. A choice field may
declare `"optionsAction": true`: core asks
`{"action":"options","key":"..."}` and renders the returned
`options: [{value,label}]`. `"visibleWhen": {"key": "...", "equals": "..."}`
shows a field only while another field has that value. Password values
never enter the QML model — only whether one is saved — and submitting an
empty password keeps the saved secret. `label`, `help` and `placeholder`
are plain words for regular users. Keys start with a letter and use
letters, digits, `-` or `_`; at most 20 fields. Invalid fields are dropped. Settings show only while the
add-on is installed and enabled. The schema describes settings fields
only — never core screens or player controls, which stay fixed QML in
main. Add-on feature UI in main (Translate switch, Word help, Make
subtitles, downloaded-voice hints, Practice game tabs) likewise shows
only while the matching add-on is installed and enabled.

## Backup add-ons

A backup add-on only stores/retrieves the backup archive LangPlayer
makes; it never sees the word database directly and never decides
what is inside. Core makes/restores the archive safely, runs the
schedule, renders simple settings fields, and shows the Backup page
only while a backup add-on is installed and enabled. Official
add-ons: Local backup (folder on this computer, keeps the latest 5
by default, Export/Import to a file) and Google backup (hidden Drive
app folder). Community cloud backup add-ons use the same open entry:
registry kind `plugin`, type `backup`, listed under **Backup**.

Manifest: `"type": "backup"`, `"hosts": []`. Optional `"auth": "<name>"`
declares an auth provider capability. Core mints a short-lived token only
for providers core itself signs in to (`"google"`; the client secret
stays compiled in core and the add-on must never log or store the token).
Any other auth name keeps its own credentials in its declared settings;
core names it as request `authProvider` and never retries it with a
Google token. `"fileExport": true` means the add-on can export/import a
chosen file, like Local backup. Each backup provider is listed and
scheduled separately; the preferred backup is the scheduled one.

Requests (one JSON on stdin, one JSON answer on stdout; generic
`settings` ride along):

```json
{ "action": "backup", "archivePath": "...", "name": "langplayer-backup-20261230T000000Z.tar", "settings": {} }
{ "ok": true, "id": "...", "name": "langplayer-backup-20261230T000000Z.tar", "size": 123 }
{ "action": "list", "settings": {} }
{ "ok": true, "backups": [{ "id": "...", "name": "...", "size": 123, "when": "2026-12-30T00:00:00Z" }] }
{ "action": "download", "id": "...", "archivePath": "...", "settings": {} }
{ "ok": true }
{ "action": "delete", "id": "...", "settings": {} }
{ "action": "export", "archivePath": "...", "path": "/chosen/file.tar", "settings": {} }
{ "action": "import", "path": "/chosen/file.tar", "archivePath": "...", "settings": {} }
{ "action": "status", "settings": {} }
{ "ok": true, "label": "..." }
```

List newest first; core shows the latest 200. Failures are
`{ "ok": false, "error": "...", "message": "plain words" }`. A Google
add-on answering `error: "unauthorized"` gets one retry with a
force-refreshed token. Only ever delete your own
`langplayer-backup-<stamp>.tar` backups, and only after the new
backup is safely stored and listed. Password settings are masked,
stored per add-on on this computer, and never in a backup archive.

## Subtitle search add-ons

Each outside subtitle service is its own add-on (manifest
`"type": "subtitle-search"`, `"hosts": []`); never combine two
services into one plugin. In Settings → Add-ons it is listed under the
one user-facing **Subtitle** filter and heading, together with the
speech add-on (making subtitles from speech) and any other
subtitle-related add-on type; the internal types stay separate.
Official add-on: OpenSubtitles
(`langplayer-plugin-opensubtitles`). Core keeps the stable parts:
the search dialog, validating and capping results, parsing the
downloaded subtitle text, and applying it to the player. Manual
subtitle file load is core and always works with no add-on. The
"Find subtitles…" entry in the subtitle menu shows only while a
subtitle-search add-on is installed and enabled; removing or
disabling it hides the entry and closes the dialog without
restarting. If several are installed, core uses the first enabled
one and titles the dialog with its name.

Requests (generic `settings` ride along, see "Add-on settings"):

```json
{ "action": "setup" }
{ "action": "search", "query": "Movie 2020", "language": "en", "settings": { } }
{ "action": "download", "id": "12345", "name": "Movie 2020.srt", "settings": { } }
{ "action": "test", "settings": { } }
```

Search answers:

```json
{ "ok": true, "results": [
  { "id": "12345", "name": "Movie 2020.srt", "language": "en",
    "downloads": 1234, "trusted": true, "hearingImpaired": false,
    "hd": true } ] }
```

`id` is opaque to core — return whatever your service needs to find
the file again (at most 200 characters). Core shows at most 100
results, drops rows without an id or name, and caps every field.
Download answers `{ "ok": true, "name": "Movie 2020.srt",
"text": "<subtitle file text>" }`; core refuses text over 4M
characters or text that parses to no cues, and keeps only a plain
file name. Failures are `{ "ok": false, "error": "...",
"message": "plain words" }` — say plainly when a daily limit or a
key is the problem. Search is killed after 45 s, download after
90 s. A download answer (or a quota refusal) may also carry
`"quota": { "remaining": 17, "used": 3, "resetTimeUtc": "..." }`;
core keeps the last known counter and shows "Downloads left today"
beside **Test connection** in the matching Settings section, so a
daily-limit refusal is plain and never looks like broken search. The
`test` action checks the service without using a download
and answers `{ "ok": true, "message": "Connected..." }`; it cannot
refresh the counter when the service only reports it on downloads.
The add-on is re-looked-up for every request, so an updated
add-on is used for the next search without restarting. The official
OpenSubtitles add-on asks the user for no key: its included LangPlayer
app key is always used, so its daily download limit is shared by
LangPlayer users, and core deletes any own key stored by an older
version. Another subtitle service that truly needs a user key declares
it as a `password` setting (masked, stored per add-on on this
computer, never in backups) — never in core.

## Word-game add-ons (Practice games)

Each Practice game is an add-on; LangPlayer is the host. Core keeps the
Practice screens, the saved-word filter, scoring and result recording,
and renders every game with the same standard UI — a game never ships
QML/HTML and never touches the word database. It only receives a
read-only copy of the words in the user's current Practice filter
(saved-time range + language, at most 200 words) and returns one round.
Official add-ons: Match Game (`langplayer-plugin-game-match`) and
Context Recall (`langplayer-plugin-game-context-recall`); a community
template with choices/input/statistics modes is
`langplayer-plugin-game-example`. Registry: kind `plugin`, type
`word-game`, listed under **Games**. An installed+enabled game gets a
Practice tab; disabling/removing hides it and clears its live round,
with no restart. With no game installed, Practice shows only Word List
and Stats plus where to install a game. Updating a game takes effect
for the next round.

Manifest: `"type": "word-game"`, `"hosts": []`, no permissions, plus
game metadata. `kind` is one of `match`, `recall`, `choices`, `input`,
`statistics`; `tab` is the Practice tab label. Declare settings like
any add-on (above); they ride along as request `settings`.

```json
{
  "id": "org.example.word-game",
  "name": "Example Game",
  "version": "1.0.0",
  "apiVersion": 1,
  "author": "Your name",
  "type": "word-game",
  "hosts": [],
  "game": { "kind": "choices", "tab": "Example Game",
            "description": "What the game does, in plain words." },
  "settings": [
    { "key": "mode", "label": "Mode", "type": "choice", "default": "choices",
      "options": [{ "value": "choices", "label": "Choices" },
                  { "value": "input", "label": "Type the word" },
                  { "value": "statistics", "label": "Statistics" }] }
  ],
  "entry": { "type": "python", "file": "main.py" },
  "permissions": [],
  "updateUrl": "https://example.com/word-game/latest.json"
}
```

One JSON request on stdin per round, one JSON answer on stdout, then
exit (15 second budget; no daemon, no network, no file writes):

```json
{ "action": "round", "game": "choices",
  "filter": { "range": "all", "language": "en" },
  "avoidIds": [12, 30],
  "words": [{ "id": 7, "word": "serendipity",
              "cues": ["", "", "the sentence it was saved from", "", ""],
              "dictDefinition": "...", "aiContextDefinition": "...",
              "translation": "...", "ipa": "...", "language": "en",
              "status": "learning", "correctCount": 2, "wrongCount": 1,
              "consecutiveCorrect": 1, "savedAt": "2026-12-30T00:00:00Z" }],
  "settings": { "mode": "choices" } }
```

`avoidIds` are the previous round's words — prefer others when the pool
allows. Answer shapes by kind (core validates and caps every field;
ids must come from the sent words):

```json
{ "ok": true, "kind": "match",
  "pairs": [{ "id": 7, "word": "...", "meaning": "...",
              "source": "ai", "cue": "..." }] }
{ "ok": true, "kind": "recall",
  "cards": [{ "id": 7, "choices": [{ "id": 7, "text": "...", "correct": true },
                                   { "id": 9, "text": "...", "correct": false }] }] }
{ "ok": true, "kind": "choices", "wordId": 7,
  "question": "What does ... mean?", "cue": "...",
  "choices": [{ "id": "a", "text": "..." }, { "id": "b", "text": "..." }],
  "answerId": "a", "explanation": "..." }
{ "ok": true, "kind": "input", "wordId": 7,
  "question": "Type the word for: ...", "cue": "...",
  "answers": ["serendipity"] }
{ "ok": true, "kind": "statistics", "title": "Your words",
  "rows": [{ "label": "Saved words", "value": "42", "detail": "" }] }
```

Match needs exactly 4 pairs with unique meanings (`source` is `ai` or
`dictionary`); recall 1–20 cards with 2–6 choices each and exactly one
correct choice whose id is the card id; choices 2–8 options; input
1–10 accepted answers (core checks case/space-insensitively);
statistics 1–50 rows. A `choices`/`input`/`statistics` add-on may
switch among those three shapes by setting; `match`/`recall` add-ons
must answer their own kind. When the filtered pool is too small, answer
`{ "ok": false, "error": "not-enough-words", "message": "plain words" }`
and LangPlayer shows your message. Core records the result (attempts,
correct, streak, score) for the round's word — games never write
results themselves. Setup `{ "action": "setup" }` may answer
`{ "ok": true }` at once.

Test the contract directly, then package and install it like a source
plugin (above) and open Practice:

```sh
echo '{"action":"round","game":"choices","words":[],"settings":{}}' | python3 main.py
echo '{"action":"setup"}' | python3 main.py
```

## Theme add-ons (colours and font only)

A theme is a separate add-on per theme (official: Tokyo Night and
Catppuccin, each in its own repository). It is **data only**: colours and
one font file. There is no entry file and core never runs anything for a
theme — no setup run, no requests, no QML/HTML, no database. A theme also
cannot replace icons: there is no icon field or icon file in the
contract, and packages holding code, markup, or image/icon files are
refused at install. Layout, icon shapes, and corner radius stay core;
existing icons simply take the theme colours where they already use them.

Registry: kind `plugin`, type `theme`, listed under **Themes**, with
`minAppVersion` set to the first LangPlayer release with theme support.
Installed and switched-on themes appear in **Settings → Look → Theme
add-on** (Default is always an option; with no theme installed there is
no picker at all). Choosing a theme, switching its variant, updating it,
switching it off, or removing it applies at once without restarting;
removing or disabling the active theme returns to the Default look. While
a theme is active its variant decides dark or light, so the
Light/Dark/System choice is paused until Default is chosen again.

Manifest: `"type": "theme"`, `"hosts": []`, no permissions, no `entry`,
plus a `theme` object. Variants (at most 8) each declare `id`, `label`,
`mode` (`dark` or `light`, matching the background), and `colors`.
Declare the variant choice as a normal generic choice setting with key
`variant`, so it shows both in Look and under the add-on's own row, and
switching it re-applies immediately:

```json
{
  "id": "org.example.theme",
  "name": "Example Theme",
  "version": "1.0.0",
  "apiVersion": 1,
  "author": "Your name",
  "type": "theme",
  "hosts": [],
  "permissions": [],
  "settings": [
    { "key": "variant", "label": "Variant", "type": "choice", "default": "night",
      "options": [{ "value": "night", "label": "Night" },
                  { "value": "light", "label": "Light" }] }
  ],
  "theme": {
    "font": { "family": "Example Sans", "file": "fonts/ExampleSans.ttf" },
    "variants": [
      { "id": "night", "label": "Night", "mode": "dark",
        "colors": { "bg": "#1a1b26", "panel": "#24283b", "text": "#c0caf5",
                    "muted": "#9aa5ce", "accent": "#7aa2f7",
                    "translation": "#ff9e64" } }
    ]
  },
  "updateUrl": "https://example.com/theme/latest.json"
}
```

A variant may declare `"glass": true` for a liquid-glass look: its
surfaces (`panel`, `panel2`, `raised`, `activeRow`, `border`) may then be
translucent `#AARRGGBB` (alpha at least 35%), and core makes the main
background itself a bit opaque liquid glass: a subtle tinted gradient
and highlight from the theme colours, with no image or wash shapes.
Still colours only — no layout, shape, or icon change, and the existing icons are only tinted.

Glass is also its own official theme add-on (`org.langplayer.theme.glass`).
Tokyo Night and Catppuccin no longer carry a Glass variant: if a user's
active theme is one of those, their stored variant is `glass`, and an
update removed that variant, LangPlayer moves them to the Glass theme when
it is installed and switched on, and otherwise resets their variant to the
theme's first variant. The stored variant is reset either way, so choosing
Tokyo Night or Catppuccin again later does not migrate a second time. This
runs whenever the installed set changes (install, update, enable, disable,
remove), with no restart. Dropdown lists stay near-opaque (at least 96%
alpha) over a Glass theme, with the selected and hovered rows clearly
marked, so they stay readable over any background.

Colour tokens (any subset; missing tokens keep the built-in colour for
that mode): `bg`, `panel`, `panel2`, `raised`, `border`, `cyan`, `green`,
`accent`, `amber`, `red`, `text`, `muted`, `activeRow`, `overlayText`,
`overlayMuted`, `cueSegment`, `cueActive`, `hoverWash`, `glass`,
`glassStrong`, `cinemaPill`, `translation`, `translationOverlay`,
`tooltipBg`, `tooltipText`. Values are plain hex: `#RRGGBB`, or
`#AARRGGBB` for the translucent tokens (`cueSegment`, `hoverWash`,
`glass`, `glassStrong`, `cinemaPill`, and glass-variant surfaces).
Unknown tokens are dropped.

Readability is checked, not trusted. Main `text` must reach 4.5:1
contrast against `bg` and every surface (`panel`, `panel2`, `activeRow`,
composited over `bg` and, for glass, over the accent-tinted backdrop
wash) or the variant is refused; the `cinemaPill` must keep `text` at
4:1 composited over both a white frame and a black one, or it falls
back to the built-in readable pill;
`muted` needs 3.5:1, `accent`/`translation`/`cueActive` 3:1, and
`cyan`/`green`/`amber`/`red` 2.5:1 against both. Subtitle overlay
colours are checked against black (they sit on the dark video gradient):
`overlayText` 4.5:1, `overlayMuted` 3.5:1, `translationOverlay` 3:1.
`tooltipBg`/`tooltipText` must come as a pair at 4.5:1. A colour that is
malformed or below its bar is dropped on its own and the built-in colour
for that part shows instead, so a theme can never make text unreadable.

The font is optional. `file` must be one `.ttf`/`.otf` (1 KiB–8 MiB)
inside the add-on folder — no `..`, no symlink escape — and the package
must carry the font's licence (for example `FONT-LICENSE.txt`). Ship an
open-licensed font from its official source and state its size in your
README. The theme font carries the interface and subtitles; scripts it
lacks (for example Bangla) fall back to a system font, and numbers and
timecodes keep the system mono font so they stay aligned. A bad font is
dropped and the normal font stays; colours still apply.

Package contents are an allowlist: `plugin.json`, the font file, and
`README`/`CHANGELOG`/`LICENSE`/`NOTICE`/`COPYING` text or Markdown files
(at most 32 files, 16 MiB total, manifest at most 256 KiB). Anything
else — code, executables, QML/HTML, images, icons — refuses the whole
package before a file is written. Updates use the same `latest.json`
(`version`, `downloadUrl`, `sha256`) as other add-ons and apply without
restarting.

## Dictionary packs (data only)

Dictionary packs are separate downloads, never bundled in the app binary, and
contain no code. Install one in Settings → Add-ons, or from a file in
Settings → Words. Word lookups use an installed pack for the study
language first and ask an installed online dictionary add-on when the word is not
in the pack — unless the user turns on **Use offline dictionary only**, in
which case no online service is asked for a clicked word at all.

A `.lpdpack` file is a zip containing only `pack.json`, `dictionary.db`
(SQLite table `entries(word, phonetic, entries_json)`), and `ATTRIBUTION.md`
(plus optional `README.md`/`LICENSE*`). Packages containing code or other
files are rejected. `pack.json` fields: `apiVersion` (1), `id`, `name`,
`language`, `version`, `author`, `source`, `license`, `attribution`,
`updateUrl`, `entryCount`, and optional `definitionLanguage` for a
bilingual pack (`language` is the headword/study language,
`definitionLanguage` the language of the meanings, e.g. `en` headwords
with `bn` meanings). Lookups prefer an installed pack whose
`definitionLanguage` matches the user's own language, then a
same-language pack. The update URL serves `latest.json`
(`version`, `downloadUrl`, `sha256`); updates are user-initiated and
checksum-verified, like source plugins.

Build a pack from Wiktextract/kaikki.org JSONL with
`tools/build_dictionary_pack.py`. Wiktionary-derived data is CC BY-SA:
attribution is required and the pack itself must stay shareable under the
same licence. FreeDict licences vary per dictionary — check the specific
dictionary before shipping a pack from it and record its licence and
attribution in the manifest.

## Speech add-ons (make subtitles)

Local subtitle generation runs in a separate speech add-on, not in the app
binary. Manifest: `"type": "speech"`, `"hosts": []`, an `entry`, plus
`"speechEngine": "<word>"` and `"sessionMode": "chunk"|"session"`. The
manifest entry is the contract; core has no fixed list of engines. With
two speech add-ons installed the user picks in Settings → Subtitles
or in the Generate subtitles dialog; the choice persists.

- **Chunk mode** (Whisper): core runs the entry per audio chunk:
  `--model <model file> --language <code|auto> --offset <seconds>
  --pcm <float32le 16 kHz mono file>`, printing
  `{"cues":[{"start":s,"end":s,"text":"..."}]}` (times include the
  offset). Models come from the add-on's declared `modelCatalogue`;
  legacy Whisper manifests without one keep the built-in catalogue, and
  models already in the old `models/whisper/` folder are dual-read —
  never force a re-download.
- **Session mode** (TinyASR): one process per generation. Core sends JSON
  lines on stdin (`{"action":"start","language":...,"dataDir":...}`,
  then one `{"action":"chunk","pcm":"<file>","offset":s}` per chunk as
  audio is extracted) and the add-on answers one JSON line per chunk with
  its cues, so subtitles appear chunk by chunk while the video plays.
  `{"action":"done"}` or EOF ends the process: the model is in RAM only
  while subtitles are being made, and nothing stays running afterwards.
  Language packs are managed with `--action status|download|remove
  --lang <code> --data-dir <plugin-data/<id>>`; status answers
  `{"ok":true,"count":94,"languages":[{"code","name","sizeBytes",
  "downloaded","alsoIncludes":[...]}]}`. Packs newer than the add-on
  build understands stay hidden. Downloads are HTTPS + SHA-256 verified
  by the add-on, stored on disk, and removable; nothing is bundled.

Make subtitles UI shows only while a speech add-on is installed and
enabled, listed under the Subtitle filter in Add-ons.

## Online dictionary add-ons (#142)

`"type": "dictionary"`, `"hosts": []`, optional `"languages"`. One
provider per add-on, never combined. Core routes by language pair (study language → the user's language) and sends
`{"action":"lookup","word":"...","lang":"en","nativeLang":"bn","settings":{...}}`; the
add-on answers `{"ok":true,"phonetic":"...","source":"...",
"entries":[{"pos":"noun","definitions":["..."],"examples":["..."]}]}`.
Core caps entries/definitions/examples and renders the same word popup;
offline packs are asked first and keep working with no add-on. There is
no built-in online dictionary fallback. The official add-on is
`langplayer-plugin-dictionary-online`.

## Video, subtitle, and cloud backup examples (#145–#147)

Each video source, subtitle source, and backup provider is its own
separate plugin, repository, and registry entry — never combine two
services in one add-on. New video sources use the source contract
above; core only plays plain http/https stream/subtitle URLs and an
allowlisted set of headers (`User-Agent`, `Referer`, `Origin`,
`Accept`, `Accept-Language`, `Cookie`), dropping anything else.
New subtitle sources use the subtitle-search contract; new cloud
backup providers use the backup contract and only ever store/retrieve
the core-made archive. Template repositories:
`langplayer-plugin-source-example`,
`langplayer-plugin-subtitle-example`, and
`langplayer-plugin-backup-webdav-example`.

## AI tutor add-ons (#148)

`"type": "ai-tutor"`, `"hosts": []`. Provider, key, model, and prompt
are declared settings owned by the add-on. Core sends
`{"action":"tutor","mode":"<declared mode id>","text":"...",
"history":[...],"studyLang":"...","nativeLang":"...","settings":{...}}`
(history capped) and the add-on answers
`{"ok":true,"text":"...","choices":[]}`. Core shows the plain text in
the Practice **AI Tutor** tab, which appears only while an ai-tutor
add-on is installed and enabled. No plugin UI, no database access.
Template: `langplayer-plugin-ai-tutor-example`.

## Podcast add-ons (#149)

`"type": "podcast"`, `"hosts": []`. Each podcast source/service is
its own add-on — never combine sources. An add-on may offer a
built-in list of common feeds: core first sends `{"action":"feeds"}`
and the add-on answers `{"ok":true,"feeds":[{"id":"send7",
"name":"...","description":"...","language":"en",
"category":"Learn English"}]}` (capped at 24, no addresses); the
dialog shows them as one-tap choices plus **My own feed**. With several
podcast add-ons installed, feeds from all of them are merged and each
feed id is namespaced `pluginId:feedId` (the add-on still receives its
bare `feedId`); the provider name shows beside the feed. Core
then sends `{"action":"search","feedId":"send7","query":"...",
"language":"en","settings":{...}}` (`feedId":"custom"` means the
user's own feed from settings; add-ons without `feeds` keep working
with only My own feed)
(`language` is the language being learned, so the add-on can pick
that language's timed transcript); the add-on
answers `{"ok":true,"episodes":[{"id":"...","title":"...",
"description":"...","audioUrl":"https://...","subtitleUrl":"https://...",
"duration":3723}]}` with `duration` in seconds as a number
(0 when unknown) and `subtitleUrl` only for timed subtitles
(WebVTT/SRT), never an HTML/JSON transcript page. Core validates/caps episodes, only plain
http/https audio/subtitle URLs reach the player, and the Podcasts
button/dialog appear only while a podcast add-on is installed and
enabled. Template: `langplayer-plugin-podcast-rss` (built-in common podcasts + your own RSS feed).

## Settings locations and plain labels

Settings is split into job sections: Languages, Watching, Subtitles,
Words, Practice, Backup, Look and Help & about. An add-on's own settings
appear in the section for its job, chosen by its type, or by its category
when the type is unknown. An unknown type with an unknown category goes
to **Other add-ons**. The Add-ons tab uses the same groups: Videos &
podcasts, Subtitles, Translation, Words & voices, Practice, Look, Backup
and Other.

Write labels and messages for people who are learning a language:

- Use short sentences and common words. Say what happened, then what to do.
- Say **add-on**, or name the job. Do not say plugin, provider, pack or package.
- Do not show technical reasons. LangPlayer keeps them for **Copy details for support**.
- Do not write "word(s)". Write "Saved words: 12".

