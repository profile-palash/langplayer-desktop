Real account answers captured from a local langplayer-server at
commit `7aa80f823f4f07a0f009cc64bae611f8a3473d00`
(branch `cursor/server-pr-2-account-state-eeee`, PR 8).

Each `*.json` file is `{state, http_status, request, body}`. `tst_pro`
replays `body` through the fake account server.

The licence public key in `manifest.json` is a throwaway capture key.
It is listed on the production denylist and must never be pinned.
