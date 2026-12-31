#!/usr/bin/env bash
# Sign latest-release.json for the signed update check (#189).
#
# Usage: sign_update_metadata.sh <latest-release.json> <latest-release.json.sig>
# The Ed25519 private key (PEM) comes only from the
# LANGPLAYER_UPDATE_SIGNING_KEY environment variable, which the release
# workflow fills from a GitHub Actions secret. It is never read from the
# repository and never printed.
#
# Until a public key is embedded in CMakeLists.txt, a missing secret is a
# warning and no signature is written (verification is inactive in the
# app). Once a public key is embedded, a missing or mismatched secret
# fails the release instead of publishing metadata the app would reject.
set -euo pipefail

json=${1:?usage: sign_update_metadata.sh <json> <sig>}
sig=${2:?usage: sign_update_metadata.sh <json> <sig>}
root=$(cd "$(dirname "$0")/.." && pwd)

embedded=$(sed -n 's/^set(LANGPLAYER_UPDATE_PUBLIC_KEY_HEX "\([0-9a-fA-F]*\)".*/\1/p' \
  "$root/CMakeLists.txt" | head -n 1)

if [ -z "${LANGPLAYER_UPDATE_SIGNING_KEY:-}" ]; then
  if [ -n "$embedded" ]; then
    echo "LANGPLAYER_UPDATE_SIGNING_KEY is not set, but a public key is" >&2
    echo "embedded in the app; refusing to publish unsigned update data." >&2
    exit 1
  fi
  echo "Update signing not activated yet (no secret, no embedded public key); skipping."
  exit 0
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
umask 077
printf '%s\n' "$LANGPLAYER_UPDATE_SIGNING_KEY" > "$tmp/private.pem"

# The secret must be the pair of the embedded public key, when one is set.
actual=$(openssl pkey -in "$tmp/private.pem" -pubout -outform DER 2>/dev/null \
  | tail -c 32 | od -An -tx1 | tr -d ' \n')
if [ "${#actual}" -ne 64 ]; then
  echo "LANGPLAYER_UPDATE_SIGNING_KEY is not a valid Ed25519 private key (PEM)." >&2
  exit 1
fi
if [ -n "$embedded" ] && [ "$(printf '%s' "$embedded" | tr 'A-F' 'a-f')" != "$actual" ]; then
  echo "Signing secret does not match the public key embedded in the app." >&2
  exit 1
fi

openssl pkeyutl -sign -inkey "$tmp/private.pem" -rawin -in "$json" \
  -out "$tmp/signature.bin"
# Verify our own signature before publishing it.
openssl pkey -in "$tmp/private.pem" -pubout -out "$tmp/public.pem" 2>/dev/null
openssl pkeyutl -verify -pubin -inkey "$tmp/public.pem" -rawin \
  -in "$json" -sigfile "$tmp/signature.bin" >/dev/null
base64 < "$tmp/signature.bin" | tr -d '\n' > "$sig"
printf '\n' >> "$sig"
echo "Signed $json -> $sig (public key $actual)"
