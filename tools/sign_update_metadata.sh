#!/usr/bin/env bash
# Sign latest-release.json for the signed update check (#189).
#
# Usage: sign_update_metadata.sh <latest-release.json> <latest-release.json.sig>
# The Ed25519 private key (PEM or unencrypted OpenSSH format) comes
# only from the LANGPLAYER_UPDATE_SIGNING_KEY environment variable,
# which the release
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

# OpenSSL cannot read OpenSSH private keys, so convert an unencrypted
# ssh-ed25519 key to PKCS#8 PEM first. The key never leaves $tmp and is
# never printed; encrypted keys are refused (the secret must be usable
# by the workflow without a passphrase).
if grep -q 'BEGIN OPENSSH PRIVATE KEY' "$tmp/private.pem"; then
  if ! python3 - "$tmp/private.pem" "$tmp/private-pkcs8.pem" <<'PYEOF'
import base64
import struct
import sys

src, dst = sys.argv[1], sys.argv[2]
body = "".join(
    line.strip()
    for line in open(src)
    if line.strip() and not line.startswith("-----")
)
try:
    blob = base64.b64decode(body, validate=True)
except Exception:
    sys.exit(1)
magic = b"openssh-key-v1\x00"
if not blob.startswith(magic):
    sys.exit(1)
pos = len(magic)


def field():
    global pos
    (n,) = struct.unpack(">I", blob[pos : pos + 4])
    pos += 4
    data = blob[pos : pos + n]
    if len(data) != n:
        sys.exit(1)
    pos += n
    return data


if field() != b"none" or field() != b"none":  # cipher, kdf: unencrypted only
    sys.exit(1)
field()  # kdf options
(nkeys,) = struct.unpack(">I", blob[pos : pos + 4])
pos += 4
if nkeys != 1:
    sys.exit(1)
field()  # public key blob
private = field()
ppos = 0


def pfield():
    global ppos
    (n,) = struct.unpack(">I", private[ppos : ppos + 4])
    ppos += 4
    data = private[ppos : ppos + n]
    if len(data) != n:
        sys.exit(1)
    ppos += n
    return data


check1, check2 = struct.unpack(">II", private[:8])
ppos = 8
if check1 != check2:
    sys.exit(1)
if pfield() != b"ssh-ed25519":
    sys.exit(1)
public = pfield()
keypair = pfield()  # 32-byte seed followed by the 32-byte public key
if len(public) != 32 or len(keypair) != 64 or keypair[32:] != public:
    sys.exit(1)
# PKCS#8 PrivateKeyInfo for Ed25519: fixed prefix + seed in an OCTET STRING.
der = bytes.fromhex("302e020100300506032b657004220420") + keypair[:32]
pem = base64.encodebytes(der).decode()
with open(dst, "w") as out:
    out.write("-----BEGIN PRIVATE KEY-----\n")
    out.write(pem)
    out.write("-----END PRIVATE KEY-----\n")
PYEOF
  then
    echo "LANGPLAYER_UPDATE_SIGNING_KEY is not a valid unencrypted" >&2
    echo "Ed25519 private key (PEM or OpenSSH format)." >&2
    exit 1
  fi
  mv "$tmp/private-pkcs8.pem" "$tmp/private.pem"
fi

# The secret must be the pair of the embedded public key, when one is set.
actual=$(openssl pkey -in "$tmp/private.pem" -pubout -outform DER 2>/dev/null \
  | tail -c 32 | od -An -tx1 | tr -d ' \n' || true)
if [ "${#actual}" -ne 64 ]; then
  echo "LANGPLAYER_UPDATE_SIGNING_KEY is not a valid Ed25519 private key" >&2
  echo "(PEM or unencrypted OpenSSH format)." >&2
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
