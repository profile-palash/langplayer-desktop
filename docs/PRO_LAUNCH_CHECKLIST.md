# LangPlayer Pro launch checklist (#203)

Status at audit (2027-01-01): Pro code is merged to desktop `main`
(#208, #210-#213, #215, #216) and server `main` (#1-#7, #10).
Nothing is production-deployed, desktop-released, or Store-uploaded.
Each gate below needs Palash's separate approval. Do not skip a gate
because an earlier one passed. Model: Free core, every add-on Pro,
$3/month or $24/year (four months free), Google sign-in required for
Free and Pro, Pro on up to 3 computers, 30 days offline, no trial,
7-day refund, 7 extra days after a failed renewal only.

## Gate 0 — before any test build

- [ ] Name the environment in every instruction and screenshot:
      sandbox build + sandbox server, or production build +
      production server. Never test login with a production build
      against the old production server.
- [ ] Sandbox server is on current server `main` (redeploy sandbox
      only, with approval); `/health` and `/ready` checked, degraded
      reasons named (backup stale / metrics off are known).
- [ ] Sandbox build carries sandbox public keys and sandbox account
      URL; production build carries the pinned production keys
      (licence kid `8ce7f607e465d6e2`, plugin kid `255163ff983848e1`)
      and ignores server/key overrides.
- [ ] Backup update-signing key (#205): Palash generates the second
      Ed25519 pair offline, private half stays offline with him,
      public half is pinned beside the main update key, rotation
      documented and tested with throwaway keys. Blocked on Palash;
      do not generate or hold his private backup key.

## Gate 1 — sandbox proof (real Google login, dummy payment)

Use a clean profile and a real Google account. Record pass/fail per
row; a button being enabled is not proof the feature works.

- [ ] First open: choose Free, Google sign-in, 3-page guide with
      Skip; restart shows no onboarding; free core plays a local
      file with own subtitles; add-ons locked with plain reason.
- [ ] Sign out and back in; login state is obvious at all times;
      a failed login shows the real plain reason, never a loop.
- [ ] Choose Pro, pay in Paddle sandbox (monthly), return to app:
      Pro activates without reinstall; exactly one subscription for
      the account; no duplicate-purchase invitation while active
      (#214); yearly shows four months free.
- [ ] Install one add-on of each kind from the private catalog and
      actually use it: video source plays with sound, translation
      translates, dictionary pack looks up, theme applies, backup
      backs up and restores, game opens, podcast plays, speech
      makes subtitles, voice speaks. Non-Pro cannot fetch them.
- [ ] Admin code: create for the test email, redeem once, wrong
      email refused, second redeem refused, audit log shows both.
- [ ] Computers: Pro on computer 1-3; 4th is paused with Remove /
      Check again / Use Free; removing one from the 4th starts Pro
      there; removal cap 3 per 30 days shows plainly; existing Pro
      account choosing Free on a new computer is not downgraded.
- [ ] Cancel: Pro stays until period end, Keep Pro undoes it,
      Manage billing opens Paddle. Refund in sandbox: Pro ends,
      add-ons pause, words/history/settings untouched, rebuy
      restores add-ons without reinstall. Failed renewal: 7 extra
      days, then pause. Code-only Pro has nothing to cancel.
- [ ] Offline: signed licence works offline, ends at the earliest
      of token expiry / 30 days / Pro end; clock moved forward and
      back does not extend it. Expired: plain renew message, free
      core and data keep working (#200 real-profile proof).
- [ ] Account: export downloads account data; delete refused while
      a subscription would renew, works after cancel, local words
      and history untouched.
- [ ] Windows clean machine with no Python: packaged build installs
      and runs a Python add-on (download-on-first-add-on path).
      macOS packaged playback and Google sign-in. Linux keychain
      and no-keychain fallback.

## Gate 2 — production deploy (separate approval)

- [ ] Dokploy production env re-checked name by name against the
      token map (no values in chat/GitHub): Google client id matches
      the desktop client, licence/plugin private seeds match the
      pinned public keys, Paddle live key/webhook secret/price ids,
      S3 read-only catalog key, admin key + TOTP, metrics token,
      backup marker/schedule, `APP_ENV=live`, `PADDLE_ENV=live`,
      `PADDLE_ALLOW_LIVE` only when checkout may go live.
- [ ] `GET /api/licence/public-key` on production matches both
      pinned desktop keys and kids before any release build.
- [ ] Private catalog in Oracle S3 is current (latest add-on
      versions, signed, 28 artifacts / 37 entries at last upload);
      catalog automation retention decided (latest only or keep N)
      before enabling automatic deletion.
- [ ] Paddle live: product/prices active, no trial, checkout domain
      approved, webhook endpoint + 9 events, tax/payout confirmed.
      No live charge to prove it.
- [ ] Deploy, then `/health`, `/ready`, public-key, admin login
      with TOTP, one admin-code account end to end. Rollback: keep
      the previous image/env; free core must keep working if
      entitlement breaks; kill switch is pausing checkout/redeem,
      never locking free core or user data.
- [ ] Legal blockers named before charging (#193/#202): YouTube
      add-on terms, OpenSubtitles shared-key quota, Google free
      translation commercial use, offline model licences, GPL/CC
      packs stay shareable, LGPL per platform, lawyer decision.

## Gate 3 — desktop release (separate permission, after Gate 2)

- [ ] Version bump everywhere, CHANGELOG Unreleased is the verbatim
      release notes and claims only verified features, release
      preflight passes (pinned keys, no sandbox keys, production
      build flag in every packaging path).
- [ ] Packaged checks from downloaded files, clean profile:
      AppImage, .deb on Debian 13 (Ubuntu 24.04 refuses cleanly),
      .rpm, pacman, Windows installer + portable, macOS dmg;
      start, HTTPS play, sign-in, add-on install/use, update check
      signature accepted, tampered update metadata refused.
- [ ] Publish only with Palash's explicit release permission;
      read notes back on desktop release, website mirror and
      `latest-release.json`; asset count and SHA256SUMS verified.
- [ ] Existing users: launch note says add-ons need Pro in the new
      version, no trial/grandfathering, old downloaded versions
      cannot be recalled. Public registry/plugin releases decision
      recorded (they remain downloadable until replaced).

## Gate 4 — Microsoft Store (only after current certification)

- [ ] Current 0.1.6.0 certification finished; no upload before
      that and Palash's approval. Fresh MSIX from the Pro release
      version (held 0.1.13.0 file is superseded, do not upload).
- [ ] Manifest read back from the final package: identity, version,
      MinVersion unchanged, runFullTrust justification, Google
      secret require-ON check passed.
- [ ] Listing wording: free app, Google account required, Pro
      subscription via Paddle for add-ons, $3/$24, 3 computers,
      30 days offline, 7-day refund; current Store policy for
      third-party billing checked before submission.
- [ ] Reviewer access: test Google account or email-matched admin
      code plus plain steps in certification notes, so reviewers
      can reach Pro add-ons.
- [ ] Screenshots shown to Palash and approved before submit
      (plan below); verify format/dimensions, not file names.

## Screenshot plan (show Palash before push/submit)

Capture from the packaged build, clean profile, labelled sandbox or
production, light and dark, no real email/payment details visible:

1. Onboarding choose Free/Pro; Google sign-in step; guide page 1.
2. Free home/player with own subtitles; Add-ons locked list.
3. Pro page Free (pricing, four months free), Pro active card,
   cancelled-until date, payment-problem 7-day note, expired.
4. Computers list (3 used), 4th-computer paused state, removal cap.
5. Add-on installed and actually working (video playing, word
   lookup, translation line) — not only the Install button.
6. Settings sections / Add-ons / Account; Help & about; Cinema mode.
7. Store set: reuse 1-6 at Store sizes, 9 images, first image is
   the player with subtitles, no sandbox/test wording anywhere.

## Support playbook (first answers)

- Paid but Pro not active: Refresh on Pro page, check the Google
  email matches the checkout email, check computers list, then
  admin panel subscription/audit before asking for a second payment.
- Device limit: remove an old computer in Settings → Account; cap
  reached means support reset after checking the account.
- Offline expiry: connect once and Refresh; data is never deleted.
- Refund within 7 days: refund in Paddle, Pro ends, Free stays.
- Code fails: email must match exactly, code is one-time, a live
  subscription blocks redeem until it ends (code not consumed).
