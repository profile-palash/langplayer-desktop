# Security policy

LangPlayer reads untrusted data: video files, subtitle files, and responses from media servers,
translation services and dictionaries. Bugs in how it parses them (in `src/mkvtap.cpp`,
`src/subtitles.cpp`, `src/bytesource.cpp`, `src/translation.cpp`) can be security problems.

## Reporting a vulnerability

Please don't open a public issue. Use GitHub's
[private vulnerability reporting](https://github.com/profile-palash/langplayer-desktop/security/advisories/new)
instead, with:

- what the problem is and what an attacker could do with it;
- how to reproduce it (a small crafted file is ideal);
- the LangPlayer version and system.

You'll get an answer within a week. Once it is fixed and released, you'll be credited in the
release notes unless you prefer otherwise.

Vulnerabilities in mpv, FFmpeg or Qt themselves belong upstream:
[mpv](https://github.com/mpv-player/mpv/security), [FFmpeg](https://ffmpeg.org/security.html),
[Qt](https://www.qt.io/product/security). Tell us too if LangPlayer releases bundle an affected
version.

## Supported versions

Only the latest release gets security fixes.
