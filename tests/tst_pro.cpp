#include "dictionarypacks.h"
#include "plugins.h"
#include "proservice.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSettings>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>
#include <QUrlQuery>

// LangPlayer Pro desktop client: signed offline token, private signed
// package check, and add-on gating. The token/package signatures below
// were made with a throwaway Ed25519 key (public half here); no real
// licence or plugin signing key exists in the repo.

// Minimal fake account server: queued JSON replies, captured requests.
// Exercises the real ProService HTTP contract (paths, headers, error
// handling) without a live server.
class FakeAccountServer : public QObject
{
    Q_OBJECT
public:
    QTcpServer server;
    QList<QPair<int, QByteArray>> replies;
    QStringList requests;

    bool listen() { return server.listen(QHostAddress::LocalHost, 0); }
    QString url() const { return QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()); }
    void queue(int status, const QJsonObject &json)
    {
        replies.append({status, QJsonDocument(json).toJson(QJsonDocument::Compact)});
    }
    void queueCaptured(const QJsonObject &record)
    {
        queue(record.value(QStringLiteral("http_status")).toInt(), record.value(QStringLiteral("body")).toObject());
    }

private slots:
    void onConnection()
    {
        QTcpSocket *socket = server.nextPendingConnection();
        auto *buffer = new QByteArray;
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer] {
            *buffer += socket->readAll();
            const int headEnd = buffer->indexOf("\r\n\r\n");
            if (headEnd < 0)
                return;
            int length = 0;
            for (const QByteArray &line : buffer->left(headEnd).split('\n')) {
                if (line.toLower().startsWith("content-length:"))
                    length = line.mid(15).trimmed().toInt();
            }
            if (buffer->size() < headEnd + 4 + length)
                return;
            requests.append(QString::fromUtf8(*buffer));
            delete buffer;
            const auto reply = replies.isEmpty() ? QPair<int, QByteArray>{500, "{}"} : replies.takeFirst();
            socket->write(QByteArrayLiteral("HTTP/1.1 ") + QByteArray::number(reply.first) +
                          QByteArrayLiteral(" X\r\nContent-Type: application/json\r\n"
                                            "Content-Length: ") +
                          QByteArray::number(reply.second.size()) + QByteArrayLiteral("\r\nConnection: close\r\n\r\n") +
                          reply.second);
            socket->disconnectFromHost();
        });
    }

public:
    explicit FakeAccountServer(QObject *parent = nullptr)
        : QObject(parent)
    {
        connect(&server, &QTcpServer::newConnection, this, &FakeAccountServer::onConnection);
    }
};

class TestPro : public QObject
{
    Q_OBJECT

    static QByteArray testKey()
    {
        return QByteArray::fromHex("9bab975aab32d27b1bce51f0f8cfbb0df090f93ca296dbe3b880cff69d78629d");
    }
    // Rotation fixtures: two more throwaway keys (private halves
    // discarded; public halves are on the CMake sandbox denylist).
    static QByteArray rotationKeyA()
    {
        return QByteArray::fromHex("7ff9b1f6c494eaa7fd1eccfd48bca136c1a66ea67eab4fc189b42a5e4ed042ad");
    }
    static QByteArray rotationKeyB()
    {
        return QByteArray::fromHex("c166ca097d584459021c1419bbf46655cc755fbe89d8ed5caf706d7f95357cf9");
    }
    // Payload: v1, palash@example.com, plan pro, device-1,
    // iat 1700000000, exp iat+90d, pro_until iat+180d.
    static QString testToken()
    {
        return QStringLiteral(
            "eyJ2IjoxLCJzdWIiOiI0MiIsImVtYWlsIjoicGFsYXNoQGV4YW1wbGUuY29tIiwicGxhbiI6InBybyIsImRldmljZV9pZCI6ImRldmljZS"
            "0xIiwiaWF0IjoxNzAwMDAwMDAwLCJleHAiOjE3MDc3NzYwMDAsInByb191bnRpbCI6MTcxNTU1MjAwMH0"
            ".kIgDLJ7KVc8oCn8DpjvLcWnlPEcw5yg2NByVilYZqXMHU7udP1NMGn--XDAXekjkJzpcJhujFn0kB0PfWCz_BA");
    }

public slots:
    void captureOpenedUrl(const QUrl &url) { m_openedUrl = url; }

private:
    QUrl m_openedUrl;

    static QString capturedAnswersDir()
    {
#ifdef LANGPLAYER_ACCOUNT_ANSWERS_DIR
        return QStringLiteral(LANGPLAYER_ACCOUNT_ANSWERS_DIR);
#else
        return QDir(QCoreApplication::applicationDirPath())
            .filePath(QStringLiteral("../tests/fixtures/account-answers"));
#endif
    }

    // The saved answers were captured at 2026-12-31T22:35:39Z; their
    // Pro passes and paid periods end in January/February 2027.
    // Freezing the test clock an hour after capture keeps replaying
    // them proving the same states after those dates pass, instead
    // of the suite starting to fail on a calendar date.
    static constexpr qint64 kCapturedNow = 1798756539 + 3600;

    static QJsonObject loadCapturedAnswer(const QString &name)
    {
        const QString path = QDir(capturedAnswersDir()).filePath(name + QStringLiteral(".json"));
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            QTest::qFail(qPrintable(QStringLiteral("missing captured server answer: %1").arg(path)), __FILE__,
                         __LINE__);
            return {};
        }
        QJsonParseError parseError;
        const QJsonObject record = QJsonDocument::fromJson(file.readAll(), &parseError).object();
        if (parseError.error != QJsonParseError::NoError || record.isEmpty()) {
            QTest::qFail(
                qPrintable(QStringLiteral("bad captured server answer %1: %2").arg(path, parseError.errorString())),
                __FILE__, __LINE__);
            return {};
        }
        return record;
    }

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("LangPlayer"));
        QCoreApplication::setApplicationName(QStringLiteral("LangPlayerTestPro"));
        QStandardPaths::setTestModeEnabled(true);
        // Match the computer id and throwaway licence key used when the
        // saved server answers were captured, so a real Pro pass verifies.
        QSettings().setValue(QStringLiteral("pro/deviceId"), QStringLiteral("desktop-fixture-pc"));
        const QJsonObject manifest = loadCapturedAnswer(QStringLiteral("manifest"));
        const QByteArray licenceKey = manifest.value(QStringLiteral("licence_public_key_hex")).toString().toLatin1();
        if (!licenceKey.isEmpty())
            qputenv("LANGPLAYER_PRO_PUBLIC_KEY_HEX", licenceKey);
        ProService::instance()->clearForTesting();
    }
    void init() { ProService::instance()->setNowForTesting(kCapturedNow); }
    void cleanup() { ProService::instance()->clearForTesting(); }

    void onboardingGateFreeProGuideAndExistingUser()
    {
        ProService *pro = ProService::instance();
        // First open, signed out: blocked, no guide yet.
        pro->setOnboardingForTesting(QString(), false, false, false);
        QVERIFY(pro->onboardingRequired());
        QVERIFY(!pro->guideRequired());
        // Free choice + Google sign-in: guide, then done forever.
        pro->setOnboardingForTesting(QStringLiteral("free"), false, true, false);
        QVERIFY(pro->onboardingRequired());
        QVERIFY(pro->guideRequired());
        pro->finishGuide();
        QVERIFY(!pro->onboardingRequired());
        // Pro choice signed in but unpaid: stays on Pro step, no guide.
        pro->setOnboardingForTesting(QStringLiteral("pro"), false, true, false);
        QVERIFY(pro->onboardingRequired());
        QVERIFY(!pro->guideRequired());
        // Switching to Free goes to the guide.
        pro->chooseAccount(QStringLiteral("free"));
        QVERIFY(pro->guideRequired());
        // Pro paid: guide once, then never again.
        pro->setOnboardingForTesting(QStringLiteral("pro"), false, true, true);
        QVERIFY(pro->guideRequired());
        pro->finishGuide();
        QVERIFY(!pro->onboardingRequired());
        // Existing signed-in user (guide already marked done): skip.
        pro->setOnboardingForTesting(QString(), true, true, false);
        QVERIFY(!pro->onboardingRequired());
        // #241: already Pro before any choice: direct main, no guide.
        pro->setOnboardingForTesting(QString(), false, true, true);
        QVERIFY(!pro->onboardingRequired());
        QVERIFY(!pro->guideRequired());
        // #241: new/Free account, no choice yet: Pro-or-Free choice,
        // no guide until Start free (or Pro paid).
        pro->setOnboardingForTesting(QString(), false, true, false);
        QVERIFY(pro->onboardingRequired());
        QVERIFY(!pro->guideRequired());
        QVERIFY(!pro->planChosen());
        pro->chooseAccount(QStringLiteral("free"));
        QVERIFY(pro->planChosen());
        QVERIFY(pro->guideRequired());
        pro->finishGuide();
        QVERIFY(!pro->onboardingRequired());
        // Sign-out after the guide: the Google gate returns, the
        // language screens and guide do not.
        pro->setOnboardingForTesting(QStringLiteral("free"), true, false, false);
        QVERIFY(pro->onboardingRequired());
        QVERIFY(!pro->guideRequired());
    }

    void tokenVerifiesAndCapsOfflineAt30Days()
    {
        ProService::Claims claims;
        QString error;
        const qint64 iat = 1700000000;
        QVERIFY2(ProService::verifyEntitlementToken(testToken(), testKey(), iat + 3600, QStringLiteral("device-1"),
                                                    &claims, &error),
                 qPrintable(error));
        QCOMPARE(claims.email, QStringLiteral("palash@example.com"));
        QCOMPARE(claims.proUntil, iat + 180 * 86400);
        // Signed exp was iat+90d: the client cap wins.
        QCOMPARE(claims.offlineUntil, iat + 30 * 86400);
    }

    void tokenRejectsTamperWrongDeviceAndWrongKey()
    {
        ProService::Claims claims;
        QString error;
        QString tampered = testToken();
        tampered[10] = tampered[10] == QChar('A') ? QChar('B') : QChar('A');
        QVERIFY(!ProService::verifyEntitlementToken(tampered, testKey(), 1700003600, QStringLiteral("device-1"),
                                                    &claims, &error));
        QVERIFY(!ProService::verifyEntitlementToken(testToken(), testKey(), 1700003600,
                                                    QStringLiteral("another-computer"), &claims, &error));
        QVERIFY(!ProService::verifyEntitlementToken(testToken(), QByteArray(32, '\x01'), 1700003600,
                                                    QStringLiteral("device-1"), &claims, &error));
        QVERIFY(!ProService::verifyEntitlementToken(QStringLiteral("not-a-token"), testKey(), 1700003600,
                                                    QStringLiteral("device-1"), &claims, &error));
        // Issued in the future (clock wound back before first use).
        QVERIFY(!ProService::verifyEntitlementToken(testToken(), testKey(), 1700000000 - 86400,
                                                    QStringLiteral("device-1"), &claims, &error));
    }

    void packageSignatureVerifies()
    {
        const QString sha = QString(64, QChar('a'));
        const QString signature =
            QStringLiteral("Su9BcOfgTydEQowxOJohM5jnWQzUpgUmlx1_NhfbW0cuiWao5v2neU6KZOvwcZLHfskWIdcWu8lPiQSQ7_nzCg");
        QVERIFY(ProService::verifyPackageSignature(QStringLiteral("org.langplayer.theme.glass"),
                                                   QStringLiteral("1.0.1"), sha, signature, testKey()));
        // Any change to id, version or checksum breaks it.
        QVERIFY(!ProService::verifyPackageSignature(QStringLiteral("org.langplayer.theme.other"),
                                                    QStringLiteral("1.0.1"), sha, signature, testKey()));
        QVERIFY(!ProService::verifyPackageSignature(QStringLiteral("org.langplayer.theme.glass"),
                                                    QStringLiteral("1.0.2"), sha, signature, testKey()));
        QVERIFY(!ProService::verifyPackageSignature(QStringLiteral("org.langplayer.theme.glass"),
                                                    QStringLiteral("1.0.1"), QString(64, QChar('b')), signature,
                                                    testKey()));
        QVERIFY(!ProService::verifyPackageSignature(QStringLiteral("org.langplayer.theme.glass"),
                                                    QStringLiteral("1.0.1"), sha, QString(), testKey()));
    }

    void rotationKidSelectsExactlyOneKey()
    {
        // kid is the server's formula: SHA-256 of the public key, 16 hex.
        QCOMPARE(ProService::keyId(rotationKeyA()), QStringLiteral("46b2fe713de84d39"));
        QCOMPARE(ProService::keyId(rotationKeyB()), QStringLiteral("2d26facc0cda61c0"));
        QCOMPARE(ProService::keyId(testKey()), QStringLiteral("828267ce82562cf4"));
        const QList<QByteArray> both{rotationKeyA(), rotationKeyB()};
        ProService::Claims claims;
        QString error;
        // Token signed by B, kid naming B: verifies against the list.
        const QString tokenB =
            QStringLiteral("eyJ2IjoxLCJzdWIiOiI0MiIsImVtYWlsIjoicGFsYXNoQGV4YW1wbGUuY29tIiwicGxhbiI6InBybyIsImRldmljZV9"
                           "pZCI6ImRldmljZS0xIiwiaWF0IjoxNzAwMDAwMDAwLCJleHAiOjE3MDc3NzYwMDAsInByb191bnRpbCI6MTcxNTU1Mj"
                           "AwMCwia2lkIjoiMmQyNmZhY2MwY2RhNjFjMCJ9"
                           ".whywBqpMjS-BaxlyvTNVzwjVNosWPGmd1HWkVqPzl8BNxupisAKoWRvx5doNfRZJe25qs9QSAr_Q6j6oH9B3Ag");
        QVERIFY2(
            ProService::verifyEntitlementToken(tokenB, both, 1700003600, QStringLiteral("device-1"), &claims, &error),
            qPrintable(error));
        QCOMPARE(claims.kid, QStringLiteral("2d26facc0cda61c0"));
        // Same list without B: kid names an untrusted key, refused.
        QVERIFY(!ProService::verifyEntitlementToken(tokenB, QList<QByteArray>{rotationKeyA()}, 1700003600,
                                                    QStringLiteral("device-1"), &claims, &error));
        // Signed by B but kid naming A: only A is tried, so it fails
        // even though B is trusted — kid confusion cannot widen trust.
        const QString tokenWrongKid =
            QStringLiteral("eyJ2IjoxLCJzdWIiOiI0MiIsImVtYWlsIjoicGFsYXNoQGV4YW1wbGUuY29tIiwicGxhbiI6InBybyIsImRldmljZV9"
                           "pZCI6ImRldmljZS0xIiwiaWF0IjoxNzAwMDAwMDAwLCJleHAiOjE3MDc3NzYwMDAsInByb191bnRpbCI6MTcxNTU1Mj"
                           "AwMCwia2lkIjoiNDZiMmZlNzEzZGU4NGQzOSJ9"
                           ".5RWn8aR0FyAvCCYfL777cB_RG_XPvoA1KzpY_JaOX4TgdfWnWmhTdQoPFbPLfn736lwF6sY0myRWktnVNDPQCw");
        QVERIFY(!ProService::verifyEntitlementToken(tokenWrongKid, both, 1700003600, QStringLiteral("device-1"),
                                                    &claims, &error));
        // Unknown kid: refused outright.
        const QString tokenUnknownKid =
            QStringLiteral("eyJ2IjoxLCJzdWIiOiI0MiIsImVtYWlsIjoicGFsYXNoQGV4YW1wbGUuY29tIiwicGxhbiI6InBybyIsImRldmljZV9"
                           "pZCI6ImRldmljZS0xIiwiaWF0IjoxNzAwMDAwMDAwLCJleHAiOjE3MDc3NzYwMDAsInByb191bnRpbCI6MTcxNTU1Mj"
                           "AwMCwia2lkIjoiMDAwMDAwMDAwMDAwMDAwMCJ9"
                           ".YUPDLa2bv7uA7QaL1DnXUBJniw-OaqZ1iJqRX_rA9S33IKcj1A8oNYlA9RFEcODrjOfGUZmyAA_NXwUmikp_Cw");
        QVERIFY(!ProService::verifyEntitlementToken(tokenUnknownKid, both, 1700003600, QStringLiteral("device-1"),
                                                    &claims, &error));
        // No kid (older server): the whole list is tried.
        QVERIFY(ProService::verifyEntitlementToken(testToken(), QList<QByteArray>{rotationKeyA(), testKey()},
                                                   1700003600, QStringLiteral("device-1"), &claims, &error));
        // Package signatures follow the same kid rule.
        const QString sha = QString(64, QChar('a'));
        const QString sigA =
            QStringLiteral("S2p7R3uBVZda1nBMdWo4zHnRIx4UZmvtGNqdNybnjuOSmTCxwmCtf2Do8G5_y9lSEFrlxOhStr9i2yiGe2jpDA");
        QVERIFY(ProService::verifyPackageSignature(QStringLiteral("org.langplayer.theme.glass"),
                                                   QStringLiteral("1.0.1"), sha, sigA, both,
                                                   QStringLiteral("46b2fe713de84d39")));
        QVERIFY(!ProService::verifyPackageSignature(QStringLiteral("org.langplayer.theme.glass"),
                                                    QStringLiteral("1.0.1"), sha, sigA, both,
                                                    QStringLiteral("2d26facc0cda61c0")));
        QVERIFY(ProService::verifyPackageSignature(QStringLiteral("org.langplayer.theme.glass"),
                                                   QStringLiteral("1.0.1"), sha, sigA, both));
        QVERIFY(!ProService::verifyPackageSignature(QStringLiteral("org.langplayer.theme.glass"),
                                                    QStringLiteral("1.0.1"), sha, sigA, both,
                                                    QStringLiteral("0000000000000000")));
    }

    void productionPolicyRefusesSandboxAndEnvOverrides()
    {
        // Server: production allows only the production account host.
        QVERIFY(ProService::isAllowedServerUrl(QStringLiteral("https://account.palashh.com.bd"), true));
        QVERIFY(!ProService::isAllowedServerUrl(QStringLiteral("https://account.palashh.com.bd:8443"), true));
        QVERIFY(!ProService::isAllowedServerUrl(QStringLiteral("https://sandbox.example.com"), true));
        QVERIFY(!ProService::isAllowedServerUrl(QStringLiteral("http://127.0.0.1:8080"), true));
        QVERIFY(!ProService::isAllowedServerUrl(QStringLiteral("http://localhost:8080"), true));
        // Checkout: no sandbox Paddle page from a production build.
        QVERIFY(ProService::isAllowedCheckoutUrl(QStringLiteral("https://checkout.paddle.com/x"), true));
        QVERIFY(!ProService::isAllowedCheckoutUrl(QStringLiteral("https://sandbox-checkout.paddle.com/x"), true));
        QVERIFY(!ProService::isAllowedCheckoutUrl(
            QStringLiteral("https://langplayer.palashh.com.bd/checkout.html?env=sandbox&_ptxn=t"), true));
        QVERIFY(ProService::isAllowedCheckoutUrl(
            QStringLiteral("https://langplayer.palashh.com.bd/checkout.html?_ptxn=t"), true));
        // Keys: production ignores the environment list entirely;
        // dev/sandbox prefers it; a malformed list never half-applies.
        const QString builtIn = QString::fromLatin1(rotationKeyA().toHex());
        const QByteArray env = rotationKeyB().toHex();
        QCOMPARE(ProService::resolvePublicKeys(builtIn, env, true), QList<QByteArray>{rotationKeyA()});
        QCOMPARE(ProService::resolvePublicKeys(builtIn, env, false), QList<QByteArray>{rotationKeyB()});
        QCOMPARE(ProService::resolvePublicKeys(builtIn, QByteArray("not-hex"), false),
                 QList<QByteArray>{rotationKeyA()});
        QCOMPARE(ProService::resolvePublicKeys(QString(), env, true), QList<QByteArray>{});
        const QString both = builtIn + u',' + QString::fromLatin1(rotationKeyB().toHex());
        QCOMPARE(ProService::resolvePublicKeys(both, QByteArray(), true),
                 QList<QByteArray>({rotationKeyA(), rotationKeyB()}));
#ifndef LANGPLAYER_PRODUCTION_BUILD
        // Sandbox server selected but launcher forgot both key
        // variables: the sandbox public keys apply, so a paid
        // sandbox account can actually install add-ons.
        const QByteArray oldUrl = qgetenv("LANGPLAYER_ACCOUNT_URL");
        const QByteArray oldLicence = qgetenv("LANGPLAYER_PRO_PUBLIC_KEY_HEX");
        const QByteArray oldPlugin = qgetenv("LANGPLAYER_PLUGIN_PUBLIC_KEY_HEX");
        qputenv("LANGPLAYER_ACCOUNT_URL", "https://sandbox-account.palashh.com.bd");
        qunsetenv("LANGPLAYER_PRO_PUBLIC_KEY_HEX");
        qunsetenv("LANGPLAYER_PLUGIN_PUBLIC_KEY_HEX");
        QCOMPARE(ProService::keyId(ProService::licencePublicKey()), QStringLiteral("666aa334b694de3e"));
        QCOMPARE(ProService::keyId(ProService::pluginPublicKey()), QStringLiteral("60983b830d13f208"));
        qputenv("LANGPLAYER_ACCOUNT_URL", oldUrl);
        qputenv("LANGPLAYER_PRO_PUBLIC_KEY_HEX", oldLicence);
        qputenv("LANGPLAYER_PLUGIN_PUBLIC_KEY_HEX", oldPlugin);
#endif
    }

    void serverAndCheckoutUrlsAreRestricted()
    {
        QVERIFY(ProService::isAllowedServerUrl(QStringLiteral("https://account.palashh.com.bd"), false));
        QVERIFY(ProService::isAllowedServerUrl(QStringLiteral("http://127.0.0.1:8080"), false));
        QVERIFY(ProService::isAllowedServerUrl(QStringLiteral("http://localhost:8080"), false));
        QVERIFY(!ProService::isAllowedServerUrl(QStringLiteral("http://account.palashh.com.bd"), false));
        QVERIFY(!ProService::isAllowedServerUrl(QStringLiteral("https://user:pass@example.com"), false));
        QVERIFY(ProService::isAllowedCheckoutUrl(QStringLiteral("https://checkout.paddle.com/checkout"), false));
        QVERIFY(ProService::isAllowedCheckoutUrl(QStringLiteral("https://sandbox-checkout.paddle.com/x"), false));
        QVERIFY(!ProService::isAllowedCheckoutUrl(QStringLiteral("https://paddle.com.evil.example/x"), false));
        QVERIFY(!ProService::isAllowedCheckoutUrl(QStringLiteral("http://checkout.paddle.com/x"), false));
        QVERIFY(ProService::isAllowedCheckoutUrl(
            QStringLiteral("https://langplayer.palashh.com.bd/checkout.html?env=sandbox&_ptxn=txn_123"), false));
        QVERIFY(!ProService::isAllowedCheckoutUrl(
            QStringLiteral("https://langplayer.palashh.com.bd.evil.example/checkout.html"), false));
        QVERIFY(!ProService::isAllowedCheckoutUrl(
            QStringLiteral("https://evil.langplayer.palashh.com.bd/checkout.html"), false));
        QVERIFY(
            !ProService::isAllowedCheckoutUrl(QStringLiteral("https://langplayer.palashh.com.bd/other.html"), false));
        QVERIFY(
            !ProService::isAllowedCheckoutUrl(QStringLiteral("http://langplayer.palashh.com.bd/checkout.html"), false));
    }

    void addonsLockedWithoutProAndPausedOnExpiry()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const QString pluginDir = dir.filePath(QStringLiteral("test.source"));
        QVERIFY(QDir().mkpath(pluginDir));
        QFile manifest(pluginDir + QStringLiteral("/plugin.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        manifest.write("{\"id\":\"test.source\",\"name\":\"Test Source\",\"version\":\"1.0.0\","
                       "\"apiVersion\":1,\"hosts\":[\"example.com\"],"
                       "\"entry\":{\"type\":\"python\",\"file\":\"main.py\"}}");
        manifest.close();
        QFile entry(pluginDir + QStringLiteral("/main.py"));
        QVERIFY(entry.open(QIODevice::WriteOnly));
        entry.write("print('{}')");
        entry.close();

        Plugins plugins(nullptr);
        QCOMPARE(plugins.plugins().size(), 1); // installed list still shows
        // Locked: no match, no feature availability, run refused plainly.
        QVERIFY(!ProService::instance()->isActive());
        QVERIFY(plugins.match(QUrl(QStringLiteral("https://example.com/watch/1"))) == nullptr);
        QVERIFY(!plugins.translationAvailable());
        QVERIFY(!plugins.speechAvailable());
        QVERIFY(!plugins.themeAvailable());
        QVERIFY(plugins.pluginsOfType(QStringLiteral("translate")).isEmpty());
        QString runError;
        bool runDone = false;
        Plugins::Plugin fixture;
        fixture.id = QStringLiteral("test.source");
        fixture.type = QStringLiteral("source");
        plugins.runTyped(fixture, {}, 1000, [&](const QJsonObject &, const QString &error) {
            runError = error;
            runDone = true;
        });
        QVERIFY(runDone);
        QVERIFY(runError.contains(QStringLiteral("Pro")));
        // Install/update refused before any network use.
        plugins.installFromRegistry(QStringLiteral("test.source"));
        QVERIFY(plugins.status().contains(QStringLiteral("Pro")));
        plugins.checkUpdate(QStringLiteral("test.source"));
        QVERIFY(plugins.status().contains(QStringLiteral("Pro")));
        // Dictionary packs paused too.
        QVERIFY(!DictionaryPacks::instance()->lookup(QStringLiteral("hola"), QStringLiteral("es")).found());

        // Pro active: the same installed add-on is usable again.
        ProService::instance()->setActiveForTesting(true);
        QVERIFY(plugins.match(QUrl(QStringLiteral("https://example.com/watch/1"))) != nullptr);

        // Expired: paused again, installed list untouched.
        ProService::instance()->setActiveForTesting(false, true);
        QVERIFY(ProService::instance()->expired());
        QVERIFY(plugins.match(QUrl(QStringLiteral("https://example.com/watch/1"))) == nullptr);
        QCOMPARE(plugins.plugins().size(), 1);
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    void monthlyAccountCheckDueOnceAMonth()
    {
        const qint64 now = 1800000000;
        QVERIFY(ProService::monthlyCheckDue(0, now));                // never checked
        QVERIFY(!ProService::monthlyCheckDue(now - 24 * 3600, now)); // yesterday
        QVERIFY(!ProService::monthlyCheckDue(now - 29 * 24 * 3600, now));
        QVERIFY(ProService::monthlyCheckDue(now - 30 * 24 * 3600, now));
    }

    void catalogFlagsSignatureAndFreeAddonGate()
    {
        // #255: flags grant only when server-signed. Throwaway key.
        const QByteArray key = QByteArray::fromHex("03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8");
        const QString sha = QStringLiteral("f16d05ec6b29248d2c61adb1e9263f78e4f7bace1b955014a2d17872cfe4064d");
        const QString sig =
            QStringLiteral("_t2C4RwL2GmL6UDdYG6BmmUuYCyP9JOUQ5-EOmFP-dqDoCr-isJHaI4ByjTTUH2aYyjz8gC4S0vw5ymLiB53Dw");
        QVERIFY(ProService::verifyCatalogFlagsSignature(QStringLiteral("test.free"), QStringLiteral("1.0.0"), sha, true,
                                                        true, true, sig, {key}));
        // Flipping any flag, id or version breaks it: desktop cannot
        // self-grant free from registry/manifest words.
        QVERIFY(!ProService::verifyCatalogFlagsSignature(QStringLiteral("test.free"), QStringLiteral("1.0.0"), sha,
                                                         false, true, true, sig, {key}));
        QVERIFY(!ProService::verifyCatalogFlagsSignature(QStringLiteral("test.pro"), QStringLiteral("1.0.0"), sha, true,
                                                         true, true, sig, {key}));
        QVERIFY(!ProService::verifyCatalogFlagsSignature(QStringLiteral("test.free"), QStringLiteral("1.0.1"), sha,
                                                         true, true, true, sig, {key}));
        QVERIFY(!ProService::verifyCatalogFlagsSignature(QStringLiteral("test.free"), QStringLiteral("1.0.0"), sha,
                                                         true, true, true, QString(), {key}));
        QVERIFY(Plugins::catalogFlagsAllow(false, true));
        QVERIFY(!Plugins::catalogFlagsAllow(false, false));
        QVERIFY(Plugins::catalogFlagsAllow(true, false));
    }

    void freeFlaggedAddonRunsWithoutProProAddonStaysLocked()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const auto writeAddon = [&dir](const QString &id, bool freeFlags) {
            const QString pluginDir = dir.filePath(id);
            QVERIFY(QDir().mkpath(pluginDir));
            QFile manifest(pluginDir + QStringLiteral("/plugin.json"));
            QVERIFY(manifest.open(QIODevice::WriteOnly));
            manifest.write(QStringLiteral("{\"id\":\"%1\",\"name\":\"%1\",\"version\":\"1.0.0\","
                                          "\"apiVersion\":1,\"type\":\"dictionary\",\"languages\":[\"*\"],"
                                          "\"entry\":{\"type\":\"python\",\"file\":\"main.py\"}}")
                               .arg(id)
                               .toUtf8());
            manifest.close();
            QFile entry(pluginDir + QStringLiteral("/main.py"));
            QVERIFY(entry.open(QIODevice::WriteOnly));
            entry.write("import json,sys\nsys.stdin.read()\nprint(json.dumps({'ok':True}))\n");
            entry.close();
            if (freeFlags) {
                QFile marker(pluginDir + QStringLiteral("/.langplayer-signed.json"));
                QVERIFY(marker.open(QIODevice::WriteOnly));
                marker.write("{\"id\":\"" + id.toUtf8() +
                             "\",\"version\":\"1.0.0\",\"flags\":{\"free\":true,\"hidden\":true,"
                             "\"autoInstall\":true}}");
                marker.close();
            }
        };
        writeAddon(QStringLiteral("test.free"), true);
        writeAddon(QStringLiteral("test.pro"), false);
        ProService::instance()->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        QVERIFY(ProService::instance()->signedIn());
        QVERIFY(!ProService::instance()->isActive());
        Plugins plugins(nullptr);
        QVERIFY(plugins.dictionaryAvailable());
        const auto providers = plugins.providersFor(QStringLiteral("dictionary"));
        QCOMPARE(providers.size(), 1);
        QCOMPARE(providers.first().id, QStringLiteral("test.free"));
        // Hidden/free flags surface for QML (Words on/off, no list row).
        bool sawHidden = false;
        for (const QVariant &v : plugins.plugins()) {
            const QVariantMap row = v.toMap();
            if (row.value(QStringLiteral("id")).toString() == QStringLiteral("test.free"))
                sawHidden = row.value(QStringLiteral("hidden")).toBool() &&
                            row.value(QStringLiteral("free")).toBool() && row.value(QStringLiteral("allowed")).toBool();
            if (row.value(QStringLiteral("id")).toString() == QStringLiteral("test.pro"))
                QVERIFY(!row.value(QStringLiteral("allowed")).toBool());
        }
        QVERIFY(sawHidden);
        // Free user cannot switch a Pro add-on on.
        plugins.setEnabled(QStringLiteral("test.pro"), false);
        plugins.setEnabled(QStringLiteral("test.pro"), true);
        QVERIFY(plugins.status().contains(QStringLiteral("Pro")));
        // Offline dictionary packs stay Pro in Free.
        QVERIFY(!DictionaryPacks::instance()->lookup(QStringLiteral("hola"), QStringLiteral("es")).found());
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    void freeUserCannotInstallProAddon()
    {
        // Server decides (#255): signed-in Free asks, server 403
        // pro_required, nothing downloads. Registry free words alone
        // never install a Pro add-on.
        FakeAccountServer fake;
        QVERIFY(fake.listen());
        ProService *pro = ProService::instance();
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        pro->setServerUrlForTesting(fake.url());
        fake.queue(403, {{QStringLiteral("error"), QStringLiteral("pro_required")},
                         {QStringLiteral("message"), QStringLiteral("Plugins need Pro.")}});
        bool done = false;
        QString error;
        pro->requestPluginDownload(QStringLiteral("test.pro"), QStringLiteral("plugin"),
                                   [&](const ProService::Download &, const QString &e) {
                                       error = e;
                                       done = true;
                                   });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(error.contains(QStringLiteral("Pro")));
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/plugins/download")));
    }

    void registryListsOfficialOnly()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString registryPath = dir.filePath(QStringLiteral("registry.json"));
        QFile file(registryPath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(
            "{\"plugins\": [{\"id\": \"official.one\", \"name\": \"Official One\", \"official\": true, \"kind\": "
            "\"plugin\", \"type\": \"translate\", \"free\": true, \"hidden\": true, \"autoInstall\": true, "
            "\"latestUrl\": \"https://example.com/latest.json\"}, {\"id\": "
            "\"org.langplayer.source.example\", \"name\": \"Example Source (for add-on makers)\", \"official\": false, "
            "\"kind\": \"plugin\", \"type\": \"source\", \"latestUrl\": \"https://example.com/latest.json\"}, {\"id\": "
            "\"community.one\", \"name\": \"Community One\", \"kind\": \"plugin\", \"latestUrl\": "
            "\"https://example.com/latest.json\"}]}");
        file.close();
        qputenv("LANGPLAYER_REGISTRY_URL", QUrl::fromLocalFile(registryPath).toString().toUtf8());
        Plugins plugins(nullptr);
        plugins.refreshRegistry();
        QTRY_VERIFY_WITH_TIMEOUT(plugins.registryLoaded(), 10000);
        const QVariantList registry = plugins.registry();
        QCOMPARE(registry.size(), 1);
        QCOMPARE(registry.first().toMap().value(QStringLiteral("id")).toString(), QStringLiteral("official.one"));
        QVERIFY(registry.first().toMap().value(QStringLiteral("free")).toBool());
        QVERIFY(registry.first().toMap().value(QStringLiteral("hidden")).toBool());
        QVERIFY(registry.first().toMap().value(QStringLiteral("autoInstall")).toBool());
        // No public download link is kept for installs any more.
        QVERIFY(registry.first().toMap().value(QStringLiteral("latestUrl")).toString().isEmpty());
        qunsetenv("LANGPLAYER_REGISTRY_URL");
    }
    // Client/server contract against a fake account server: a 403 code
    // refusal must not sign the user out, pro:false clears a stored
    // token, device_limit keeps a pending session + device list, and a
    // signed plugin download answer is verified before use.
    void accountContractAgainstFakeServer()
    {
        FakeAccountServer fake;
        QVERIFY(fake.listen());
        ProService *pro = ProService::instance();
        pro->setServerUrlForTesting(fake.url());
        pro->setActiveForTesting(true);
        QVERIFY(pro->signedIn() && pro->isActive());

        // Redeem refused for a different email: message shown, session kept.
        // (Signed-in Free here: an owned Pro is blocked locally before
        // any code is sent, covered in onboardingExistingProRoomAndNoRoom.)
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        pro->setServerUrlForTesting(fake.url());
        fake.queue(403, {{QStringLiteral("error"), QStringLiteral("code_email_mismatch")},
                         {QStringLiteral("message"), QStringLiteral("This code was made for a different email.")}});
        pro->redeemCode(QStringLiteral("LP-XXXX-XXXX-XXXX"));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->status().contains(QStringLiteral("different email")));
        QVERIFY(pro->signedIn());
        QVERIFY(!pro->isActive());
        pro->setActiveForTesting(true);
        pro->setServerUrlForTesting(fake.url());
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/redeem")));
        QVERIFY(fake.requests.last().toLower().contains(QStringLiteral("authorization: bearer ")));
        QVERIFY(fake.requests.last().toLower().contains(QStringLiteral("x-langplayer-device-id:")));

        // Refresh says Pro ended (refund/expiry): token cleared at once,
        // account/session kept. Real answer from the account server.
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("pro-ended")));
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(!pro->isActive());
        QVERIFY(pro->signedIn());
        // Free/expired: no device management, even if an old server
        // still sends a list.
        QVERIFY(!pro->deviceLimitApplies());
        QCOMPARE(pro->devices().size(), 0);
        const int requestsBefore = fake.requests.size();
        pro->removeDevice(QStringLiteral("dev1"));
        QCOMPARE(fake.requests.size(), requestsBefore);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("GET /api/me")));

        // Checkout not live yet: plain server message, still signed in.
        fake.queue(503, {{QStringLiteral("error"), QStringLiteral("payments_not_live")},
                         {QStringLiteral("message"), QStringLiteral("Payments are not live yet.")}});
        pro->checkout(QStringLiteral("monthly"));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QCOMPARE(pro->status(), QStringLiteral("Payments are not live yet."));
        QVERIFY(pro->signedIn());
        QVERIFY(fake.requests.last().contains(QStringLiteral("\"plan\":\"monthly\"")));

        // Device limit: real paused-here answer, pending session + 3 computers.
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("paused-here")));
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->deviceLimitReached());
        QVERIFY(pro->deviceLimitApplies());
        QVERIFY(pro->signedIn());
        // Pending cannot remove this computer (no request is sent).
        const int pendingRequests = fake.requests.size();
        pro->removeDevice(pro->deviceId());
        QCOMPARE(fake.requests.size(), pendingRequests);
        QVERIFY(!pro->isActive());
        QCOMPARE(pro->devices().size(), 3);
        QCOMPARE(pro->devicesMax(), 3);
        QCOMPARE(pro->deviceRemovalsUsed(), 0);
        QVERIFY(!pro->deviceRemovalLimitReached());
        // Same real answer with the removal cap reached (the captured
        // account had used none): plain note, Remove disabled in UI.
        QJsonObject capped = loadCapturedAnswer(QStringLiteral("paused-here"));
        QJsonObject cappedBody = capped.value(QStringLiteral("body")).toObject();
        cappedBody[QStringLiteral("device_removals")] =
            QJsonObject{{QStringLiteral("device_removals_used_30d"), 3},
                        {QStringLiteral("device_removals_max_30d"), 3},
                        {QStringLiteral("device_removal_next_allowed_at"), QStringLiteral("2027-01-30T00:00:00Z")}};
        capped[QStringLiteral("body")] = cappedBody;
        fake.queueCaptured(capped);
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->deviceLimitReached());
        QCOMPARE(pro->deviceRemovalsUsed(), 3);
        QVERIFY(pro->deviceRemovalLimitReached());
        QVERIFY(pro->deviceRemovalNote().contains(QStringLiteral("contact support")));
        // Server refusal is plain and keeps the pending session.
        fake.queue(429,
                   {{QStringLiteral("error"), QStringLiteral("device_removal_limit")},
                    {QStringLiteral("message"), QStringLiteral("You have removed 3 computers in the last 30 days.")}});
        pro->removeDevice(QStringLiteral("pc-3"));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->status().contains(QStringLiteral("last 30 days")));
        QVERIFY(pro->deviceLimitReached());

        // Removing one computer registers this one (real Pro answer).
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("pro")));
        pro->removeDevice(QStringLiteral("pc-3"));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(!pro->deviceLimitReached());
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/devices/remove")));
        QVERIFY(fake.requests.last().contains(QStringLiteral("\"device_id\":\"pc-3\"")));
        QCOMPARE(pro->deviceRemovalsUsed(), 0);
        QVERIFY(!pro->deviceRemovalLimitReached());
        QVERIFY(pro->deviceRemovalNote().isEmpty());

        // Signed plugin download: signature + kid verified with the
        // plugin key list before the URL is used.
        pro->setActiveForTesting(true);
        pro->setPluginKeysForTesting({rotationKeyA(), testKey()});
        const QString sha = QString(64, QChar('a'));
        fake.queue(200,
                   {{QStringLiteral("version"), QStringLiteral("1.0.1")},
                    {QStringLiteral("download_url"), fake.url() + QStringLiteral("/api/plugins/x/download?token=t")},
                    {QStringLiteral("sha256"), sha},
                    {QStringLiteral("kid"), QStringLiteral("828267ce82562cf4")},
                    {QStringLiteral("signature"),
                     QStringLiteral(
                         "Su9BcOfgTydEQowxOJohM5jnWQzUpgUmlx1_NhfbW0cuiWao5v2neU6KZOvwcZLHfskWIdcWu8lPiQSQ7_nzCg")}});
        ProService::Download download;
        QString downloadError;
        bool downloadDone = false;
        pro->requestPluginDownload(QStringLiteral("org.langplayer.theme.glass"), QStringLiteral("theme"),
                                   [&](const ProService::Download &d, const QString &e) {
                                       download = d;
                                       downloadError = e;
                                       downloadDone = true;
                                   });
        QTRY_VERIFY_WITH_TIMEOUT(downloadDone, 10000);
        QVERIFY2(downloadError.isEmpty(), qPrintable(downloadError));
        QCOMPARE(download.version, QStringLiteral("1.0.1"));
        QCOMPARE(download.sha256, sha);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/plugins/download")));
        QVERIFY(fake.requests.last().contains(QStringLiteral("\"kind\":\"theme\"")));
        QVERIFY(fake.requests.last().contains(QStringLiteral("\"platform\":\"")));

        // Pro required: server message, not "sign in again".
        fake.queue(403, {{QStringLiteral("error"), QStringLiteral("pro_required")},
                         {QStringLiteral("message"), QStringLiteral("Plugins need Pro.")}});
        downloadDone = false;
        downloadError.clear();
        pro->requestPluginDownload(QStringLiteral("org.langplayer.theme.glass"), QStringLiteral("theme"),
                                   [&](const ProService::Download &, const QString &e) {
                                       downloadError = e;
                                       downloadDone = true;
                                   });
        QTRY_VERIFY_WITH_TIMEOUT(downloadDone, 10000);
        QCOMPARE(downloadError, QStringLiteral("Plugins need Pro."));
        pro->setPluginKeysForTesting({});
    }

    // Cancel / keep Pro / manage billing / download my data /
    // delete account, against the same fake server and the exact
    // summary shape the account server sends. Refusals show the
    // server's plain message and never sign the user out; only a
    // successful delete clears the local account.
    void subscriptionAndAccountAgainstFakeServer()
    {
        // Billing links: Paddle https only, no sandbox in production.
        QVERIFY(ProService::isAllowedManageUrl(QStringLiteral("https://customer-portal.paddle.com/x"), true));
        QVERIFY(!ProService::isAllowedManageUrl(QStringLiteral("https://sandbox-customer-portal.paddle.com/x"), true));
        QVERIFY(ProService::isAllowedManageUrl(QStringLiteral("https://sandbox-customer-portal.paddle.com/x"), false));
        QVERIFY(!ProService::isAllowedManageUrl(QStringLiteral("https://paddle.com.evil.example/x"), false));
        QVERIFY(!ProService::isAllowedManageUrl(QStringLiteral("http://customer-portal.paddle.com/x"), false));
        QVERIFY(
            !ProService::isAllowedManageUrl(QStringLiteral("https://langplayer.palashh.com.bd/checkout.html"), false));

        FakeAccountServer fake;
        QVERIFY(fake.listen());
        ProService *pro = ProService::instance();
        pro->setServerUrlForTesting(fake.url());
        pro->setActiveForTesting(true);
        QVERIFY(!pro->subscriptionKnown());

        const QJsonObject activeSub{
            {QStringLiteral("has_subscription"), true},
            {QStringLiteral("status"), QStringLiteral("active")},
            {QStringLiteral("plan"), QStringLiteral("monthly")},
            {QStringLiteral("pro"), true},
            {QStringLiteral("current_period_end"), QStringLiteral("2027-01-15T00:00:00Z")},
            {QStringLiteral("cancel_at_period_end"), false},
            {QStringLiteral("scheduled_cancel_at"), QJsonValue()},
            {QStringLiteral("can_cancel"), true},
            {QStringLiteral("can_resume"), false},
            {QStringLiteral("manageable"), true},
            {QStringLiteral("note"), QStringLiteral("Subscription renews automatically. Cancel any time.")}};
        QJsonObject cancelledSub = activeSub;
        cancelledSub[QStringLiteral("cancel_at_period_end")] = true;
        cancelledSub[QStringLiteral("scheduled_cancel_at")] = QStringLiteral("2027-01-15T00:00:00Z");
        cancelledSub[QStringLiteral("can_cancel")] = false;
        cancelledSub[QStringLiteral("can_resume")] = true;
        cancelledSub[QStringLiteral("note")] =
            QStringLiteral("Cancelled: Pro stays on until the end of the paid period, then stops.");

        // The account answer carries the subscription summary.
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("pro")));
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->subscriptionKnown());
        QVERIFY(pro->hasSubscription());
        QCOMPARE(pro->subscriptionPlan(), QStringLiteral("monthly"));
        QVERIFY(pro->canCancelSubscription());
        QVERIFY(!pro->canResumeSubscription());
        QVERIFY(pro->canManageBilling());
        QVERIFY(!pro->cancelAtPeriodEnd());
        QVERIFY(pro->subscriptionBlocksDelete());
        // The app shows the period end in the local time zone. The saved
        // answer ends at 2027-01-31T22:35:39Z, which is still 31 January
        // in UTC and already 1 February in Dhaka (UTC+6).
        const QString expectedPeriodEnd = QDateTime::fromString(QStringLiteral("2027-01-31T22:35:39Z"), Qt::ISODate)
                                              .toLocalTime()
                                              .toString(QStringLiteral("d MMMM yyyy"));
        QCOMPARE(pro->subscriptionPeriodEndText(), expectedPeriodEnd);

        // Cancel: bare summary back, Pro stays on, delete unblocked.
        QJsonObject cancelAnswer = cancelledSub;
        cancelAnswer[QStringLiteral("ok")] = true;
        cancelAnswer[QStringLiteral("cancel_scheduled")] = true;
        cancelAnswer[QStringLiteral("message")] =
            QStringLiteral("Cancelled. Pro stays on until the end of the paid period, then stops. "
                           "You will not be charged again.");
        fake.queue(200, cancelAnswer);
        pro->cancelSubscription();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/subscription/cancel")));
        QVERIFY(pro->cancelAtPeriodEnd());
        QVERIFY(pro->canResumeSubscription());
        QVERIFY(!pro->canCancelSubscription());
        QVERIFY(!pro->subscriptionBlocksDelete());
        QVERIFY(pro->status().contains(QStringLiteral("will not be charged again")));
        QVERIFY(pro->signedIn() && pro->isActive());

        // Keep Pro (resume) undoes the scheduled cancellation.
        QJsonObject resumeAnswer = activeSub;
        resumeAnswer[QStringLiteral("ok")] = true;
        resumeAnswer[QStringLiteral("resumed")] = true;
        resumeAnswer[QStringLiteral("message")] = QStringLiteral("Subscription resumed. It will renew as before.");
        fake.queue(200, resumeAnswer);
        pro->resumeSubscription();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/subscription/resume")));
        QVERIFY(!pro->cancelAtPeriodEnd());
        QVERIFY(pro->canCancelSubscription());
        QVERIFY(pro->subscriptionBlocksDelete());

        // A refused cancel (paused) shows the plain message, keeps
        // the session and does not clobber the known state.
        fake.queue(409, {{QStringLiteral("error"), QStringLiteral("subscription_paused")},
                         {QStringLiteral("message"),
                          QStringLiteral("This subscription is paused. Use Manage billing to cancel it.")}});
        pro->cancelSubscription();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->status().contains(QStringLiteral("paused")));
        QVERIFY(pro->signedIn() && pro->isActive());
        QVERIFY(pro->canCancelSubscription());

        // Manage billing: a non-Paddle link is never opened.
        fake.queue(200, {{QStringLiteral("ok"), true},
                         {QStringLiteral("manage_url"), QStringLiteral("https://paddle.com.evil.example/x")}});
        pro->manageBilling();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/subscription/manage")));
        QVERIFY(pro->status().contains(QStringLiteral("could not be opened")));
        QVERIFY(pro->signedIn());

        // Manage billing not live yet: plain server message.
        fake.queue(503, {{QStringLiteral("error"), QStringLiteral("payments_not_live")},
                         {QStringLiteral("message"), QStringLiteral("Billing management is not available yet.")}});
        pro->manageBilling();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QCOMPARE(pro->status(), QStringLiteral("Billing management is not available yet."));

        // Download my data: JSON saved to the chosen file (.json
        // added), nothing written on a refusal.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString target = dir.filePath(QStringLiteral("my-data"));
        fake.queue(
            200, {{QStringLiteral("exported_at"), QStringLiteral("2026-12-31T00:00:00Z")},
                  {QStringLiteral("account"), QJsonObject{{QStringLiteral("email"), QStringLiteral("test@example.com")},
                                                          {QStringLiteral("name"), QStringLiteral("Test")},
                                                          {QStringLiteral("pro"), true}}},
                  {QStringLiteral("devices"), QJsonArray()},
                  {QStringLiteral("note"), QStringLiteral("Words live in the app.")}});
        pro->exportAccountData(QUrl::fromLocalFile(target));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("GET /api/account/export")));
        QFile saved(target + QStringLiteral(".json"));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const QJsonObject savedJson = QJsonDocument::fromJson(saved.readAll()).object();
        QCOMPARE(savedJson.value(QStringLiteral("account")).toObject().value(QStringLiteral("email")).toString(),
                 QStringLiteral("test@example.com"));
        QVERIFY(pro->status().contains(QStringLiteral("Saved your account data")));
        const QString refusedTarget = dir.filePath(QStringLiteral("refused.json"));
        fake.queue(429, {{QStringLiteral("error"), QStringLiteral("rate_limited")},
                         {QStringLiteral("message"), QStringLiteral("Too many tries. Wait a moment.")}});
        pro->exportAccountData(QUrl::fromLocalFile(refusedTarget));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->status().contains(QStringLiteral("Too many tries")));
        QVERIFY(!QFile::exists(refusedTarget));
        QVERIFY(pro->signedIn());

        // Pending 4th computer: real paused-here answer.
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("paused-here")));
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->deviceLimitReached());
        QVERIFY(pro->signedIn()); // 409 device_limit is not a sign-out
        QCOMPARE(pro->accountPlan(), QStringLiteral("pro"));
        QVERIFY(pro->entitlementPaused());
        // Pending session may use subscription + export; deletion and
        // checkout/redeem/download stay guarded (server contract).
        QJsonObject pendingCancel = cancelledSub;
        pendingCancel[QStringLiteral("ok")] = true;
        fake.queue(200, pendingCancel);
        pro->cancelSubscription();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/subscription/cancel")));
        QVERIFY(pro->deviceLimitReached() && pro->signedIn());
        fake.queue(200, resumeAnswer);
        pro->resumeSubscription();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/subscription/resume")));
        fake.queue(503, {{QStringLiteral("error"), QStringLiteral("payments_not_live")},
                         {QStringLiteral("message"), QStringLiteral("Billing management is not available yet.")}});
        pro->manageBilling();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/subscription/manage")));
        fake.queue(200, {{QStringLiteral("account"),
                          QJsonObject{{QStringLiteral("email"), QStringLiteral("test@example.com")}}}});
        pro->exportAccountData(QUrl::fromLocalFile(target));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("GET /api/account/export")));
        const int pendingRequests = fake.requests.size();
        pro->deleteAccount(QStringLiteral("test@example.com"));
        pro->checkout(QStringLiteral("yearly"));
        pro->redeemCode(QStringLiteral("LP-XXXX-XXXX-XXXX"));
        QCOMPARE(fake.requests.size(), pendingRequests);

        // Delete refused while the subscription would renew, and
        // for a wrong confirmation email: session kept both times.
        pro->setActiveForTesting(true);
        fake.queue(409, {{QStringLiteral("error"), QStringLiteral("cancel_subscription_first")},
                         {QStringLiteral("message"),
                          QStringLiteral("Cancel your subscription first, then delete the account.")}});
        pro->deleteAccount(QStringLiteral("test@example.com"));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/account/delete")));
        QVERIFY(fake.requests.last().contains(QStringLiteral("\"confirm_email\":\"test@example.com\"")));
        QVERIFY(pro->status().contains(QStringLiteral("Cancel your subscription first")));
        QVERIFY(pro->signedIn() && pro->isActive());
        fake.queue(
            400, {{QStringLiteral("error"), QStringLiteral("confirm_email_mismatch")},
                  {QStringLiteral("message"), QStringLiteral("Type your account email exactly to confirm deletion.")}});
        pro->deleteAccount(QStringLiteral("wrong@example.com"));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->status().contains(QStringLiteral("exactly")));
        QVERIFY(pro->signedIn());

        // Successful delete clears the local account; the account
        // gate comes back and no further call is sent signed out.
        fake.queue(200, {{QStringLiteral("ok"), true},
                         {QStringLiteral("deleted"), true},
                         {QStringLiteral("message"),
                          QStringLiteral("Your LangPlayer account and its server data are deleted.")}});
        pro->deleteAccount(QStringLiteral("test@example.com"));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(!pro->signedIn());
        QVERIFY(!pro->isActive());
        QVERIFY(pro->email().isEmpty());
        QVERIFY(!pro->subscriptionKnown());
        QVERIFY(pro->status().contains(QStringLiteral("deleted")));
        QVERIFY(pro->onboardingRequired()); // account gate comes back after delete
        const int afterDelete = fake.requests.size();
        pro->cancelSubscription();
        pro->manageBilling();
        pro->exportAccountData(QUrl::fromLocalFile(target));
        pro->deleteAccount(QStringLiteral("test@example.com"));
        QCOMPARE(fake.requests.size(), afterDelete);

        // Code-only Pro: known, no subscription, nothing to cancel.
        pro->setActiveForTesting(true);
        fake.queue(200, {{QStringLiteral("email"), QStringLiteral("test@example.com")},
                         {QStringLiteral("pro"), true},
                         {QStringLiteral("device_registered"), true},
                         {QStringLiteral("session_token"), QStringLiteral("session-code")},
                         {QStringLiteral("device_limit_applies"), true},
                         {QStringLiteral("devices"), QJsonArray()},
                         {QStringLiteral("subscription"),
                          QJsonObject{{QStringLiteral("has_subscription"), false},
                                      {QStringLiteral("status"), QStringLiteral("none")},
                                      {QStringLiteral("plan"), QJsonValue()},
                                      {QStringLiteral("cancel_at_period_end"), false},
                                      {QStringLiteral("can_cancel"), false},
                                      {QStringLiteral("can_resume"), false},
                                      {QStringLiteral("manageable"), false},
                                      {QStringLiteral("note"),
                                       QStringLiteral("Pro is active without a subscription (for example a code). "
                                                      "Nothing will renew or charge you.")}}}});
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->subscriptionKnown());
        QVERIFY(!pro->hasSubscription());
        QVERIFY(!pro->canCancelSubscription());
        QVERIFY(!pro->canManageBilling());
        QVERIFY(!pro->subscriptionBlocksDelete());
    }
    // An active subscription is owning Pro even when the licence has
    // not verified on this computer (sandbox key mismatch): the Pro
    // page keys off subscriptionActive, and checkout must never sell
    // Pro twice. Add-ons stay gated by the licence alone.
    void subscriptionActiveAndCheckoutGuard()
    {
        FakeAccountServer fake;
        QVERIFY(fake.listen());
        ProService *pro = ProService::instance();
        pro->setServerUrlForTesting(fake.url());
        // Signed in, no licence on this computer.
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        QVERIFY(pro->signedIn() && !pro->isActive());
        QVERIFY(!pro->subscriptionActive());

        const QDateTime captured = QDateTime::fromSecsSinceEpoch(kCapturedNow, Qt::UTC);
        const QString future = captured.addDays(180).toString(Qt::ISODate);
        const QString past = captured.addDays(-1).toString(Qt::ISODate);
        auto summary = [&future](const QString &status, bool has = true) {
            return QJsonObject{{QStringLiteral("has_subscription"), has},
                               {QStringLiteral("status"), status},
                               {QStringLiteral("plan"), QStringLiteral("yearly")},
                               {QStringLiteral("current_period_end"), future},
                               {QStringLiteral("cancel_at_period_end"), false},
                               {QStringLiteral("can_cancel"), true},
                               {QStringLiteral("can_resume"), false},
                               {QStringLiteral("manageable"), true}};
        };

        // Paying states count, including the past_due grace.
        for (const QString &status :
             {QStringLiteral("active"), QStringLiteral("trialing"), QStringLiteral("past_due")}) {
            pro->setSubscriptionForTesting(summary(status));
            QVERIFY2(pro->subscriptionActive(), qPrintable(status));
            QVERIFY(!pro->isActive()); // licence still gates add-ons
        }
        // Not paying / finished states do not.
        for (const QString &status : {QStringLiteral("paused"), QStringLiteral("canceled"), QStringLiteral("cancelled"),
                                      QStringLiteral("refunded"), QStringLiteral("none"), QString()}) {
            pro->setSubscriptionForTesting(summary(status));
            QVERIFY2(!pro->subscriptionActive(), qPrintable(status));
        }
        pro->setSubscriptionForTesting(summary(QStringLiteral("active"), false));
        QVERIFY(!pro->subscriptionActive());

        // Cancelled for the period end: still theirs until it ends,
        // and not one moment after, whatever the status row says.
        QJsonObject cancelled = summary(QStringLiteral("active"));
        cancelled[QStringLiteral("cancel_at_period_end")] = true;
        cancelled[QStringLiteral("scheduled_cancel_at")] = future;
        pro->setSubscriptionForTesting(cancelled);
        QVERIFY(pro->subscriptionActive());
        QJsonObject ended = summary(QStringLiteral("active"));
        ended[QStringLiteral("current_period_end")] = past;
        pro->setSubscriptionForTesting(ended);
        QVERIFY(!pro->subscriptionActive());
        QJsonObject endedCancel = cancelled;
        endedCancel[QStringLiteral("current_period_end")] = past;
        endedCancel[QStringLiteral("scheduled_cancel_at")] = past;
        pro->setSubscriptionForTesting(endedCancel);
        QVERIFY(!pro->subscriptionActive());
        // No date sent: the status alone decides.
        QJsonObject noDate = summary(QStringLiteral("active"));
        noDate.remove(QStringLiteral("current_period_end"));
        pro->setSubscriptionForTesting(noDate);
        QVERIFY(pro->subscriptionActive());

        // Checkout guard: subscription-active (licence not verified)
        // sends nothing and says so plainly.
        pro->setSubscriptionForTesting(summary(QStringLiteral("active")));
        const int before = fake.requests.size();
        pro->checkout(QStringLiteral("yearly"));
        QCOMPARE(fake.requests.size(), before);
        QVERIFY(!pro->busy());
        QCOMPARE(pro->status(), QStringLiteral("You already have Pro. No need to buy it again."));
        // A verified licence alone guards too (code-only Pro).
        pro->setActiveForTesting(true);
        pro->checkout(QStringLiteral("monthly"));
        QCOMPARE(fake.requests.size(), before);
        QCOMPARE(pro->status(), QStringLiteral("You already have Pro. No need to buy it again."));

        // Server 409 already_subscribed with a nested summary: plain
        // status, subscription state refreshed, still no licence.
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        pro->setServerUrlForTesting(fake.url());
        QVERIFY(!pro->subscriptionActive());
        QJsonObject duplicateSummary = summary(QStringLiteral("active"));
        duplicateSummary[QStringLiteral("duplicate_subscriptions")] = 2;
        fake.queue(409, {{QStringLiteral("error"), QStringLiteral("already_subscribed")},
                         {QStringLiteral("message"), QStringLiteral("subscription_exists")},
                         {QStringLiteral("subscription"), duplicateSummary}});
        pro->checkout(QStringLiteral("monthly"));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/checkout")));
        QCOMPARE(pro->status(), QStringLiteral("You already have Pro. No need to buy it again."));
        QVERIFY(pro->subscriptionActive());
        QCOMPARE(pro->duplicateSubscriptions(), 2);
        QCOMPARE(pro->subscriptionPlan(), QStringLiteral("yearly"));
        QVERIFY(pro->signedIn() && !pro->isActive());
        // And now the local guard stops a second try cold.
        const int after409 = fake.requests.size();
        pro->checkout(QStringLiteral("monthly"));
        QCOMPARE(fake.requests.size(), after409);

        // Same, with the summary sent bare at the top level.
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        pro->setServerUrlForTesting(fake.url());
        QJsonObject bare = summary(QStringLiteral("trialing"));
        bare[QStringLiteral("error")] = QStringLiteral("already_subscribed");
        fake.queue(409, bare);
        pro->checkout(QStringLiteral("yearly"));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QCOMPARE(pro->status(), QStringLiteral("You already have Pro. No need to buy it again."));
        QVERIFY(pro->subscriptionActive());

        // Ended subscription: checkout is allowed again (renew).
        pro->setSubscriptionForTesting(ended);
        QVERIFY(!pro->subscriptionActive());
        fake.queue(503, {{QStringLiteral("error"), QStringLiteral("payments_not_live")},
                         {QStringLiteral("message"), QStringLiteral("Payments are not live yet.")}});
        pro->checkout(QStringLiteral("yearly"));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(fake.requests.last().startsWith(QStringLiteral("POST /api/checkout")));
        QCOMPARE(pro->status(), QStringLiteral("Payments are not live yet."));
    }
    // Existing Pro account on a new computer, whichever onboarding
    // button was clicked first. With device room Pro is simply theirs
    // (no Free downgrade, guide once); without room they still enter
    // the free core after the guide — never locked in onboarding —
    // and removing an old computer finishes registration.
    void onboardingExistingProRoomAndNoRoom()
    {
        FakeAccountServer fake;
        QVERIFY(fake.listen());
        ProService *pro = ProService::instance();
        const QString future = QDateTime::fromSecsSinceEpoch(kCapturedNow, Qt::UTC).addDays(180).toString(Qt::ISODate);
        const QJsonObject activeSub{{QStringLiteral("has_subscription"), true},
                                    {QStringLiteral("status"), QStringLiteral("active")},
                                    {QStringLiteral("plan"), QStringLiteral("yearly")},
                                    {QStringLiteral("current_period_end"), future},
                                    {QStringLiteral("cancel_at_period_end"), false},
                                    {QStringLiteral("can_cancel"), true},
                                    {QStringLiteral("can_resume"), false},
                                    {QStringLiteral("manageable"), true}};
        // Clicked Free, account already Pro, device room: the account
        // answer registers this computer; choice becomes Pro, guide
        // shows once, then onboarding is done. (The entitlement token
        // in a real answer verifies in applyEntitlementToken, covered
        // by the token tests; here the live subscription is the proof
        // that must not be downgraded to Free.)
        pro->setOnboardingForTesting(QStringLiteral("free"), false, true, false);
        pro->setServerUrlForTesting(fake.url());
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("pro")));
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->subscriptionActive());
        QCOMPARE(pro->accountPlan(), QStringLiteral("pro"));
        QVERIFY(!pro->entitlementPaused());
        QCOMPARE(pro->accountChoice(), QStringLiteral("pro"));
        QVERIFY(pro->guideRequired());
        QVERIFY(pro->onboardingRequired()); // only for the guide
        pro->finishGuide();
        QVERIFY(!pro->onboardingRequired());
        // Same with a verified licence already on this computer.
        pro->setOnboardingForTesting(QStringLiteral("free"), false, true, true);
        QVERIFY(pro->isActive());
        QVERIFY(pro->guideRequired());
        pro->finishGuide();
        QVERIFY(!pro->onboardingRequired());
        QVERIFY(pro->isActive());

        // Clicked Pro, no device room (3 used): guide, then the free
        // core with add-ons paused; the Pro page lists the computers
        // for removal, and removing one registers this computer.
        pro->setOnboardingForTesting(QStringLiteral("pro"), false, true, false);
        pro->setServerUrlForTesting(fake.url());
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("paused-here")));
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->deviceLimitReached());
        QVERIFY(pro->signedIn()); // not a sign-out or error lock
        QCOMPARE(pro->accountPlan(), QStringLiteral("pro"));
        QVERIFY(pro->entitlementPaused());
        QVERIFY(pro->subscriptionActive());
        QVERIFY(!pro->isActive()); // add-ons paused until removal
        QCOMPARE(pro->devices().size(), 3);
        QVERIFY(pro->guideRequired());
        pro->finishGuide();
        QVERIFY(!pro->onboardingRequired()); // free core, not locked
        // Checkout/code cannot sell or stack Pro while pending.
        const int pendingRequests = fake.requests.size();
        pro->checkout(QStringLiteral("yearly"));
        pro->redeemCode(QStringLiteral("LP-XXXX-XXXX-XXXX"));
        QCOMPARE(fake.requests.size(), pendingRequests);
        // Remove an old computer: this one registers (a real answer
        // also carries the entitlement token that turns add-ons on).
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("pro")));
        pro->removeDevice(QStringLiteral("pc-1"));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(!pro->deviceLimitReached());
        QVERIFY(pro->subscriptionActive());
        QCOMPARE(pro->devices().size(), 1);
        QVERIFY(!pro->onboardingRequired());

        // Existing Free account, clicked Pro: no live subscription,
        // so onboarding stays on the Pro step (pricing/code) until
        // they pay, use a code, or switch to Free.
        pro->setOnboardingForTesting(QStringLiteral("pro"), false, true, false);
        pro->setServerUrlForTesting(fake.url());
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("free")));
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(!pro->subscriptionActive());
        QVERIFY(!pro->guideRequired());
        QVERIFY(pro->onboardingRequired());

        // Code entry is blocked while Pro is owned, and a reused code
        // is a plain refusal that keeps the session (wrong-email is
        // covered in accountContractAgainstFakeServer).
        pro->setSubscriptionForTesting(activeSub);
        const int codeRequests = fake.requests.size();
        pro->redeemCode(QStringLiteral("LP-XXXX-XXXX-XXXX"));
        QCOMPARE(fake.requests.size(), codeRequests);
        QCOMPARE(pro->status(), QStringLiteral("You already have Pro. No need to use a code."));
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        pro->setServerUrlForTesting(fake.url());
        fake.queue(409, {{QStringLiteral("error"), QStringLiteral("code_already_used")},
                         {QStringLiteral("message"), QStringLiteral("This code was already used.")}});
        pro->redeemCode(QStringLiteral("LP-XXXX-XXXX-XXXX"));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QCOMPARE(pro->status(), QStringLiteral("This code was already used."));
        QVERIFY(pro->signedIn());
    }
    // Saved answers from langplayer-server PR 8 (commit 7aa80f8). Current
    // tests never load a real account_state, which is how D2 was missed.
    void capturedServerAnswersCoverEveryAccountState()
    {
        const QJsonObject signedOut = loadCapturedAnswer(QStringLiteral("signed-out"));
        QCOMPARE(signedOut.value(QStringLiteral("http_status")).toInt(), 401);
        QCOMPARE(signedOut.value(QStringLiteral("body")).toObject().value(QStringLiteral("error")).toString(),
                 QStringLiteral("sign_in_required"));

        const QStringList states{QStringLiteral("free"),        QStringLiteral("pro"),
                                 QStringLiteral("pro-ending"),  QStringLiteral("payment-problem"),
                                 QStringLiteral("pro-ended"),   QStringLiteral("paused-here"),
                                 QStringLiteral("removed-here")};
        const QStringList expected{QStringLiteral("free"),        QStringLiteral("pro"),
                                   QStringLiteral("pro_ending"),  QStringLiteral("payment_problem"),
                                   QStringLiteral("pro_ended"),   QStringLiteral("paused_here"),
                                   QStringLiteral("removed_here")};
        QCOMPARE(states.size(), expected.size());
        for (int i = 0; i < states.size(); ++i) {
            const QJsonObject record = loadCapturedAnswer(states.at(i));
            const QJsonObject body = record.value(QStringLiteral("body")).toObject();
            QCOMPARE(body.value(QStringLiteral("account_state")).toString(), expected.at(i));
            QVERIFY(body.contains(QStringLiteral("paid_until")));
            QVERIFY(body.contains(QStringLiteral("access_until")));
        }

        const QJsonObject cantConfirm = loadCapturedAnswer(QStringLiteral("cant-confirm-pro"));
        QCOMPARE(cantConfirm.value(QStringLiteral("http_status")).toInt(), 401);
        QVERIFY(!cantConfirm.value(QStringLiteral("body")).toObject().contains(QStringLiteral("account_state")));
        const QJsonObject badPass = loadCapturedAnswer(QStringLiteral("cant-confirm-pro-licence-verify"));
        QCOMPARE(badPass.value(QStringLiteral("body")).toObject().value(QStringLiteral("valid")).toBool(), false);

        FakeAccountServer fake;
        QVERIFY(fake.listen());
        ProService *pro = ProService::instance();
        pro->setServerUrlForTesting(fake.url());

        // Free: signed in, Pro off, no computer list.
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        pro->setServerUrlForTesting(fake.url());
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("free")));
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->signedIn());
        QVERIFY(!pro->isActive());
        QVERIFY(!pro->deviceLimitApplies());
        QCOMPARE(pro->email(), QStringLiteral("free@example.com"));

        // Pro, Pro ending and payment problem keep a verified pass.
        for (const QString &name :
             {QStringLiteral("pro"), QStringLiteral("pro-ending"), QStringLiteral("payment-problem")}) {
            fake.queueCaptured(loadCapturedAnswer(name));
            pro->refresh();
            QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
            QVERIFY2(pro->signedIn(), qPrintable(name));
            QVERIFY2(pro->isActive(), qPrintable(pro->status()));
            QVERIFY2(pro->deviceLimitApplies(), qPrintable(name));
        }

        // Pro ended clears the pass and keeps the session.
        pro->setActiveForTesting(true);
        pro->setServerUrlForTesting(fake.url());
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("pro-ended")));
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->signedIn());
        QVERIFY(!pro->isActive());
        QVERIFY(!pro->deviceLimitApplies());

        // Paused here: real 409 with the 3-computer list.
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("paused-here")));
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->deviceLimitReached());
        QVERIFY(pro->signedIn());
        QVERIFY(!pro->isActive());
        QCOMPARE(pro->devices().size(), 3);

        // Removed here: the real answer is access_revoked. The current
        // client still has to drop Pro; D2's recover action is later work.
        pro->setActiveForTesting(true);
        pro->setServerUrlForTesting(fake.url());
        const QJsonObject removed = loadCapturedAnswer(QStringLiteral("removed-here"));
        QVERIFY(removed.value(QStringLiteral("body")).toObject().value(QStringLiteral("access_revoked")).toBool());
        fake.queueCaptured(removed);
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(!pro->isActive());

        // Signed out / can't confirm: the live 401 drops the session.
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        pro->setServerUrlForTesting(fake.url());
        fake.queueCaptured(loadCapturedAnswer(QStringLiteral("signed-out")));
        pro->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(!pro->signedIn());
    }

    void googleCallbackSurvivesStrayRequestsAndShowsExchangeError()
    {
        FakeAccountServer fake;
        QVERIFY(fake.listen());
        ProService *pro = ProService::instance();
        pro->setServerUrlForTesting(fake.url());
        m_openedUrl.clear();
        QDesktopServices::setUrlHandler(QStringLiteral("https"), this, "captureOpenedUrl");
        pro->signInWithGoogle();
        QVERIFY(m_openedUrl.isValid());
        const QUrlQuery authQuery(m_openedUrl);
        const QUrl redirect(authQuery.queryItemValue(QStringLiteral("redirect_uri")));
        const QString state = authQuery.queryItemValue(QStringLiteral("state"));
        QVERIFY(redirect.port() > 0);
        QVERIFY(!state.isEmpty());
        const auto hit = [&redirect](const QString &path) {
            QTcpSocket socket;
            socket.connectToHost(redirect.host(), quint16(redirect.port()));
            if (!socket.waitForConnected(3000))
                return QString();
            socket.write(("GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n").toUtf8());
            QByteArray got;
            for (int i = 0; i < 300 && !got.contains("\r\n\r\n"); ++i) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
                got += socket.readAll();
            }
            return QString::fromUtf8(got);
        };
        // Favicon + old-state hits must not kill sign-in.
        QVERIFY(hit(QStringLiteral("/favicon.ico")).contains(QStringLiteral("200 OK")));
        QVERIFY(hit(QStringLiteral("/?state=old&code=x")).contains(QStringLiteral("old")));
        QVERIFY(pro->busy());
        // Real callback: server exchange fails -> real message shown,
        // and reloading the tab still answers (no refused connect).
        // Old-server shape: 401, reason in "error", no "message".
        fake.queue(401, {{QStringLiteral("error"), QStringLiteral("Google sign-in failed: invalid_client")}});
        QVERIFY(hit(QStringLiteral("/?state=%1&code=abc").arg(state)).contains(QStringLiteral("finishing sign-in")));
        QTRY_VERIFY_WITH_TIMEOUT(!pro->busy(), 10000);
        QVERIFY(pro->status().contains(QStringLiteral("invalid_client")));
        QVERIFY(!pro->signedIn());
        QVERIFY(hit(QStringLiteral("/?state=%1&code=abc").arg(state)).contains(QStringLiteral("invalid_client")));
        QDesktopServices::unsetUrlHandler(QStringLiteral("https"));
    }
};

QTEST_GUILESS_MAIN(TestPro)
#include "tst_pro.moc"
