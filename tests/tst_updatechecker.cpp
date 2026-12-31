#include "updatechecker.h"
#include "updatesignature.h"

#include <QtTest>

class TestUpdateChecker : public QObject
{
    Q_OBJECT

private slots:
    void newerVersion();
    void sameOrOlderVersion();
    void unparseableVersion();
    void ed25519Rfc8032Vectors();
    void ed25519RejectsTampering();
    void signatureInactiveUntilKeyConfigured();
};

void TestUpdateChecker::newerVersion()
{
    QVERIFY(UpdateChecker::isNewer(QStringLiteral("v0.1.4"), QStringLiteral("0.1.3")));
    QVERIFY(UpdateChecker::isNewer(QStringLiteral("0.2.0"), QStringLiteral("0.1.9")));
    QVERIFY(UpdateChecker::isNewer(QStringLiteral("v1.0.0"), QStringLiteral("0.9.9")));
}

void TestUpdateChecker::sameOrOlderVersion()
{
    QVERIFY(!UpdateChecker::isNewer(QStringLiteral("v0.1.3"), QStringLiteral("0.1.3")));
    QVERIFY(!UpdateChecker::isNewer(QStringLiteral("v0.1.2"), QStringLiteral("0.1.3")));
}

void TestUpdateChecker::unparseableVersion()
{
    QVERIFY(!UpdateChecker::isNewer(QStringLiteral("latest"), QStringLiteral("0.1.3")));
    QVERIFY(!UpdateChecker::isNewer(QString(), QStringLiteral("0.1.3")));
}

QTEST_GUILESS_MAIN(TestUpdateChecker)

// RFC 8032 section 7.1 test vectors (verify-only use).
void TestUpdateChecker::ed25519Rfc8032Vectors()
{
    // TEST 1: empty message.
    QVERIFY(UpdateSignature::verifyEd25519(
        QByteArray::fromHex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a"), QByteArray(),
        QByteArray::fromHex("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                            "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b")));
    // TEST 2: one-byte message 0x72.
    QVERIFY(UpdateSignature::verifyEd25519(
        QByteArray::fromHex("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c"),
        QByteArray::fromHex("72"),
        QByteArray::fromHex("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
                            "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00")));
    // TEST 3: two-byte message 0xaf82.
    QVERIFY(UpdateSignature::verifyEd25519(
        QByteArray::fromHex("fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025"),
        QByteArray::fromHex("af82"),
        QByteArray::fromHex("6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3"
                            "ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a")));
}

void TestUpdateChecker::ed25519RejectsTampering()
{
    const QByteArray key = QByteArray::fromHex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    QByteArray signature = QByteArray::fromHex("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                                               "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    // Changed message, changed signature byte, wrong key, bad sizes.
    QVERIFY(!UpdateSignature::verifyEd25519(key, QByteArrayLiteral("{\"tag\":\"v9.9.9\"}"), signature));
    signature[10] = char(signature[10] ^ 1);
    QVERIFY(!UpdateSignature::verifyEd25519(key, QByteArray(), signature));
    QVERIFY(!UpdateSignature::verifyEd25519(
        QByteArray(32, '\x01'), QByteArray(),
        QByteArray::fromHex("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                            "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b")));
    QVERIFY(!UpdateSignature::verifyEd25519(key, QByteArray(), QByteArray(63, '\x00')));
    QVERIFY(!UpdateSignature::verifyEd25519(QByteArray(31, '\x00'), QByteArray(), QByteArray(64, '\x00')));
}

void TestUpdateChecker::signatureInactiveUntilKeyConfigured()
{
    // With no public key built in (#189), verification must say so
    // honestly instead of pretending, and verifyMetadata must refuse.
    // With Palash's key built in, it is required and a bogus signature
    // still refuses. The define is private to the core target, so this
    // branches on the runtime state instead of the preprocessor.
    if (UpdateSignature::required()) {
        QCOMPARE(UpdateSignature::publicKey().size(), 32);
    } else {
        QVERIFY(UpdateSignature::publicKey().isEmpty());
    }
    QVERIFY(!UpdateSignature::verifyMetadata(QByteArrayLiteral("{}"), QByteArrayLiteral("AAAA")));
}
#include "tst_updatechecker.moc"
