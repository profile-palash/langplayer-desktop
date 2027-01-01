Real `plugin.json` files from published LangPlayer add-ons, copied byte
for byte, so tests read what users actually have installed (#253). Do
not edit them; add a new file when an add-on ships a new manifest shape.

| File | Source | SHA-256 |
|---|---|---|
| `piper-1.1.1.json` | `plugin.json` inside `langplayer-piper-plugin.zip` of [langplayer-plugin-piper v1.1.1](https://github.com/profile-palash/langplayer-plugin-piper/releases/tag/v1.1.1) (commit `22f6a61b9ee14e41b4c61299588175d4e738cbc9`) | `553e77d799ea30af2a273828883d41a843825b3afbea0e1396df7bbf3f3ea0dc` |
| `whisper-1.0.2.json` | `plugin.json` at tag [v1.0.2 of langplayer-plugin-whisper](https://github.com/profile-palash/langplayer-plugin-whisper/releases/tag/v1.0.2) (commit `54956fdf772fbdfe2f3cc9e9818b3eb97f3d1860`), the same as in its Linux and macOS downloads | `1884a090200b23386edbe6cee7825614af5997022bd3575d91ba520bb4bd42ea` |

Both add-ons are MIT licensed (Copyright (c) 2026 Palash / Md Palash Hossain).
