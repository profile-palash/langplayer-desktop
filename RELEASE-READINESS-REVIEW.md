# Release-readiness review

**Scope:** One-time, read-only review for issue #108 and merged PRs #95, #97,
#100, #103, #105, and #106. This document is the only change in this PR.
No code, workflow, automation, release, tag, or Store submission is authorized
or included.

## Blocker — resolve before tagging/publishing

1. **Release notes are still generated, not copied from the changelog.**
   The desktop release action sets `generate_release_notes: true`, and the
   mirror creation command uses `--generate-notes`. This confirms the STOP
   item. Use the exact release section from `CHANGELOG.md` for both locations.
   References:
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/.github/workflows/release.yml:229-250`](./.github/workflows/release.yml#L229-L250).

2. **No release checksum manifest is generated or attached.**
   The publish step uploads `dist/*` after checking expected package types, but
   there is no `SHA256SUMS.txt` generation or verification step. The v0.1.9
   release contains seven package assets and no sums file. This confirms the
   second STOP item. Generate and attach a manifest covering the exact release
   assets (excluding the manifest itself), and verify it before publication.
   Reference:
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/.github/workflows/release.yml:218-234`](./.github/workflows/release.yml#L218-L234);
   [v0.1.9 assets](https://github.com/profile-palash/langplayer-desktop/releases/tag/v0.1.9).

3. **The live registry offers add-ons to the older v0.1.9 app without a
   compatibility gate.** The current registry lists voice, translate, and
   context types but has no `minAppVersion` field. The released v0.1.9
   application predates support for those types. A user can therefore see and
   install add-ons that their installed application cannot load/use correctly.
   Keep these entries unavailable to old app versions until a compatible
   desktop release exists, or introduce and enforce a minimum-version field.
   References: [live registry](https://github.com/profile-palash/langplayer-plugins/blob/main/registry.json#L23-L52)
   and [v0.1.9 plugin loader](https://github.com/profile-palash/langplayer-desktop/blob/v0.1.9/src/plugins.cpp#L247-L252).

4. **Whisper executable packages are not checksum-pinned.** Its live
   `latest.json` publishes three platform download URLs but no `sha256s`
   values. LangPlayer verifies a package only when the expected hash is
   non-empty, so this executable add-on can be installed without the
   documented integrity check. Publish per-platform hashes and make the
   registry/update paths reject missing or malformed hashes.
   References: [Whisper metadata](https://github.com/profile-palash/langplayer-plugin-whisper/blob/main/latest.json#L1-L8);
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/src/plugins.cpp:500-512`](./src/plugins.cpp#L500-L512),
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/src/plugins.cpp:745-782`](./src/plugins.cpp#L745-L782);
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/docs/PLUGINS.md:243-272`](./docs/PLUGINS.md#L243-L272).

## Should fix before release

5. **Whisper models use mutable URLs and are not checksum-verified.**
   The four model URLs point to Hugging Face `resolve/main`; successful
   responses are saved directly without an expected size or SHA-256 check.
   Pin model revisions and verify each model before accepting it.
   References:
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/src/asr.cpp:69-80`](./src/asr.cpp#L69-L80),
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/src/asr.cpp:217-255`](./src/asr.cpp#L217-L255).

6. **The add-on package size guard is applied after buffering the full
   response.** The 64 MiB package limit is checked in `installPackage`, but
   registry and update callers first call `readAll()`. An unexpectedly large
   response can consume excessive memory before the limit rejects it. Enforce
   a response-size cap while streaming/downloading.
   References:
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/src/plugins.cpp:500-504`](./src/plugins.cpp#L500-L504),
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/src/plugins.cpp:772-782`](./src/plugins.cpp#L772-L782).

7. **Piper repository completeness/licensing needs resolution.** The README
   instructs contributors to run `test_plugin` and points to `LICENSE` and
   `THIRD-PARTY-NOTICES.md`, but the current repository root does not contain
   those files or a test/CI workflow. Confirm the shipped package includes the
   promised license notices and add or correct the missing tests before
   treating the official add-on as release-ready.
   References: [Piper README](https://github.com/profile-palash/langplayer-plugin-piper/blob/main/README.md#L54-L73);
   [current repository root](https://github.com/profile-palash/langplayer-plugin-piper/tree/main).

8. **Packaging docs and MSIX default are stale.** `docs/PACKAGING.md` still
   describes Windows media-kit mpv 0.36/FFmpeg 6, while the current Windows
   build uses mpv 0.42. The MSIX workflow default remains `0.1.3.0`, while
   the manifest and Store docs use `0.1.9.0`; a default dispatch can therefore
   produce a stale package version. Update the packaging text and default input.
   References:
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/docs/PACKAGING.md:130-135`](./docs/PACKAGING.md#L130-L135),
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/.github/workflows/msix.yml:20-24`](./.github/workflows/msix.yml#L20-L24),
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/packaging/windows/msix/AppxManifest.xml:28-32`](./packaging/windows/msix/AppxManifest.xml#L28-L32).

9. **Release inputs are not all immutable.** Main-repository Actions are
   pinned to commit SHAs, runners use specific labels, and downloaded
   linuxdeploy/Qt plugin/libmpv artifacts have version/hash pins. Exceptions
   remain: distro container tags and their package repositories, especially
   rolling `archlinux:latest`; the registry workflow also uses `ubuntu-latest`,
   action tags, and Python `3.x`. These are supply-chain reproducibility risks,
   not evidence of a currently compromised dependency.
   References:
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/.github/workflows/release.yml:65-85`](./.github/workflows/release.yml#L65-L85),
   [`/home/runner/work/langplayer-desktop/langplayer-desktop/docs/DEPENDENCIES.md:14-19, 50-78`](./docs/DEPENDENCIES.md#L14-L19),
   [registry workflow](https://github.com/profile-palash/langplayer-plugins/blob/main/.github/workflows/check-registry.yml#L12-L18).

## Nice to have / owner verification

10. **The registry CI failure appears transient, but should be rerun.** Run
    [52197068455](https://github.com/profile-palash/langplayer-plugins/actions/runs/52197068455)
    failed in `tools/check_registry.py --online` while fetching `latest.json`,
    with HTTP `503 Backend.max_conn reached` (line 14). It did not show a
    registry-data validation error. Run 52191153596 immediately before it
    succeeded. Retry after the endpoint recovers; do not treat this failure as
    a confirmed code defect.

11. **Real-user checks remain open.** The merged PR CI checks for Linux,
    macOS, Windows, and AppImage HTTPS smoke passed, but they do not establish
    the requested normal-user first try. Still verify live translation using
    a non-quota-exhausted account, Context AI with a real key, audible Piper
    output, offline model first-download completion, packaged HTTPS playback
    and audio/subtitle switching, actual touchpad gestures, and Search layout.
    The #103 author reported quota blocked the live translation test.

12. **Windows size and macOS media baseline are disclosed trade-offs.**
    Windows mpv 0.42's DLL is about 120 MB uncompressed and grows the package
    materially. macOS remains on hash-pinned mpv 0.36/FFmpeg 6; the dependency
    guide documents the follow-up options. Test the actual release packages
    and keep the macOS follow-up visible.
    Reference:
    [`/home/runner/work/langplayer-desktop/langplayer-desktop/docs/DEPENDENCIES.md:17-39`](./docs/DEPENDENCIES.md#L17-L39).

13. **Do not close issues solely because implementation PRs merged.** #66
    remains open despite the merged HTTPS fix and successful CI smoke test;
    #98, #99, and #104 also remain open. Verify their issue checklists with the
    owner, especially the manual packaged-artifact and Store certification
    gates. MSIX remains unsigned/manual and no Store submission is authorized.

## Security and dependency review summary

- Add-on registry/update/download URLs are required to use HTTPS
  (`src/plugins.cpp:120-127, 636-654, 767-772`); add-on package SHA-256 is
  checked when supplied (`src/plugins.cpp:500-512`). Missing hashes remain the
  concrete exception noted above.
- `ytdl=no` remains explicit in both mpv instances and is covered by the
  pinned-dependency guard (`src/mpvitem.cpp`, `src/asr.cpp`,
  `tests/check_pinned_dependencies.sh`).
- Plugin subprocess environments remove variables whose names contain
  `KEY`, `TOKEN`, `SECRET`, or `PASSWORD`
  (`src/plugins.cpp:454-462`). Context AI add-ons receive the selected API
  configuration, including its key, as part of their request
  (`src/contextai.cpp:56-63`); disclose this clearly in the add-on trust/privacy
  UX.
- The reviewed dependency guide records Qt 6.12.1, exact Linux mpv/FFmpeg
  commits, pinned Windows mpv 0.42, pinned macOS media-kit 0.36, and the
  Windows size/macOS age trade-offs (`docs/DEPENDENCIES.md:14-19, 50-62`).
- The advisory database found no advisories for the submitted versions of
  checkout, install-Qt, upload/download-artifact, softprops release action,
  and Pillow. This check does not establish that every transitive/native
  dependency is vulnerability-free.
- The independent code-review pass found no further confirmed defects in
  merged PRs #95, #97, #100, #103, #105, and #106. The remaining concerns above
  are confirmed repository-state gaps or owner testing gates, not speculative
  code defects.
