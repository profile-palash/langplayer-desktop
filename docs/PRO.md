# LangPlayer Pro — desktop client contract

Settled model: free core, every add-on is Pro, $3/month or $24/year via
Paddle on all platforms (yearly is four months free: $24 instead of
$36), Google login only, Free has no computer limit, Pro max 3
computers, at most 3 self-service computer removals per rolling 30
days (support can reset), 30 days offline, no trial, no
grandfathering, admin codes are one-time, email-matched, 6 months.
A failed renewal keeps Pro for 7 extra days so payment can be
updated; a cancelled or refunded subscription gets none of those
days. No community plugin upload, no install-from-file, no
example/template add-ons in the list.

This document is the contract the desktop client (`src/proservice.cpp`)
implements, aligned locally with the account server
(`langplayer-server`, branch `monetization-server-local`) on
2026-12-31: same endpoints, field names, token payload, device-limit
flow, plugin signature string/key and error shape on both sides,
proven by the server proof script, `tst_pro` fake-server contract
test, and a local sandbox end-to-end run with throwaway keys.
Nothing here changes the live server by itself; nothing is deployed.

## Onboarding account gate (#207)

First open shows only onboarding, one step at a time with big
buttons and plain words (#241): the language you are learning
(popular grid with Bangla among them, plus search), then your own
language (both changeable later in Settings), then Google sign-in
(only account type; internet required for this first sign-in; name
and email only are saved). An account that already owns Pro, and
existing signed-in users, go straight to the main screen. A
new/Free account then sees Pro big with **Start with free** small
below it; choosing Pro shows monthly and yearly side by side
(yearly focused, "4 months free"), **I have a code** and
**I paid — check again**, with Start with free still available.
After Start free, or Pro paid/code used, a short A/S/D/Space guide
shows with Skip and Start. An account that already owns Pro is
never downgraded or trapped by the first click: clicking Free with
device room turns Pro on here by itself (the account answer
registers this computer and carries the entitlement); clicking Pro
with no device room goes through the guide into the free core,
add-ons paused, and the Account page lists the 3 computers with
Remove — removing one (or a later Refresh once a slot is free)
registers this computer and Pro starts. Only a Pro choice on an
account that does not own Pro yet stays on the checkout/code step.
Choice and guide-done state persist locally
(`pro/accountChoice`, `pro/guideDone`, `pro/onboardingStarted`,
`pro/languagesChosen`, `pro/planChosen`), so quitting mid-flow
resumes correctly. Users already signed in when this shipped are
marked guide-done and never see onboarding. Signing out later
brings back the Google sign-in gate (pausing any playing video)
but not the language screens or the guide. Free accounts use the
free core; every add-on still needs Pro. The account server saves
the Google name and email (no picture or other profile data; admin
can list name + email). Free accounts have no computer limit and
no computer list/management; a Free computer is not registered as
a Pro slot. Videos, subtitles, saved words and history are not
sent.

## What is gated

Every add-on run, install and update: video sources, podcast,
subtitle search, speech/Whisper (including model download and
transcription), translation (online/offline), dictionary (online
add-on and offline packs), Context AI / AI Tutor, Piper voice
(including voice downloads), word games, themes, and Local/Google
backup. The central choke points are `Plugins::runPlugin`,
`Plugins::installFromRegistry` / `checkUpdate`,
`DictionaryPacks::lookup` / `installPack` / `checkUpdate`, and
`AsrEngine::runWhisper` / `downloadModel` / `generate`; feature UI
follows the same availability checks, so locked add-ons simply have
no surface. Installed add-ons stay listed as Paused and can be
removed; switching one on, changing its settings, or updating it
needs Pro.

Never gated: local/URL playback, subtitles the user adds themselves
(manual subtitle files/tracks), transcript, saved words, word list,
history, core Practice/Stats, computer voice, settings, and removing
add-ons or speech models. Expiry pauses add-ons only; no user data is
deleted or locked.

## Server URL

Default `https://account.palashh.com.bd`. In dev/sandbox builds only,
override with `LANGPLAYER_ACCOUNT_URL` or the `pro/serverUrl` setting
for sandbox/local testing: https anywhere, http only on
localhost/127.0.0.1/::1. Production builds ignore both and talk only
to `https://account.palashh.com.bd`; they also refuse Paddle sandbox
checkout URLs (`sandbox-*.paddle.com`, `?env=sandbox`) and plain-http
add-on download links.

## Endpoints the client calls

All JSON. Authenticated calls send `Authorization: Bearer
<session_token>` plus `X-LangPlayer-Device-Id/-Name` and
`X-LangPlayer-Platform` headers.

| Call | Body | Success answer |
| --- | --- | --- |
| `POST /api/google/exchange` | `{code, redirect_uri, code_verifier, device:{id,name,platform}}` | account answer (below) |
| `GET /api/me` | — | account answer |
| `POST /api/checkout` | `{plan:"monthly"\|"yearly"}` | `{checkout_url}` https on `*.paddle.com` or our `langplayer.palashh.com.bd/checkout.html` |
| `POST /api/redeem` | `{code}` | account answer; server checks one-time, email match, 6 months |
| `POST /api/devices/remove` | `{device_id}` | account answer |
| `POST /api/subscription/cancel` | — | subscription summary + `message`; cancels at period end via Paddle first |
| `POST /api/subscription/resume` | — | subscription summary + `message`; undoes a scheduled cancellation |
| `POST /api/subscription/manage` | — | `{manage_url}` fresh one-time Paddle billing link |
| `GET /api/account/export` | — | everything the server holds about the account, saved as JSON |
| `POST /api/account/delete` | `{confirm_email}` | `{deleted, message}`; refused while a subscription would renew |
| `POST /api/logout` | — | any 2xx (best effort; local sign-out happens regardless) |
| `POST /api/plugins/download` | `{id, kind, platform}` | `{version, download_url, sha256, signature}` |

Account answer: `{signed_in, account_plan:"free"|"pro", entitlement_paused, device_limit, name, email, pro, pro_until, pro_until_unix,
session_token, entitlement_token, device_registered,
device_limit_applies, devices:[{id,name,platform,last_seen,current}],
devices_used, devices_max, device_removals:{device_removals_used_30d, device_removals_max_30d, device_removal_next_allowed_at}, subscription:{has_subscription, status,
plan, pro, pro_until, current_period_end, cancel_at_period_end,
scheduled_cancel_at, can_cancel, can_resume, manageable, note}}`.
The subscription summary is plain state only (no Paddle ids); the
Pro page shows it as the "Your subscription" card (plan, the
server's plain `note`, Keep Pro / Manage billing / Cancel Pro as
`can_resume`/`manageable`/`can_cancel` allow) and persists the last
summary so the card is right before the first refresh. A code-only
Pro has `has_subscription:false` — nothing renews, nothing to
cancel. Cancel asks first ("Pro stays on until …"), then
`POST /api/subscription/cancel`; the server asks Paddle first and
only mirrors on success, so a refusal (paused, payments not live)
shows its plain message and changes nothing locally. Resume is
"Keep Pro". Manage billing mints a fresh one-time Paddle portal
link per tap, opened in the browser and never stored; the client
only opens https links on `paddle.com`/`*.paddle.com` (no sandbox
host in production builds). A failed renewal keeps Pro for 7 extra
days so the payment can be updated (Manage billing); cancelled and
refunded accounts get no extra days. The 7-day payment rule is the
settled product rule; this client still shows the server's plain
subscription `note` and follows `pro` / `pro_until`.
The "Your account" card downloads
`GET /api/account/export` to a JSON file the user chooses (words,
history and settings live in the app, not in that file) and deletes
the account via `POST /api/account/delete` after the user types
their email; deletion is refused while a subscription would still
renew (the dialog says to cancel first), and on success the local
account, entitlement and subscription state are cleared and the
account gate returns, with local words/history/settings untouched.
A pending device-limit session may still use subscription
(cancel/resume/manage), account export, logout, `GET /api/me` and
device removal; checkout/redeem/plugin download answer 409
`device_limit` and account deletion stays guarded. Only 401 drops
the session — a 409 `device_limit` is a plain pause with
`account_plan:"pro"` and `entitlement_paused:true`, never a sign-out
or an onboarding lock. Free/expired: `device_limit_applies:false`,
`devices:[]`, and the client clears any stored list. (`licence_token`/`token`/`device_id` are server-side
legacy aliases; the client also accepts them). `entitlement_token`
is null when Pro is inactive or this computer is not registered.
When an answer says `pro:false` or `device_registered:false` with no
token, the client deletes its stored entitlement at once, so a
refund, expiry or computer removal takes effect on the next refresh
instead of lingering to the offline cap. No answer (offline) keeps
the signed token. Each account answer carries a fresh
`session_token` (30-day, device-bound); the client stores the newest.

Device limit (Pro only): Free/expired accounts sign in on any number
of computers. When Pro starts by payment refresh or code redeem, this
computer claims one of the 3 slots; if 3 old Pro computers remain, it
becomes pending instead of silently getting entitlement. When a 4th
Pro computer signs in, the server answers
HTTP 409 with the account answer plus `error:"device_limit"`, a
plain `message`, the 3-computer list, a limited pending
`session_token` and **no** entitlement. That pending session can
only `GET /api/me`, `POST /api/devices/remove` and `POST
/api/logout`; checkout/redeem/plugin download answer the same 409.
The Settings Pro page lists the 3 computers with Remove buttons
(onboarding itself never locks a pending computer out of the free
core; see the account gate above). Removing one registers this computer immediately and
returns a full account answer with entitlement; `GET /api/me`
likewise finishes sign-in once a slot is free. Nobody can remove the
computer they are using, Free/expired removal is refused, and removing
a computer revokes that computer's Pro session. If Pro ends while
pending, the account becomes Free, the pending screen/list disappears,
and local words/history/settings stay safe; old slots count again on
renewal. `POST /api/logout` revokes the session
server-side (jti denylist); local sign-out happens regardless.

Owning Pro vs Pro unlocked here are separate: `subscriptionActive`
(has_subscription with status active/trialing/past_due, including
cancel-at-period-end until `current_period_end`; paused/canceled/
refunded/none and an active row whose period already ended do not
count) drives the Pro page owned state — YOUR PRO badge, no pricing,
payment note or code card, Manage/Cancel/Keep Pro as the summary
allows, and a plain "tap Refresh" note when the licence has not
verified on this computer. Only the verified licence unlocks
add-ons. Checkout and code redeem are guarded locally the same way
(never sell/stack Pro twice), and a server
`409 {error:"already_subscribed", subscription:{…summary…}}` (the
summary may also be sent bare) is shown plainly and refreshes the
local subscription state.

After browser checkout, returning to the app or opening
Settings/Add-ons quietly re-checks entitlement (`refreshIfNeeded`,
throttled, only when Pro may just have been paid for), so paid state
activates without a manual Refresh. An Add-ons Install click without
a verified licence but signed in likewise refreshes first, in place:
active installs there, device-limit goes to the Pro page computers,
still-Free goes to the Pro page with the plain locked status.

Errors are always `{error:"<stable slug>", message:"<plain text>"}`.
The client shows `message` (capped) and branches on the slug/status:
only HTTP 401 drops the session ("sign in again"); a 403 such as
`code_email_mismatch` or `pro_required` is a plain refusal and
never signs the user out. Checkout failures (including
`payments_not_live` before Paddle is wired) show the server
message; a successful checkout URL must be https on
`paddle.com`/`*.paddle.com` or exactly our Paddle.js page
`langplayer.palashh.com.bd/checkout.html` (checked on both sides;
Paddle's default payment link points there).

Google sign-in is loopback PKCE with scope `openid email profile` (name + email only) — no
Drive scope, no offline access for Pro. The server exchanges the code
with its own Google client secret and must verify the email is
verified; the Google access token is not returned to the client.
The server's `GOOGLE_CLIENT_ID` must be the same Desktop-app client
the app sends (the published client id in `src/googleauth.cpp`), or
Google rejects the code exchange. (Google Drive backup keeps its
separate core sign-in.)

## Entitlement token (offline licence)

`<base64url(payload)>.<base64url(signature)>`, Ed25519 signature over
the payload segment bytes, verified against the licence public key
built into the app (pinned `LANGPLAYER_PRO_PUBLIC_KEYS_HEX` list;
see Keys below). The payload carries the signing key's `kid`.
Payload:

```json
{"v":1,"sub":"<account id>","email":"user@example.com","plan":"pro",
 "device_id":"<this computer>","iat":1700000000,
 "exp":1702592000,"pro_until":1715552000}
```

Client rules: signature must verify; `plan` is `pro`; email present;
`device_id` must equal this computer's stored id; `iat` not in the
future (5-minute skew). Offline access ends at
`min(exp, iat + 30 days, pro_until)` — the cap is applied by the
client, not trusted from the token, so neither a long `exp` nor
editing the local date extends access past the signed dates. A
last-seen timestamp stops winding the clock back after use. Session
and entitlement tokens are stored in the OS keychain when available
(plain settings fallback, as with other secrets, #188).

## Private signed add-on downloads

Install and update both use `POST /api/plugins/download`. The server
checks the session, Pro status and device, then returns a
short-lived download URL (https; localhost http only against a local
sandbox server), the package `sha256`, its `version`, and
`signature`: base64url Ed25519 over the UTF-8 string
`"<id>\n<version>\n<sha256-lowercase>"`, made with the plugin signing
key — separate from the licence key and from the update-signing key
(pinned `LANGPLAYER_PLUGIN_PUBLIC_KEYS_HEX` list; the answer
carries the signing key's `kid`). The client
verifies the signature before downloading and the SHA-256 while
downloading; a missing/bad signature or checksum installs nothing.
Manifest `updateUrl` and public registry `latestUrl` links are no
longer fetched. The public registry is still read for names and
descriptions so the locked list can be shown, and only
`official:true` entries are listed.

Dictionary packs use the same endpoint with `kind:"dictionary"` and
the registry pack id. The server catalog entry must be
`kind:"dictionary"` for a pack; every other registry kind
(`plugin`, `theme`, `speech`, …) matches a non-dictionary catalog
entry. `platform` is lowercase (`linux`/`windows`/`macos`); a
catalog entry with a specific platform only serves that platform,
empty/`all` serves every platform. The returned `download_url` is
absolute, one-time and short-lived (5 minutes); the server
re-checks Pro and that the computer is still registered when the
file is fetched, so a refund/removal between request and download
stops the download. An update check that finds no newer version
simply lets its link expire unused.

## Keys, production gate, sandbox builds, rotation

Private halves live only on the account server
(`LICENCE_SIGNING_KEY` and the separate `PLUGIN_SIGNING_KEY`, base64
32-byte seeds; `PUBLIC_BASE_URL` sets the absolute download-link
origin in production). Public halves are **pinned in
`CMakeLists.txt`** (`LANGPLAYER_PRO_PUBLIC_KEYS_HEX` /
`LANGPLAYER_PLUGIN_PUBLIC_KEYS_HEX`, semicolon-separated lists,
current key first), like the update-signing key — never supplied by
CI variables, the command line, or the environment. The server
exposes both public keys, including hex forms and kids, at
`GET /api/licence/public-key`; compare those hex values against the
pinned lists before a release.

**Fail-closed production gate.** Every packaging entry point
(AppImage, .deb/.rpm/pacman, macOS, Windows/MSIX, PKGBUILD) passes
`-DLANGPLAYER_PRODUCTION_BUILD=ON`. A production configure refuses
to proceed when a pinned list is empty, contains a known
sandbox/test key (denylist in `CMakeLists.txt`, mirrored in
`tools/release_preflight.py`), duplicates a key, shares a key
between licence/plugin/update purposes, or when a
`-DLANGPLAYER_*_PUBLIC_KEY_HEX` override tries to replace the pinned
keys. `release_preflight.py --version/--dist` repeats the pinned-key
check at publish time. In a production binary, the
`LANGPLAYER_PRO_PUBLIC_KEY_HEX` / `LANGPLAYER_PLUGIN_PUBLIC_KEY_HEX`
/ `LANGPLAYER_ACCOUNT_URL` environment overrides and the
`pro/serverUrl` setting are ignored entirely.

**Key ceremony (done 2027-01-01).** Both Ed25519 pairs were
generated on Palash's PC; the private seeds live only in the
server's environment (plus Palash's offline backup) and the two
public hex values are pinned in `CMakeLists.txt` (licence kid
`8ce7f607e465d6e2`, plugin kid `255163ff983848e1`; kid = first 16
hex of SHA-256 of the public key). Before a release, verify they
match `GET /api/licence/public-key` on the production server.

**Dev/sandbox builds** (no production flag) may override keys with
`-DLANGPLAYER_PRO_PUBLIC_KEY_HEX=<hex>[,<hex>...]` (same for
`PLUGIN`) at configure time or the matching environment variable at
run time, and may point at a local/sandbox server. CMake prints
that such a build must not ship. Any sandbox keypair that has been
used must be added to the denylist so it can never be pinned by
mistake.

**Rotation (multi-key).** Each list may hold several keys; the
server stamps every entitlement token and package download with
`kid` = first 16 hex of SHA-256 of the signing public key. The
client verifies with exactly the kid's key when a kid is present
(unknown kid = refuse), and tries the whole list when it is absent
(older server). Procedure for the licence key: (1) add the new
public key to the pinned list and ship an app update trusting both;
(2) switch the server's `LICENCE_SIGNING_KEY` seed — new tokens
carry the new kid, stored old tokens keep verifying; (3) after
>30 days (the offline cap) and one more release, drop the old key.
Plugin downloads are signed fresh per request, so rotating
`PLUGIN_SIGNING_KEY` immediately breaks add-on downloads in app
versions that only trust the old key: either rotate it together
with a forced app update window, or first teach the server to
return two signatures (`signature` + `signature_next` with kids)
and the client to accept either. That server change is not built
yet; do not rotate the plugin key before it or an update window
exists.

## Still needed outside the desktop client

Updated at the #193-#207 audit (2027-01-01). The server is built and
merged (device registry, hashed one-time email-matched admin codes
with audit and TOTP, Paddle lifecycle webhooks including the 7-day
failed-renewal rule, private signed delivery from a private
S3-compatible catalog, separate licence/plugin keys), the private
catalog is uploaded, Paddle Live is approved, and pricing, refund,
privacy, terms and contact pages are live. Sandbox is deployed;
production still runs the old server. What remains is proof and
gates, tracked in `docs/PRO_LAUNCH_CHECKLIST.md`: real Google login
and dummy-payment sandbox proof end to end, production deploy with
its own approval, desktop release with separate permission, Store
update only after the current certification finishes, the backup
update-signing key (#205, Palash's offline private half), and the
legal/third-party-terms checks (#193/#202) before charging.

