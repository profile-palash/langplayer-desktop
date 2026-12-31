#include "updatesignature.h"

#include <QCryptographicHash>

#include <array>
#include <cstdint>
#include <cstring>

// Ed25519 verification only, following RFC 8032 section 5.1.7:
// check [S]B = R + [k]A with k = SHA-512(R || A || M) mod L, S < L,
// and both points decoding cleanly. Field arithmetic is modulo
// p = 2^255 - 19 in four 64-bit limbs; extended twisted-Edwards
// coordinates (a = -1) avoid inversions during scalar multiplication.
// There is no secret input, so constant-time behaviour is not
// required; correctness is pinned by the RFC 8032 test vectors in
// tests/tst_updatechecker.cpp.
namespace {

// Placeholder until Palash generates the release signing pair and
// chooses where the private key lives (docs/update-signing.md).
// Empty means verification is inactive, never faked.
constexpr const char *kPublicKeyHex = "";

using Fe = std::array<uint64_t, 4>; // little-endian, always < p

Fe feFromHex(const char *hex)
{
    Fe out{0, 0, 0, 0};
    const int len = int(std::strlen(hex));
    for (int i = 0; i < len; ++i) {
        const char c = hex[len - 1 - i];
        const uint64_t digit = c >= '0' && c <= '9'   ? uint64_t(c - '0')
                               : c >= 'a' && c <= 'f' ? uint64_t(c - 'a' + 10)
                                                      : uint64_t(c - 'A' + 10);
        out[i / 16] |= digit << (4 * (i % 16));
    }
    return out;
}

const Fe &prime()
{
    static const Fe p = feFromHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffed");
    return p;
}

int feCompare(const Fe &a, const Fe &b)
{
    for (int i = 3; i >= 0; --i) {
        if (a[i] != b[i])
            return a[i] < b[i] ? -1 : 1;
    }
    return 0;
}

// Reduce a value < 2^256 (given as four limbs plus a small overflow)
// modulo p, using 2^255 ≡ 19 (mod p).
Fe feReduce(Fe a, uint64_t overflow)
{
    while (overflow) {
        unsigned __int128 carry = overflow * 38; // 2^256 ≡ 38
        for (int i = 0; i < 4 && carry; ++i) {
            carry += a[i];
            a[i] = uint64_t(carry);
            carry >>= 64;
        }
        overflow = uint64_t(carry);
    }
    // Fold bit 255: value = low + 2^255 ≡ low + 19.
    if (a[3] >> 63) {
        a[3] &= ~(uint64_t(1) << 63);
        unsigned __int128 carry = 19;
        for (int i = 0; i < 4 && carry; ++i) {
            carry += a[i];
            a[i] = uint64_t(carry);
            carry >>= 64;
        }
    }
    if (feCompare(a, prime()) >= 0) {
        uint64_t borrow = 0;
        for (int i = 0; i < 4; ++i) {
            const unsigned __int128 diff = (unsigned __int128)a[i] - prime()[i] - borrow;
            a[i] = uint64_t(diff);
            borrow = (diff >> 64) & 1 ? 1 : 0;
            // Underflow wraps into the high half of the __int128.
            if (diff > (unsigned __int128)UINT64_MAX)
                borrow = 1;
        }
    }
    return a;
}

Fe feAdd(const Fe &a, const Fe &b)
{
    Fe out;
    unsigned __int128 carry = 0;
    for (int i = 0; i < 4; ++i) {
        carry += (unsigned __int128)a[i] + b[i];
        out[i] = uint64_t(carry);
        carry >>= 64;
    }
    return feReduce(out, uint64_t(carry));
}

Fe feSub(const Fe &a, const Fe &b)
{
    // a + 2p - b, then reduce (a, b < p so the result is in [0, 2p)).
    Fe out;
    unsigned __int128 carry = 0;
    for (int i = 0; i < 4; ++i) {
        carry += (unsigned __int128)a[i] + 2 * (unsigned __int128)prime()[i] - b[i];
        out[i] = uint64_t(carry);
        carry >>= 64;
    }
    return feReduce(out, uint64_t(carry));
}

Fe feMul(const Fe &a, const Fe &b)
{
    // 32-bit limbs: a 64-bit schoolbook accumulator would overflow
    // __int128 (four near-2^128 products), 32-bit products cannot.
    uint64_t a32[8], b32[8];
    for (int i = 0; i < 4; ++i) {
        a32[2 * i] = uint32_t(a[i]);
        a32[2 * i + 1] = a[i] >> 32;
        b32[2 * i] = uint32_t(b[i]);
        b32[2 * i + 1] = b[i] >> 32;
    }
    unsigned __int128 acc[16] = {};
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j)
            acc[i + j] += (unsigned __int128)a32[i] * b32[j];
    uint64_t limbs32[16];
    unsigned __int128 carry = 0;
    for (int i = 0; i < 16; ++i) {
        carry += acc[i];
        limbs32[i] = uint32_t(carry);
        carry >>= 32;
    }
    uint64_t limbs[8];
    for (int i = 0; i < 8; ++i)
        limbs[i] = limbs32[2 * i] | (limbs32[2 * i + 1] << 32);
    // Fold the high half: hi * 2^256 ≡ hi * 38 (mod p).
    Fe out;
    carry = 0;
    for (int i = 0; i < 4; ++i) {
        carry += (unsigned __int128)limbs[i] + (unsigned __int128)limbs[i + 4] * 38;
        out[i] = uint64_t(carry);
        carry >>= 64;
    }
    return feReduce(out, uint64_t(carry));
}

Fe fePow(const Fe &base, const Fe &exponent)
{
    Fe result{1, 0, 0, 0};
    for (int i = 255; i >= 0; --i) {
        result = feMul(result, result);
        if ((exponent[i / 64] >> (i % 64)) & 1)
            result = feMul(result, base);
    }
    return result;
}

Fe feInv(const Fe &a)
{
    // a^(p-2)
    return fePow(a, feFromHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffeb"));
}

const Fe &curveD()
{
    // d = -121665 / 121666 (mod p)
    static const Fe d = feSub(Fe{0, 0, 0, 0}, feMul(Fe{121665, 0, 0, 0}, feInv(Fe{121666, 0, 0, 0})));
    return d;
}

struct Point {
    Fe x, y, z, t;
};

Point pointAdd(const Point &p, const Point &q)
{
    const Fe a = feMul(feSub(p.y, p.x), feSub(q.y, q.x));
    const Fe b = feMul(feAdd(p.y, p.x), feAdd(q.y, q.x));
    const Fe c = feMul(feMul(Fe{2, 0, 0, 0}, curveD()), feMul(p.t, q.t));
    const Fe d = feMul(Fe{2, 0, 0, 0}, feMul(p.z, q.z));
    const Fe e = feSub(b, a);
    const Fe f = feSub(d, c);
    const Fe g = feAdd(d, c);
    const Fe h = feAdd(b, a);
    return {feMul(e, f), feMul(g, h), feMul(f, g), feMul(e, h)};
}

Point pointDouble(const Point &p)
{
    const Fe a = feMul(p.x, p.x);
    const Fe b = feMul(p.y, p.y);
    const Fe c = feMul(Fe{2, 0, 0, 0}, feMul(p.z, p.z));
    const Fe d = feSub(Fe{0, 0, 0, 0}, a);
    const Fe e = feSub(feSub(feMul(feAdd(p.x, p.y), feAdd(p.x, p.y)), a), b);
    const Fe g = feAdd(d, b);
    const Fe f = feSub(g, c);
    const Fe h = feSub(d, b);
    return {feMul(e, f), feMul(g, h), feMul(f, g), feMul(e, h)};
}

// Scalar as 32 little-endian bytes (already reduced mod L, or S).
Point scalarMul(const Point &p, const uint8_t scalar[32])
{
    Point result{Fe{0, 0, 0, 0}, Fe{1, 0, 0, 0}, Fe{1, 0, 0, 0}, Fe{0, 0, 0, 0}};
    for (int i = 255; i >= 0; --i) {
        result = pointDouble(result);
        if ((scalar[i / 8] >> (i % 8)) & 1)
            result = pointAdd(result, p);
    }
    return result;
}

// Decode a compressed point; false when the encoding is not a point
// on the curve (RFC 8032 section 5.1.3).
bool decodePoint(const uint8_t bytes[32], Point *out)
{
    Fe y;
    for (int i = 0; i < 4; ++i)
        std::memcpy(&y[i], bytes + 8 * i, 8);
    const bool xSign = (y[3] >> 63) != 0;
    y[3] &= ~(uint64_t(1) << 63);
    if (feCompare(y, prime()) >= 0)
        return false;
    const Fe y2 = feMul(y, y);
    const Fe u = feSub(y2, Fe{1, 0, 0, 0});
    const Fe v = feAdd(feMul(curveD(), y2), Fe{1, 0, 0, 0});
    // x = (u v^7)^((p-5)/8) * u v^3, the p ≡ 5 (mod 8) square root.
    const Fe v2 = feMul(v, v);
    const Fe v3 = feMul(v2, v);
    const Fe v7 = feMul(feMul(v3, v3), v);
    Fe x = feMul(feMul(u, v3),
                 fePow(feMul(u, v7), feFromHex("0ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffd")));
    const Fe vx2 = feMul(v, feMul(x, x));
    if (feCompare(vx2, u) != 0) {
        // Try x * sqrt(-1); if that also fails, no square root exists.
        static const Fe sqrtMinus1 =
            fePow(Fe{2, 0, 0, 0}, feFromHex("1ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffb"));
        x = feMul(x, sqrtMinus1);
        if (feCompare(feMul(v, feMul(x, x)), u) != 0)
            return false;
    }
    const bool xIsZero = x == Fe{0, 0, 0, 0};
    if (xIsZero && xSign)
        return false;
    if (bool(x[0] & 1) != xSign)
        x = feSub(Fe{0, 0, 0, 0}, x);
    *out = {x, y, Fe{1, 0, 0, 0}, feMul(x, y)};
    return true;
}

bool pointsEqual(const Point &a, const Point &b)
{
    return feCompare(feMul(a.x, b.z), feMul(b.x, a.z)) == 0 && feCompare(feMul(a.y, b.z), feMul(b.y, a.z)) == 0;
}

// Group order L, and the base point in compressed form.
const Fe &groupOrder()
{
    static const Fe l = feFromHex("1000000000000000000000000000000014def9dea2f79cd65812631a5cf5d3ed");
    return l;
}

bool scalarLessThanOrder(const uint8_t scalar[32])
{
    Fe value;
    for (int i = 0; i < 4; ++i)
        std::memcpy(&value[i], scalar + 8 * i, 8);
    return feCompare(value, groupOrder()) < 0;
}

// SHA-512 output reduced mod L, as 32 little-endian bytes.
void hashModOrder(const QByteArray &hash, uint8_t out[32])
{
    Fe rem{0, 0, 0, 0};
    for (int i = 511; i >= 0; --i) {
        // rem = rem * 2 + bit; rem < L before, so rem < 2L after.
        uint64_t carry = (uint8_t(hash[i / 8]) >> (i % 8)) & 1;
        for (int limb = 0; limb < 4; ++limb) {
            const uint64_t next = rem[limb] >> 63;
            rem[limb] = (rem[limb] << 1) | carry;
            carry = next;
        }
        if (feCompare(rem, groupOrder()) >= 0) {
            uint64_t borrow = 0;
            for (int limb = 0; limb < 4; ++limb) {
                const unsigned __int128 diff = (unsigned __int128)rem[limb] - groupOrder()[limb] - borrow;
                rem[limb] = uint64_t(diff);
                borrow = diff > (unsigned __int128)UINT64_MAX ? 1 : 0;
            }
        }
    }
    for (int i = 0; i < 4; ++i)
        std::memcpy(out + 8 * i, &rem[i], 8);
}

} // namespace

QByteArray UpdateSignature::publicKey()
{
#ifdef LANGPLAYER_UPDATE_PUBLIC_KEY_HEX
    const QByteArray hex = QByteArrayLiteral(LANGPLAYER_UPDATE_PUBLIC_KEY_HEX);
#else
    const QByteArray hex = QByteArray(kPublicKeyHex);
#endif
    const QByteArray key = QByteArray::fromHex(hex.trimmed());
    return key.size() == 32 ? key : QByteArray();
}

bool UpdateSignature::required()
{
    return !publicKey().isEmpty();
}

bool UpdateSignature::verifyMetadata(const QByteArray &metadata, const QByteArray &signatureBase64)
{
    const QByteArray key = publicKey();
    if (key.isEmpty())
        return false;
    const QByteArray signature = QByteArray::fromBase64(signatureBase64.trimmed());
    return verifyEd25519(key, metadata, signature);
}

bool UpdateSignature::verifyEd25519(const QByteArray &publicKey, const QByteArray &message, const QByteArray &signature)
{
    if (publicKey.size() != 32 || signature.size() != 64)
        return false;
    const auto *sig = reinterpret_cast<const uint8_t *>(signature.constData());
    if (!scalarLessThanOrder(sig + 32))
        return false;
    Point a;
    Point r;
    Point base;
    static const uint8_t baseCompressed[32] = {0x58, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
                                               0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
                                               0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66};
    if (!decodePoint(reinterpret_cast<const uint8_t *>(publicKey.constData()), &a) || !decodePoint(sig, &r) ||
        !decodePoint(baseCompressed, &base))
        return false;

    QCryptographicHash hash(QCryptographicHash::Sha512);
    hash.addData(signature.first(32));
    hash.addData(publicKey);
    hash.addData(message);
    uint8_t k[32];
    hashModOrder(hash.result(), k);

    const Point left = scalarMul(base, sig + 32);
    const Point right = pointAdd(r, scalarMul(a, k));
    return pointsEqual(left, right);
}
