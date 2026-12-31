#pragma once

#include <QByteArray>
#include <QString>

// Signed update metadata (issue #189).
//
// Design: the website's latest-release.json gets a detached Ed25519
// signature in latest-release.json.sig (base64, one line) over the
// exact bytes of the JSON file. LangPlayer carries only the public
// key. When a public key is built in, the update check requires a
// valid signature before it trusts anything in the file: a missing
// or bad signature means a plain "could not check" message and no
// update prompt, exactly like a network failure.
//
// No private key exists yet, and none is invented here. Palash still
// has to choose where the private signing key lives (for example a
// GitHub Actions secret used by the release workflow, or an offline
// key on his own computer used to sign by hand) and generate the
// pair; see docs/update-signing.md. Until the public key below is
// filled in from that pair, verification is inactive and the update
// check behaves as before (HTTPS only) — it does not pretend to
// verify. The public key can be set at build time with
// -DLANGPLAYER_UPDATE_PUBLIC_KEY_HEX=<64 hex chars> or by filling in
// kPublicKeyHex in updatesignature.cpp once Palash has the pair.
namespace UpdateSignature {

// True when a public key is built in and signatures are required.
bool required();

// The built-in public key (32 bytes), empty when not configured.
QByteArray publicKey();

// Verify a detached signature (base64 text as published in the .sig
// file) over the exact metadata bytes, against the built-in key.
// False when no key is configured, the signature is malformed, or
// verification fails.
bool verifyMetadata(const QByteArray &metadata, const QByteArray &signatureBase64);

// Raw Ed25519 verification (RFC 8032), public for tests. The
// implementation is verify-only (no secret material ever touches
// it), uses Qt's SHA-512, and adds no crypto library dependency, so
// it behaves the same on Windows, macOS and Linux packaging.
bool verifyEd25519(const QByteArray &publicKey, const QByteArray &message, const QByteArray &signature);

} // namespace UpdateSignature
