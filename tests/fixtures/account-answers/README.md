Real account answers captured from a local langplayer-server at
commit `7aa80f823f4f07a0f009cc64bae611f8a3473d00`
(branch `cursor/server-pr-2-account-state-eeee`, PR 8).

Each `*.json` file is `{state, http_status, request, body}`. `tst_pro`
replays `body` through the fake account server.

The licence public key in `manifest.json` is a throwaway capture key.
It is listed on the production denylist and must never be pinned.
The session and licence tokens in these files belong to throwaway
`@example.com` accounts on that local server; they verify only
against the capture keys, which production builds refuse.

The answers were captured on 2026-12-31, so their Pro passes and
paid periods end in January/February 2027. `tst_pro` freezes its
clock at the capture moment (`setNowForTesting`) so replaying them
keeps proving the same states after those dates pass; do not
"refresh" the dates in the files, or they stop being the real
answers the server sent.
