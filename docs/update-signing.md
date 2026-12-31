# Signed update metadata (#189)

LangPlayer's update check reads `latest-release.json` from the
website over HTTPS. HTTPS proves the file came from the website
server; it does not prove the file is the one the release process
published. A detached signature closes that gap.

## Design (implemented, not yet activated)

- The release process publishes `latest-release.json.sig` next to
  `latest-release.json`: one line of base64, an Ed25519 signature
  over the **exact bytes** of the JSON file.
- LangPlayer carries only the **public key**
  (`src/updatesignature.cpp`, or `-DLANGPLAYER_UPDATE_PUBLIC_KEY_HEX`
  at build time). Verification is in `UpdateSignature::verifyEd25519`
  (RFC 8032, verify-only, no extra crypto library, same code on
  Windows, macOS and Linux).
- When a public key is built in, the update check fetches the `.sig`
  file and trusts nothing in the JSON until the signature verifies.
  A missing, malformed or wrong signature shows the same plain
  "Could not check for updates" message as a network failure and
  never prompts an update.
- Until a public key is built in, verification is **inactive** and
  the check behaves as before (HTTPS only). Nothing pretends to
  verify. The build prints which state it is in.
- This key is only for update metadata. Keep it separate from any
  future Pro licence or add-on signing keys.

## Decision and activation order

Palash chose on 2026-12-31: **private key in a GitHub Actions secret,
with a backup**. The workflow side is ready:

- `tools/sign_update_metadata.sh` signs with the
  `LANGPLAYER_UPDATE_SIGNING_KEY` secret (Ed25519 private key, PEM),
  verifies its own signature, and refuses to publish once a public key
  is embedded but the secret is missing or does not match it.
- The release workflow signs `latest-release.json` whenever it updates
  the homepage.
- The manual **Sign update metadata** workflow signs the homepage's
  current file without a desktop release.

Activation is deliberately **not** done yet, because the backup must
exist first and a private key must never travel through chat, the
repository, logs or memory. Exact remaining steps, in order:

1. Palash generates the pair on his own computer (below) and saves the
   private key in his password manager or another encrypted backup he
   controls. That saved copy is the backup.
2. Palash adds the same private key (whole PEM file contents) as the
   repository Actions secret `LANGPLAYER_UPDATE_SIGNING_KEY` in
   `profile-palash/langplayer-desktop` (Settings → Secrets and
   variables → Actions). GitHub never shows it again after saving.
3. Palash sends Muse only the 64-hex **public** key. That is safe to
   share; it is embedded in the app.
4. Muse runs the **Sign update metadata** workflow, verifies the live
   `latest-release.json.sig` against the public key, then embeds the
   public key in `CMakeLists.txt` in a normal PR. From the first
   release built with it, a missing or wrong signature fails the
   update check plainly and never prompts an update.

If the private key is lost, a new pair must be generated and shipped
in an app update before signed metadata can be trusted again; old
builds with the old public key would reject new metadata (plain
"could not check", downloads from the website still work). If the key
ever leaks, rotate the same way and treat metadata signed with it as
untrusted.

## Generating the pair (once, by Palash, on his own computer)

Any Ed25519 tool works; the signature format is standard. For
example with OpenSSL:

```sh
openssl genpkey -algorithm ed25519 -out update-signing-private.pem
openssl pkey -in update-signing-private.pem -pubout -outform DER \
  | tail -c 32 | xxd -p -c 64   # the 64-hex public key for the build
# sign:
openssl pkeyutl -sign -inkey update-signing-private.pem -rawin \
  -in latest-release.json | base64 > latest-release.json.sig
```

The private key file/secret must never be committed to any repo.
