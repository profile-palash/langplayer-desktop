#include "proservice.h"

#include "googleauth.h"
#include "network.h"
#include "oauthloopback.h"
#include "secretstore.h"
#include "updatesignature.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QQmlEngine>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QSysInfo>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

namespace {
ProService *g_instance = nullptr;
// Account export carries the whole account history, so it gets a
// bigger (still bounded) cap than the small account answers.
constexpr qint64 kMaxExportBytes = 4 * 1024 * 1024;
constexpr qint64 kClockSkewSeconds = 300;

QString base64Url(const QByteArray &bytes)
{
    return QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QByteArray fromBase64Url(const QString &text)
{
    return QByteArray::fromBase64(text.toLatin1(), QByteArray::Base64UrlEncoding);
}

QString randomToken(int bytes)
{
    QByteArray raw(bytes, '\0');
    for (int i = 0; i < bytes; ++i)
        raw[i] = char(QRandomGenerator::system()->generate() & 0xFF);
    return base64Url(raw);
}

QString dateText(qint64 unixSeconds)
{
    if (unixSeconds <= 0)
        return {};
    return QDateTime::fromSecsSinceEpoch(unixSeconds).toLocalTime().toString(QStringLiteral("d MMMM yyyy"));
}

QString platformName()
{
#if defined(Q_OS_WIN)
    return QStringLiteral("Windows");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macOS");
#else
    return QStringLiteral("Linux");
#endif
}

// Parse a comma/semicolon separated hex key list. Any malformed entry
// poisons the whole list (empty result): a half-parsed trust list must
// never silently drop or invent a key.
QList<QByteArray> parseKeyList(const QByteArray &hexList)
{
    QList<QByteArray> keys;
    for (const QByteArray &part : hexList.split(',')) {
        for (const QByteArray &piece : part.split(';')) {
            const QByteArray hex = piece.trimmed();
            if (hex.isEmpty())
                continue;
            const QByteArray key = QByteArray::fromHex(hex);
            if (hex.size() != 64 || key.size() != 32 || key.toHex() != hex.toLower())
                return {};
            if (!keys.contains(key))
                keys.append(key);
        }
    }
    return keys;
}

// Keys a signature may be checked against: a present kid selects
// exactly its key (unknown kid trusts nothing); no kid (older server)
// tries the whole rotation list.
QList<QByteArray> candidateKeys(const QList<QByteArray> &publicKeys, const QString &kid)
{
    QList<QByteArray> valid;
    for (const QByteArray &key : publicKeys) {
        if (key.size() == 32 && !valid.contains(key))
            valid.append(key);
    }
    if (kid.isEmpty())
        return valid;
    QList<QByteArray> selected;
    for (const QByteArray &key : valid) {
        if (ProService::keyId(key) == kid)
            selected.append(key);
    }
    return selected;
}
} // namespace

#ifndef LANGPLAYER_PRO_PUBLIC_KEYS_HEX
#define LANGPLAYER_PRO_PUBLIC_KEYS_HEX ""
#endif
#ifndef LANGPLAYER_PLUGIN_PUBLIC_KEYS_HEX
#define LANGPLAYER_PLUGIN_PUBLIC_KEYS_HEX ""
#endif

QString ProService::keyId(const QByteArray &publicKey)
{
    if (publicKey.size() != 32)
        return {};
    return QString::fromLatin1(QCryptographicHash::hash(publicKey, QCryptographicHash::Sha256).toHex().left(16));
}

QList<QByteArray> ProService::resolvePublicKeys(const QString &builtInHexList, const QByteArray &envHexList,
                                                bool production)
{
    const QList<QByteArray> builtIn = parseKeyList(builtInHexList.toLatin1());
    if (production)
        return builtIn;
    // Dev/sandbox only: the environment may point the client at a
    // throwaway sandbox server's keys for end-to-end testing. This
    // branch is unreachable in production builds.
    const QList<QByteArray> fromEnv = parseKeyList(envHexList);
    return fromEnv.isEmpty() ? builtIn : fromEnv;
}

namespace {
// Dev/sandbox builds pointed at the sandbox account server must
// verify that server's licence and add-on signatures even when the
// launcher forgot the key environment variables: without them Pro
// looked owned (subscription active) yet every Install bounced to
// the Pro page and the computers list stayed hidden. These are the
// sandbox server's public keys only (GET /api/licence/public-key);
// production builds never see them.
bool sandboxServerSelected()
{
    QString url = qEnvironmentVariable("LANGPLAYER_ACCOUNT_URL");
    if (url.isEmpty())
        url = QSettings().value(QStringLiteral("pro/serverUrl")).toString();
    const QUrl parsed(url.trimmed());
    return parsed.scheme() == u"https" && parsed.host().toLower() == u"sandbox-account.palashh.com.bd";
}
} // namespace

QList<QByteArray> ProService::licencePublicKeys()
{
    QByteArray env = qgetenv("LANGPLAYER_PRO_PUBLIC_KEY_HEX");
#ifndef LANGPLAYER_PRODUCTION_BUILD
    if (env.isEmpty() && sandboxServerSelected())
        env = "22ac2c8c47580823380ffd1abc99b7cc8f720173f6ba85d7149939d76308df58";
#endif
    return resolvePublicKeys(QStringLiteral(LANGPLAYER_PRO_PUBLIC_KEYS_HEX), env, productionBuild());
}

QList<QByteArray> ProService::pluginPublicKeys()
{
    QByteArray env = qgetenv("LANGPLAYER_PLUGIN_PUBLIC_KEY_HEX");
#ifndef LANGPLAYER_PRODUCTION_BUILD
    if (env.isEmpty() && sandboxServerSelected())
        env = "4ad73277704cb2ef60cc233f38929fa609f9fed8832e4d677d8cc10e40324c1b";
#endif
    return resolvePublicKeys(QStringLiteral(LANGPLAYER_PLUGIN_PUBLIC_KEYS_HEX), env, productionBuild());
}

QByteArray ProService::licencePublicKey()
{
    const QList<QByteArray> keys = licencePublicKeys();
    return keys.isEmpty() ? QByteArray() : keys.first();
}

QByteArray ProService::pluginPublicKey()
{
    const QList<QByteArray> keys = pluginPublicKeys();
    return keys.isEmpty() ? QByteArray() : keys.first();
}

bool ProService::isAllowedServerUrl(const QString &url, bool production)
{
    const QUrl parsed(url.trimmed());
    if (!parsed.isValid() || parsed.host().isEmpty() || !parsed.userInfo().isEmpty())
        return false;
    if (production) {
        // Production talks to the one production account server only:
        // no sandbox/localhost/other-host redirection, however set.
        return parsed.scheme() == u"https" && parsed.host().toLower() == u"account.palashh.com.bd" &&
               parsed.port() == -1 && (parsed.path().isEmpty() || parsed.path() == u"/") && parsed.query().isEmpty() &&
               parsed.fragment().isEmpty();
    }
    if (parsed.scheme() == u"https")
        return true;
    // Plain http only for a local sandbox server on this computer.
    const QString host = parsed.host().toLower();
    return parsed.scheme() == u"http" && (host == u"localhost" || host == u"127.0.0.1" || host == u"::1");
}

bool ProService::isAllowedCheckoutUrl(const QString &url, bool production)
{
    const QUrl parsed(url.trimmed());
    const QString host = parsed.host().toLower();
    if (parsed.scheme() != u"https" || !parsed.userInfo().isEmpty())
        return false;
    if (production) {
        // A sandbox checkout must never open from a shipped build.
        if (host.startsWith(QStringLiteral("sandbox")) ||
            QUrlQuery(parsed).queryItemValue(QStringLiteral("env")) == u"sandbox")
            return false;
    }
    if (host == u"paddle.com" || host.endsWith(QStringLiteral(".paddle.com")))
        return true;
    // Our own Paddle.js checkout page: Paddle's default payment link
    // points here, so checkout URLs return on this exact host/page.
    return host == u"langplayer.palashh.com.bd" && parsed.path() == u"/checkout.html";
}

bool ProService::isAllowedManageUrl(const QString &url, bool production)
{
    const QUrl parsed(url.trimmed());
    const QString host = parsed.host().toLower();
    if (parsed.scheme() != u"https" || !parsed.userInfo().isEmpty())
        return false;
    // The billing page is Paddle's own, one-time link. Our checkout
    // page is not a billing page, and a sandbox portal must never
    // open from a shipped build.
    if (production && host.startsWith(QStringLiteral("sandbox")))
        return false;
    return host == u"paddle.com" || host.endsWith(QStringLiteral(".paddle.com"));
}

bool ProService::verifyEntitlementToken(const QString &token, const QByteArray &publicKey, qint64 now,
                                        const QString &deviceId, Claims *claims, QString *error)
{
    return verifyEntitlementToken(token, QList<QByteArray>{publicKey}, now, deviceId, claims, error);
}

bool ProService::verifyEntitlementToken(const QString &token, const QList<QByteArray> &publicKeys, qint64 now,
                                        const QString &deviceId, Claims *claims, QString *error)
{
    const auto fail = [error](const QString &text) {
        if (error)
            *error = text;
        return false;
    };
    if (candidateKeys(publicKeys, QString()).isEmpty())
        return fail(tr("Pro is not ready in this build yet."));
    const QStringList parts = token.trimmed().split(u'.');
    if (parts.size() != 2 || parts.first().isEmpty() || parts.last().isEmpty())
        return fail(tr("That Pro pass could not be read."));
    const QJsonObject payload = QJsonDocument::fromJson(fromBase64Url(parts.first())).object();
    // kid is read before verification only to select the key; nothing
    // else in the payload is trusted until the signature checks out.
    const QString kid = payload.value(QStringLiteral("kid")).toString().trimmed().left(64);
    const QByteArray signature = fromBase64Url(parts.last());
    bool verified = false;
    if (signature.size() == 64) {
        for (const QByteArray &key : candidateKeys(publicKeys, kid)) {
            if (UpdateSignature::verifyEd25519(key, parts.first().toUtf8(), signature)) {
                verified = true;
                break;
            }
        }
    }
    if (!verified)
        return fail(tr("That Pro pass could not be verified."));
    Claims out;
    out.kid = kid;
    out.email = payload.value(QStringLiteral("email")).toString().trimmed().left(200);
    out.plan = payload.value(QStringLiteral("plan")).toString().trimmed().left(40);
    out.deviceId = payload.value(QStringLiteral("device_id")).toString().trimmed().left(100);
    out.issuedAt = qint64(payload.value(QStringLiteral("iat")).toDouble());
    out.proUntil = qint64(payload.value(QStringLiteral("pro_until")).toDouble());
    const qint64 exp = qint64(payload.value(QStringLiteral("exp")).toDouble());
    if (payload.value(QStringLiteral("v")).toInt() != 1 || out.plan != QStringLiteral("pro") || out.email.isEmpty() ||
        !out.email.contains(u'@') || out.issuedAt <= 0 || out.proUntil <= out.issuedAt || exp <= out.issuedAt)
        return fail(tr("That Pro pass could not be verified."));
    if (!deviceId.isEmpty() && out.deviceId != deviceId)
        return fail(tr("That Pro pass belongs to another computer."));
    if (out.issuedAt > now + kClockSkewSeconds)
        return fail(tr("This computer's date looks wrong. Check the date and try again."));
    // The cap is applied here, not trusted from the token: offline use
    // ends at the earliest of the signed exp, 30 days after issue, and
    // the Pro expiry itself.
    out.offlineUntil = qMin(qMin(exp, out.issuedAt + kOfflineCapSeconds), out.proUntil);
    if (claims)
        *claims = out;
    return true;
}

bool ProService::verifyPackageSignature(const QString &id, const QString &version, const QString &sha256,
                                        const QString &signatureBase64Url, const QByteArray &publicKey)
{
    return verifyPackageSignature(id, version, sha256, signatureBase64Url, QList<QByteArray>{publicKey});
}

bool ProService::verifyPackageSignature(const QString &id, const QString &version, const QString &sha256,
                                        const QString &signatureBase64Url, const QList<QByteArray> &publicKeys,
                                        const QString &kid)
{
    static const QRegularExpression shaRe(QStringLiteral("^[0-9a-fA-F]{64}$"));
    if (id.isEmpty() || version.isEmpty() || !shaRe.match(sha256.trimmed()).hasMatch())
        return false;
    const QByteArray signature = fromBase64Url(signatureBase64Url.trimmed());
    if (signature.size() != 64)
        return false;
    const QByteArray message = (id + u'\n' + version + u'\n' + sha256.trimmed().toLower()).toUtf8();
    for (const QByteArray &key : candidateKeys(publicKeys, kid.trimmed())) {
        if (UpdateSignature::verifyEd25519(key, message, signature))
            return true;
    }
    return false;
}

bool ProService::verifyCatalogFlagsSignature(const QString &id, const QString &version, const QString &sha256,
                                             bool freeAddon, bool hidden, bool autoInstall,
                                             const QString &signatureBase64Url, const QList<QByteArray> &publicKeys,
                                             const QString &kid)
{
    static const QRegularExpression shaRe(QStringLiteral("^[0-9a-fA-F]{64}$"));
    if (id.isEmpty() || version.isEmpty() || !shaRe.match(sha256.trimmed()).hasMatch())
        return false;
    const QByteArray signature = fromBase64Url(signatureBase64Url.trimmed());
    if (signature.size() != 64)
        return false;
    const QByteArray message =
        (QStringLiteral("flags\n") + id + u'\n' + version + u'\n' + sha256.trimmed().toLower() +
         QStringLiteral("\nfree=") + (freeAddon ? QStringLiteral("1") : QStringLiteral("0")) +
         QStringLiteral("\nhidden=") + (hidden ? QStringLiteral("1") : QStringLiteral("0")) +
         QStringLiteral("\nautoInstall=") + (autoInstall ? QStringLiteral("1") : QStringLiteral("0")))
            .toUtf8();
    for (const QByteArray &key : candidateKeys(publicKeys, kid.trimmed()))
        if (UpdateSignature::verifyEd25519(key, message, signature))
            return true;
    return false;
}

QString ProService::lockedMessage()
{
    return tr("This add-on needs a Pro account.");
}

ProService::ProService(QObject *parent)
    : QObject(parent)
{
    QSettings settings;
    // Production ignores LANGPLAYER_ACCOUNT_URL and any stored
    // pro/serverUrl outright; only dev/sandbox builds may be pointed
    // at a local or sandbox account server.
    QString url = productionServerUrl();
    if (!productionBuild()) {
        url = qEnvironmentVariable("LANGPLAYER_ACCOUNT_URL");
        if (url.isEmpty())
            url = settings.value(QStringLiteral("pro/serverUrl")).toString();
        if (!isAllowedServerUrl(url))
            url = productionServerUrl();
    }
    while (url.endsWith(u'/'))
        url.chop(1);
    m_serverUrl = url;

    m_deviceId = settings.value(QStringLiteral("pro/deviceId")).toString();
    if (m_deviceId.isEmpty()) {
        m_deviceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        settings.setValue(QStringLiteral("pro/deviceId"), m_deviceId);
    }
    m_lastSeen = settings.value(QStringLiteral("pro/lastSeen")).toLongLong();
    m_lastAccountCheck = settings.value(QStringLiteral("pro/lastAccountCheck")).toLongLong();
    loadStored();
    m_wasActive = isActive();

    // Expiry while the app stays open pauses add-ons without a restart.
    m_expiryTimer = new QTimer(this);
    m_expiryTimer->setInterval(60000);
    connect(m_expiryTimer, &QTimer::timeout, this, [this] {
        const bool nowActive = isActive();
        if (nowActive != m_wasActive) {
            m_wasActive = nowActive;
            if (!nowActive && m_hasClaims) {
                m_deviceLimitReached = false;
                m_deviceLimitApplies = false;
                m_devices.clear();
                QSettings().remove(QStringLiteral("pro/devices"));
                setStatus(tr("Pro has ended, so add-ons are paused. Your saved words and history are safe."));
            }
            emit changed();
        }
        // Monthly silent check while the app stays open for days.
        if (signedIn() && !m_busy && monthlyCheckDue(m_lastAccountCheck, QDateTime::currentSecsSinceEpoch()))
            startRefresh(true);
    });
    m_expiryTimer->start();

    // A stored session re-checks quietly once a month; no session means
    // no network call at startup, and the signed token alone decides
    // offline (30-day cap, no sudden punishment for being offline).
    if (signedIn() && monthlyCheckDue(m_lastAccountCheck, QDateTime::currentSecsSinceEpoch()))
        QTimer::singleShot(0, this, [this] { startRefresh(true); });
}

ProService *ProService::instance()
{
    if (!g_instance)
        g_instance = new ProService(QCoreApplication::instance());
    return g_instance;
}

ProService *ProService::create(QQmlEngine *, QJSEngine *)
{
    ProService *pro = instance();
    QQmlEngine::setObjectOwnership(pro, QQmlEngine::CppOwnership);
    return pro;
}

qint64 ProService::effectiveNow() const
{
    if (m_nowForTesting > 0)
        return m_nowForTesting;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (now > m_lastSeen) {
        m_lastSeen = now;
        QSettings().setValue(QStringLiteral("pro/lastSeen"), now);
    }
    // Winding the clock back after use does not buy more time.
    return qMax(now, m_lastSeen);
}

bool ProService::isActive() const
{
    return m_hasClaims && effectiveNow() < m_claims.offlineUntil;
}

bool ProService::expired() const
{
    return m_hasClaims && !isActive();
}

QString ProService::expiresText() const
{
    return m_hasClaims ? dateText(m_claims.proUntil) : QString();
}

QString ProService::offlineUntilText() const
{
    return m_hasClaims ? dateText(m_claims.offlineUntil) : QString();
}

void ProService::setBusy(bool on)
{
    if (m_busy == on)
        return;
    m_busy = on;
    if (on) {
        m_serialBeforeBusy = m_live.serial;
        m_automaticRefresh = false;
    }
    emit changed();
}

void ProService::setStatus(const QString &text, LiveStatus::Kind kind)
{
    const bool same = m_live.text == text;
    m_live.set(text, kind);
    if (!same)
        emit changed();
}

QVariantMap ProService::liveStatus() const
{
    LiveStatus live = m_live;
    if (m_busy) {
        live.kind = LiveStatus::Kind::Working;
        // Refresh, a code or removing a computer says nothing of its
        // own; an old message must not look like the running job.
        if (live.serial == m_serialBeforeBusy)
            live.text = tr("Checking your account…");
    }
    return live.toMap();
}

void ProService::loadStored()
{
    QSettings settings;
    m_email = settings.value(QStringLiteral("pro/email")).toString();
    m_name = settings.value(QStringLiteral("pro/name")).toString();
    m_devices = settings.value(QStringLiteral("pro/devices")).toList();
    m_devicesMax = qBound(1, settings.value(QStringLiteral("pro/devicesMax"), kDeviceLimit).toInt(), 20);
    m_deviceRemovalsUsed = qBound(0, settings.value(QStringLiteral("pro/deviceRemovalsUsed"), 0).toInt(), 99);
    m_deviceRemovalsMax = qBound(1, settings.value(QStringLiteral("pro/deviceRemovalsMax"), 3).toInt(), 99);
    m_deviceRemovalNextText = settings.value(QStringLiteral("pro/deviceRemovalNextText")).toString();
    m_sessionToken =
        SecretStore::instance()->read(QStringLiteral("pro/sessionToken"), QStringLiteral("pro/sessionTokenPlain"));
    const QString token = SecretStore::instance()->read(QStringLiteral("pro/entitlementToken"),
                                                        QStringLiteral("pro/entitlementTokenPlain"));
    if (!token.isEmpty())
        applyEntitlementToken(token, false);
    // Last subscription summary the server sent (plain state, no
    // secret). Only for a signed-in account; the startup refresh
    // replaces it, and offline it still tells the truth about
    // renew/cancel until the server can be asked again.
    if (!m_email.isEmpty() && !m_sessionToken.isEmpty())
        m_accountPlan = settings.value(QStringLiteral("pro/accountPlan")).toString();
    m_monthlyPriceText = settings.value(QStringLiteral("pro/monthlyPriceText"), m_monthlyPriceText).toString();
    m_yearlyPriceText = settings.value(QStringLiteral("pro/yearlyPriceText"), m_yearlyPriceText).toString();
    if (m_accountPlan != QStringLiteral("free") && m_accountPlan != QStringLiteral("pro"))
        m_accountPlan.clear();
    const QVariantMap storedSub = settings.value(QStringLiteral("pro/subscription")).toMap();
    if (!storedSub.isEmpty() && !m_email.isEmpty() && !m_sessionToken.isEmpty())
        applySubscription(QJsonObject::fromVariantMap(storedSub));
    m_accountChoice = settings.value(QStringLiteral("pro/accountChoice")).toString();
    if (m_accountChoice != QStringLiteral("free") && m_accountChoice != QStringLiteral("pro"))
        m_accountChoice.clear();
    m_guideDone = settings.value(QStringLiteral("pro/guideDone"), false).toBool();
    m_onboardingStarted = settings.value(QStringLiteral("pro/onboardingStarted"), false).toBool();
    if ((signedIn() || isActive()) && !m_onboardingStarted) {
        // Already signed in before onboarding existed: never show it.
        m_guideDone = true;
        settings.setValue(QStringLiteral("pro/guideDone"), true);
    } else if (!signedIn() && !isActive() && !m_onboardingStarted) {
        m_onboardingStarted = true;
        settings.setValue(QStringLiteral("pro/onboardingStarted"), true);
    }
    // #241 stages. First run after the update (no stage keys yet): a
    // stored Free/Pro choice from the old flow counts as the plan
    // choice, and anyone already signed in, guide-done or mid-old-
    // onboarding never sees the new language screens. After that the
    // stored stage flags are trusted as-is — an already-Pro account
    // auto-marked "pro" by storeAccount must not become a plan
    // choice on restart, or it would get the guide it should skip.
    if (!settings.contains(QStringLiteral("pro/languagesChosen"))) {
        m_planChosen = !m_accountChoice.isEmpty();
        m_languagesChosen = m_guideDone || signedIn() || isActive() || !m_accountChoice.isEmpty();
    } else {
        m_languagesChosen = settings.value(QStringLiteral("pro/languagesChosen"), false).toBool();
        m_planChosen = settings.value(QStringLiteral("pro/planChosen"), false).toBool();
    }
    settings.setValue(QStringLiteral("pro/languagesChosen"), m_languagesChosen);
    settings.setValue(QStringLiteral("pro/planChosen"), m_planChosen);
}

bool ProService::guideRequired() const
{
    if (m_guideDone || (!signedIn() && !isActive()))
        return false;
    // The key guide is only for someone who just made the Pro/Free
    // choice in onboarding (#241): Start free, or Pro after paying /
    // using a code. An account that already owned Pro before any
    // choice goes straight to the main screen, guide included in
    // that skip — including the pending 4th computer, who removes an
    // old computer from the Pro page; never locked in onboarding.
    return m_planChosen && (m_accountChoice != QStringLiteral("pro") || proOwned());
}

bool ProService::onboardingRequired() const
{
    // Google sign-in is required for every user (#241): signed out
    // always shows onboarding (languages first on first run, then
    // Google), even after the guide was done once. Existing
    // signed-in and already-Pro users go straight to main below.
    if (!signedIn() && !isActive())
        return true;
    if (guideRequired())
        return true;
    if (m_guideDone)
        return false;
    // Signed in, no plan choice yet and Pro not already owned: the
    // Pro-or-Free choice. Already Pro: straight to main. Chose Pro
    // but not owned yet: stay on checkout/code (or switch to Free).
    if (!m_planChosen)
        return !proOwned();
    return m_accountChoice == QStringLiteral("pro") && !proOwned();
}

void ProService::chooseAccount(const QString &choice)
{
    if (choice != QStringLiteral("free") && choice != QStringLiteral("pro"))
        return;
    m_accountChoice = choice;
    m_planChosen = true;
    m_onboardingStarted = true;
    QSettings settings;
    settings.setValue(QStringLiteral("pro/accountChoice"), m_accountChoice);
    settings.setValue(QStringLiteral("pro/planChosen"), true);
    settings.setValue(QStringLiteral("pro/onboardingStarted"), true);
    emit changed();
}

void ProService::finishLanguages()
{
    m_languagesChosen = true;
    m_onboardingStarted = true;
    QSettings settings;
    settings.setValue(QStringLiteral("pro/languagesChosen"), true);
    settings.setValue(QStringLiteral("pro/onboardingStarted"), true);
    emit changed();
}

void ProService::finishGuide()
{
    m_guideDone = true;
    QSettings().setValue(QStringLiteral("pro/guideDone"), true);
    emit changed();
}

void ProService::applyEntitlementToken(const QString &token, bool store)
{
    Claims claims;
    QString error;
    if (!verifyEntitlementToken(token, licencePublicKeys(), effectiveNow(), m_deviceId, &claims, &error)) {
        m_hasClaims = false;
        m_claims = {};
        if (store)
            setStatus(error, LiveStatus::Kind::Problem);
        return;
    }
    m_claims = claims;
    m_hasClaims = true;
    if (m_email.isEmpty())
        m_email = claims.email;
    if (store) {
        SecretStore::instance()->write(QStringLiteral("pro/entitlementToken"),
                                       QStringLiteral("pro/entitlementTokenPlain"), token);
        QSettings().setValue(QStringLiteral("pro/email"), m_email);
    }
    m_wasActive = isActive();
}

void ProService::applyDevices(const QJsonObject &json)
{
    // Pro-only, enforced client-side too: a Free/expired answer never
    // keeps a computer list, even from an older server.
    const bool proAnswer = json.value(QStringLiteral("pro")).toBool() ||
                           json.value(QStringLiteral("error")).toString() == QStringLiteral("device_limit");
    m_deviceLimitApplies = json.contains(QStringLiteral("device_limit_applies"))
                               ? json.value(QStringLiteral("device_limit_applies")).toBool() && proAnswer
                               : proAnswer;
    if (!m_deviceLimitApplies) {
        m_devices.clear();
        m_deviceRemovalsUsed = 0;
        m_deviceRemovalNextText.clear();
        QSettings().remove(QStringLiteral("pro/devices"));
        QSettings().remove(QStringLiteral("pro/deviceRemovalsUsed"));
        QSettings().remove(QStringLiteral("pro/deviceRemovalNextText"));
        return;
    }
    const QJsonObject removals = json.value(QStringLiteral("device_removals")).toObject();
    if (!removals.isEmpty()) {
        m_deviceRemovalsMax = qBound(1, removals.value(QStringLiteral("device_removals_max_30d")).toInt(3), 99);
        m_deviceRemovalsUsed = qBound(0, removals.value(QStringLiteral("device_removals_used_30d")).toInt(0), 99);
        const QDateTime next = QDateTime::fromString(
            removals.value(QStringLiteral("device_removal_next_allowed_at")).toString(), Qt::ISODate);
        m_deviceRemovalNextText = next.isValid() ? dateText(next.toSecsSinceEpoch()) : QString();
        QSettings().setValue(QStringLiteral("pro/deviceRemovalsUsed"), m_deviceRemovalsUsed);
        QSettings().setValue(QStringLiteral("pro/deviceRemovalsMax"), m_deviceRemovalsMax);
        QSettings().setValue(QStringLiteral("pro/deviceRemovalNextText"), m_deviceRemovalNextText);
    }
    if (json.contains(QStringLiteral("devices_max"))) {
        m_devicesMax = qBound(1, json.value(QStringLiteral("devices_max")).toInt(kDeviceLimit), 20);
        QSettings().setValue(QStringLiteral("pro/devicesMax"), m_devicesMax);
    }
    if (!json.contains(QStringLiteral("devices")))
        return;
    QVariantList out;
    for (const QJsonValue &item : json.value(QStringLiteral("devices")).toArray()) {
        const QJsonObject device = item.toObject();
        QString id = device.value(QStringLiteral("id")).toString().left(100);
        if (id.isEmpty())
            id = device.value(QStringLiteral("device_id")).toString().left(100);
        if (id.isEmpty())
            continue;
        out << QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("name"), device.value(QStringLiteral("name")).toString().trimmed().left(80)},
            {QStringLiteral("platform"), device.value(QStringLiteral("platform")).toString().trimmed().left(40)},
            {QStringLiteral("current"), id == m_deviceId}};
        if (out.size() >= 20)
            break;
    }
    m_devices = out;
    QSettings().setValue(QStringLiteral("pro/devices"), m_devices);
}

QString ProService::deviceRemovalNote() const
{
    if (!m_deviceLimitApplies || m_deviceRemovalsUsed <= 0)
        return QString();
    if (deviceRemovalLimitReached()) {
        return m_deviceRemovalNextText.isEmpty() ? tr("You have removed %1 computers in the last 30 days. "
                                                      "If you need help sooner, contact support.")
                                                       .arg(m_deviceRemovalsMax)
                                                 : tr("You have removed %1 computers in the last 30 days. "
                                                      "You can remove another computer after %2. "
                                                      "If you need help sooner, contact support.")
                                                       .arg(m_deviceRemovalsMax)
                                                       .arg(m_deviceRemovalNextText);
    }
    return tr("You have removed %1 of %2 computers in the last 30 days.")
        .arg(m_deviceRemovalsUsed)
        .arg(m_deviceRemovalsMax);
}

void ProService::applySubscription(const QJsonObject &summary)
{
    if (summary.isEmpty()) {
        clearSubscription();
        return;
    }
    m_subscriptionKnown = true;
    m_hasSubscription = summary.value(QStringLiteral("has_subscription")).toBool();
    const QString plan = summary.value(QStringLiteral("plan")).toString().trimmed().toLower();
    m_subscriptionPlan = (plan == QStringLiteral("monthly") || plan == QStringLiteral("yearly")) ? plan : QString();
    m_subscriptionStatus = summary.value(QStringLiteral("status")).toString().trimmed().toLower().left(40);
    m_subscriptionNote = summary.value(QStringLiteral("note")).toString().trimmed().left(300);
    m_cancelAtPeriodEnd = m_hasSubscription && summary.value(QStringLiteral("cancel_at_period_end")).toBool();
    m_canCancel = m_hasSubscription && summary.value(QStringLiteral("can_cancel")).toBool();
    m_canResume = m_hasSubscription && summary.value(QStringLiteral("can_resume")).toBool();
    m_canManage = m_hasSubscription && summary.value(QStringLiteral("manageable")).toBool();
    m_duplicateSubscriptions = qBound(0, summary.value(QStringLiteral("duplicate_subscriptions")).toInt(), 99);
    // When the paid period ends, as a moment: an "active" row whose
    // period is already over (stale summary, missed webhook) must not
    // count as a live subscription. current_period_end is the date;
    // a scheduled cancellation is the same moment when it is the only
    // one sent. No usable date: trust the status alone.
    m_subscriptionPeriodEnd = 0;
    for (const QString &key : {QStringLiteral("current_period_end"), QStringLiteral("scheduled_cancel_at")}) {
        const QDateTime when = QDateTime::fromString(summary.value(key).toString(), Qt::ISODate);
        if (when.isValid()) {
            m_subscriptionPeriodEnd = when.toSecsSinceEpoch();
            break;
        }
    }
    // The date that matters to the user: when Pro stops if they
    // cancelled, otherwise when the paid period ends (renews).
    QString endText;
    const QStringList dateKeys =
        m_cancelAtPeriodEnd ? QStringList{QStringLiteral("scheduled_cancel_at"), QStringLiteral("current_period_end")}
                            : QStringList{QStringLiteral("current_period_end"), QStringLiteral("scheduled_cancel_at")};
    for (const QString &key : dateKeys) {
        const QDateTime when = QDateTime::fromString(summary.value(key).toString(), Qt::ISODate);
        if (when.isValid()) {
            endText = dateText(when.toSecsSinceEpoch());
            break;
        }
    }
    m_subscriptionPeriodEndText = endText;
    QSettings().setValue(QStringLiteral("pro/subscription"), summary.toVariantMap());
}

void ProService::clearSubscription()
{
    m_subscriptionKnown = false;
    m_hasSubscription = false;
    m_subscriptionPlan.clear();
    m_subscriptionStatus.clear();
    m_subscriptionNote.clear();
    m_subscriptionPeriodEndText.clear();
    m_subscriptionPeriodEnd = 0;
    m_cancelAtPeriodEnd = false;
    m_canCancel = false;
    m_canResume = false;
    m_canManage = false;
    m_duplicateSubscriptions = 0;
    QSettings().remove(QStringLiteral("pro/subscription"));
}

bool ProService::subscriptionActive() const
{
    if (!m_hasSubscription)
        return false;
    // Paying (or in the payment-retry grace of past_due) counts;
    // paused/canceled/refunded/none do not. A cancellation scheduled
    // for the period end still counts until that moment — the paid
    // period is theirs — and an active-status row whose period has
    // already ended does not, however it is labelled.
    if (m_subscriptionStatus != QStringLiteral("active") && m_subscriptionStatus != QStringLiteral("trialing") &&
        m_subscriptionStatus != QStringLiteral("past_due"))
        return false;
    return m_subscriptionPeriodEnd <= 0 || effectiveNow() < m_subscriptionPeriodEnd;
}

bool ProService::subscriptionBlocksDelete() const
{
    // Same rule the server enforces: a subscription that would
    // still renew (not already cancelled for the period end) must
    // be cancelled first, so nobody is charged for a deleted
    // account.
    return m_hasSubscription && !m_cancelAtPeriodEnd &&
           (m_subscriptionStatus == QStringLiteral("active") || m_subscriptionStatus == QStringLiteral("trialing") ||
            m_subscriptionStatus == QStringLiteral("past_due") || m_subscriptionStatus == QStringLiteral("paused"));
}

void ProService::storeAccount(const QJsonObject &json)
{
    // Exact server account shape: account_plan free|pro,
    // entitlement_paused, device_limit. account_plan is what the
    // account owns (pro even while this computer is paused at the
    // device limit); only the licence unlocks add-ons here.
    const QString plan = json.value(QStringLiteral("account_plan")).toString().trimmed().toLower();
    if (plan == QStringLiteral("free") || plan == QStringLiteral("pro")) {
        m_accountPlan = plan;
        QSettings().setValue(QStringLiteral("pro/accountPlan"), m_accountPlan);
    }
    if (json.contains(QStringLiteral("entitlement_paused")))
        m_entitlementPaused = json.value(QStringLiteral("entitlement_paused")).toBool();
    if (json.value(QStringLiteral("device_limit")).toBool()) {
        m_deviceLimitReached = true;
        m_deviceLimitApplies = true;
    }
    const QString email = json.value(QStringLiteral("email")).toString().trimmed().left(200);
    if (!email.isEmpty()) {
        m_email = email;
        QSettings().setValue(QStringLiteral("pro/email"), m_email);
    }
    const QString name = json.value(QStringLiteral("name")).toString().trimmed().left(120);
    if (!name.isEmpty()) {
        m_name = name;
        QSettings().setValue(QStringLiteral("pro/name"), m_name);
    }
    QString session = json.value(QStringLiteral("session_token")).toString();
    if (session.isEmpty())
        session = json.value(QStringLiteral("account_token")).toString();
    if (session.isEmpty())
        session = json.value(QStringLiteral("token")).toString();
    if (!session.isEmpty()) {
        m_sessionToken = session;
        SecretStore::instance()->write(QStringLiteral("pro/sessionToken"), QStringLiteral("pro/sessionTokenPlain"),
                                       session);
    }
    applyDevices(json);
    // Pro prices come from the server answer when it sends them
    // (#236); the plain fallback stays until then, and the last
    // server prices persist for offline starts.
    m_monthlyPriceText = priceTextFrom(json, QStringLiteral("monthly"), m_monthlyPriceText);
    m_yearlyPriceText = priceTextFrom(json, QStringLiteral("yearly"), m_yearlyPriceText);
    QSettings().setValue(QStringLiteral("pro/monthlyPriceText"), m_monthlyPriceText);
    QSettings().setValue(QStringLiteral("pro/yearlyPriceText"), m_yearlyPriceText);
    if (json.value(QStringLiteral("subscription")).isObject())
        applySubscription(json.value(QStringLiteral("subscription")).toObject());
    QString token = json.value(QStringLiteral("entitlement_token")).toString();
    if (token.isEmpty())
        token = json.value(QStringLiteral("licence_token")).toString();
    if (!token.isEmpty()) {
        applyEntitlementToken(token, true);
    } else if ((json.contains(QStringLiteral("pro")) && !json.value(QStringLiteral("pro")).toBool()) ||
               (json.contains(QStringLiteral("device_registered")) &&
                !json.value(QStringLiteral("device_registered")).toBool())) {
        // The server says Pro is not active, or this computer is not one
        // of the 3 (pending device-limit session): a stored token must
        // not linger to its offline cap after a refund, expiry or
        // computer removal. Offline (no answer at all) still keeps it.
        clearEntitlement();
    }
    if (json.contains(QStringLiteral("pro")) && !json.value(QStringLiteral("pro")).toBool() &&
        json.value(QStringLiteral("error")).toString() != QStringLiteral("device_limit") &&
        !json.contains(QStringLiteral("account_plan"))) {
        // Older answer shape without account_plan: pro:false is Free.
        m_accountPlan = QStringLiteral("free");
        m_entitlementPaused = false;
        QSettings().setValue(QStringLiteral("pro/accountPlan"), m_accountPlan);
    }
    // Clicking Free first never downgrades an account that already
    // owns Pro: once the server shows a licence, a live subscription
    // or the device-limit answer, this computer is a Pro computer
    // (auto Pro when there is device room; free core + remove-an-old-
    // computer when there is not).
    if ((isActive() || subscriptionActive() || m_accountPlan == QStringLiteral("pro") ||
         json.value(QStringLiteral("error")).toString() == QStringLiteral("device_limit")) &&
        m_accountChoice != QStringLiteral("pro")) {
        m_accountChoice = QStringLiteral("pro");
        QSettings().setValue(QStringLiteral("pro/accountChoice"), m_accountChoice);
    }
}

void ProService::clearEntitlement()
{
    m_hasClaims = false;
    m_claims = {};
    m_wasActive = false;
    SecretStore::instance()->remove(QStringLiteral("pro/entitlementToken"),
                                    QStringLiteral("pro/entitlementTokenPlain"));
}

void ProService::request(const QString &method, const QString &path, const QJsonObject &body, bool authenticated,
                         std::function<void(int, const QJsonObject &, const QString &)> done, qint64 maxResponseBytes)
{
    QNetworkRequest req{QUrl(m_serverUrl + path)};
    req.setTransferTimeout(30000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("X-LangPlayer-Device-Id", m_deviceId.toUtf8());
    req.setRawHeader("X-LangPlayer-Device-Name", QSysInfo::machineHostName().left(80).toUtf8());
    req.setRawHeader("X-LangPlayer-Platform", platformName().toUtf8());
    if (authenticated && !m_sessionToken.isEmpty())
        req.setRawHeader("Authorization", "Bearer " + m_sessionToken.toUtf8());
    const QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QNetworkReply *reply =
        method == QStringLiteral("GET") ? Network::shared()->get(req) : Network::shared()->post(req, payload);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply, maxResponseBytes](qint64 got, qint64) {
        if (got > maxResponseBytes)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [reply, maxResponseBytes, done = std::move(done)] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray raw = reply->readAll().left(maxResponseBytes);
        const QJsonObject json = QJsonDocument::fromJson(raw).object();
        QString error;
        if (reply->error() != QNetworkReply::NoError && status == 0)
            error = tr("Could not reach the LangPlayer account server. Check your internet and try again.");
        done(status, json, error);
    });
}

void ProService::handleAccountReply(int status, const QJsonObject &json, const QString &error, const QString &okText)
{
    setBusy(false);
    if (!error.isEmpty()) {
        // Offline: the signed token still decides; nothing is cleared.
        // The monthly check is silent: no message, no punishment, and
        // it stays due so the next online minute retries.
        if (!m_automaticRefresh)
            setStatus(error, LiveStatus::Kind::Problem);
        emit changed();
        return;
    }
    const QString code = json.value(QStringLiteral("error")).toString();
    if (code == QStringLiteral("device_limit")) {
        storeAccount(json);
        m_deviceLimitReached = true;
        m_deviceLimitApplies = true;
        setStatus(tr("Pro is already used on %1 computers. Remove one computer, then try again.").arg(kDeviceLimit),
                  LiveStatus::Kind::Problem);
        emit changed();
        return;
    }
    if (status == 401) {
        // Only 401 means the session is dead. A 403 is a plain refusal
        // (e.g. a code made for a different email, or Pro required) and
        // must show its message below, never sign the user out. A
        // still-valid signed token keeps working offline until its cap;
        // only the session is dropped.
        m_sessionToken.clear();
        SecretStore::instance()->remove(QStringLiteral("pro/sessionToken"), QStringLiteral("pro/sessionTokenPlain"));
        setStatus(tr("Please sign in with Google again."), LiveStatus::Kind::Problem);
        emit changed();
        return;
    }
    if (error.isEmpty() && (status < 200 || status >= 300)) {
        QString message = json.value(QStringLiteral("message")).toString().trimmed().left(300);
        if (message.isEmpty())
            message = tr("That did not work. Try again in a moment.");
        setStatus(message, LiveStatus::Kind::Problem);
        emit changed();
        return;
    }
    const bool wasActive = isActive();
    m_deviceLimitReached = false;
    m_lastAccountCheck = QDateTime::currentSecsSinceEpoch();
    QSettings().setValue(QStringLiteral("pro/lastAccountCheck"), m_lastAccountCheck);
    storeAccount(json);
    if (m_automaticRefresh && okText.isEmpty() && wasActive == isActive())
        ; // Monthly check passed quietly: nothing changed, say nothing.
    else if (!okText.isEmpty())
        setStatus(okText);
    else if (isActive())
        setStatus(tr("Pro is active until %1.").arg(expiresText()));
    else if (wasActive && !subscriptionActive() && m_accountPlan != QStringLiteral("pro"))
        setStatus(tr("Pro has ended, so add-ons are paused. Your saved words and history are safe."));
    else if (subscriptionActive() || m_accountPlan == QStringLiteral("pro"))
        // Owned, but the licence has not verified on this computer:
        // say that plainly instead of implying a Free account.
        setStatus(tr("Your subscription is active. Tap Refresh to finish turning Pro on on this computer."));
    else if (signedIn())
        setStatus(m_name.isEmpty() ? tr("Signed in as %1.").arg(m_email)
                                   : tr("Signed in as %1 (%2).").arg(m_name, m_email));
    emit changed();
}

bool ProService::monthlyCheckDue(qint64 lastCheck, qint64 now)
{
    return lastCheck <= 0 || now - lastCheck >= kOfflineCapSeconds;
}

void ProService::refresh()
{
    startRefresh(false);
}

void ProService::startRefresh(bool automatic)
{
    if (m_busy || !signedIn())
        return;
    if (m_refreshFixtureOutcome != 0) {
        const int outcome = m_refreshFixtureOutcome;
        m_refreshFixtureOutcome = 0;
        setBusy(true);
        QTimer::singleShot(0, this, [this, outcome] {
            if (outcome == 1) {
                const qint64 now = effectiveNow();
                m_claims.email = m_email;
                m_claims.plan = QStringLiteral("pro");
                m_claims.deviceId = m_deviceId;
                m_claims.issuedAt = now - 60;
                m_claims.proUntil = now + 180 * 24 * 3600;
                m_claims.offlineUntil = now + kOfflineCapSeconds - 60;
                m_hasClaims = true;
                m_accountPlan = QStringLiteral("pro");
                m_entitlementPaused = false;
                m_deviceLimitReached = false;
                m_deviceLimitApplies = true;
                m_checkoutPending = false;
                setStatus(tr("Pro is active until %1.").arg(expiresText()));
            } else if (outcome == 2) {
                m_hasClaims = false;
                m_claims = {};
                m_accountPlan = QStringLiteral("pro");
                m_entitlementPaused = true;
                m_deviceLimitReached = true;
                m_deviceLimitApplies = true;
                setStatus(
                    tr("Pro is already used on %1 computers. Remove one computer, then try again.").arg(kDeviceLimit),
                    LiveStatus::Kind::Problem);
            } else {
                m_accountPlan = QStringLiteral("free");
                m_entitlementPaused = false;
            }
            m_wasActive = isActive();
            setBusy(false);
            emit changed();
            emit refreshFinished();
        });
        return;
    }
    setBusy(true);
    m_automaticRefresh = automatic;
    request(QStringLiteral("GET"), QStringLiteral("/api/me"), {}, true,
            [this](int status, const QJsonObject &json, const QString &error) {
                handleAccountReply(status, json, error, {});
                if (isActive() || subscriptionActive())
                    m_checkoutPending = false;
                emit refreshFinished();
            });
}

void ProService::refreshIfNeeded()
{
    if (m_busy || !signedIn() || isActive())
        return;
    if (!m_checkoutPending && !subscriptionActive() && m_accountPlan != QStringLiteral("pro") && !m_deviceLimitReached)
        return;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (now - m_lastRefreshIfNeeded < 10)
        return;
    m_lastRefreshIfNeeded = now;
    startRefresh(true);
}

void ProService::checkout(const QString &plan)
{
    if (m_busy)
        return;
    // Never sell Pro twice: a verified licence, or a subscription the
    // server already calls active, means there is nothing to buy —
    // even when the licence has not verified on this computer yet
    // (the fix then is Refresh, not another checkout).
    if (proOwned()) {
        setStatus(tr("You already have Pro. No need to buy it again."));
        emit changed();
        return;
    }
    if (!signedIn()) {
        setStatus(tr("Sign in with Google first, then choose Pro."), LiveStatus::Kind::Problem);
        emit changed();
        return;
    }
    if (plan != QStringLiteral("monthly") && plan != QStringLiteral("yearly"))
        return;
    setBusy(true);
    setStatus(tr("Opening secure checkout…"));
    request(QStringLiteral("POST"), QStringLiteral("/api/checkout"), {{QStringLiteral("plan"), plan}}, true,
            [this](int status, const QJsonObject &json, const QString &error) {
                setBusy(false);
                const QString url = json.value(QStringLiteral("checkout_url")).toString();
                if (!error.isEmpty() || status < 200 || status >= 300 || !isAllowedCheckoutUrl(url)) {
                    if (status == 409 &&
                        json.value(QStringLiteral("error")).toString() == QStringLiteral("already_subscribed")) {
                        // The server knows a live subscription we had
                        // not seen yet (bought on another computer, or
                        // a stale summary here). Take its word, refresh
                        // the subscription state if it sent one, and
                        // say it plainly — no checkout was opened.
                        if (json.value(QStringLiteral("subscription")).isObject())
                            applySubscription(json.value(QStringLiteral("subscription")).toObject());
                        else if (json.contains(QStringLiteral("has_subscription")))
                            applySubscription(json);
                        setStatus(tr("You already have Pro. No need to buy it again."));
                        emit changed();
                        return;
                    }
                    if (json.value(QStringLiteral("error")).toString() == QStringLiteral("device_limit")) {
                        storeAccount(json);
                        m_deviceLimitReached = true;
                        m_deviceLimitApplies = true;
                    }
                    QString message = error;
                    if (message.isEmpty() && status == 401)
                        message = tr("Please sign in with Google again.");
                    if (message.isEmpty())
                        message = json.value(QStringLiteral("message")).toString().trimmed().left(300);
                    if (message.isEmpty())
                        message = tr("Checkout could not be opened. Try again in a moment.");
                    setStatus(message, LiveStatus::Kind::Problem);
                    emit changed();
                    return;
                }
                if (!QDesktopServices::openUrl(QUrl(url))) {
                    setStatus(tr("Checkout could not be opened. Try again in a moment."), LiveStatus::Kind::Problem);
                } else {
                    // Returning to the app / opening Settings now
                    // re-checks entitlement by itself (refreshIfNeeded).
                    m_checkoutPending = true;
                    m_lastRefreshIfNeeded = 0;
                    setStatus(tr("Finish checkout in your browser, then come back here. Pro turns on by itself."));
                }
                emit changed();
            });
}

void ProService::redeemCode(const QString &code)
{
    if (m_busy)
        return;
    // A code is for getting Pro, not for stacking on a live
    // subscription/licence (the card is hidden then; this is the
    // belt to that braces, e.g. a code typed before Refresh landed).
    if (proOwned()) {
        setStatus(tr("You already have Pro. No need to use a code."));
        emit changed();
        return;
    }
    if (!signedIn()) {
        setStatus(tr("Sign in with Google first. The code must match your Google email."), LiveStatus::Kind::Problem);
        emit changed();
        return;
    }
    const QString trimmed = code.trimmed().left(100);
    if (trimmed.isEmpty())
        return;
    setBusy(true);
    request(QStringLiteral("POST"), QStringLiteral("/api/redeem"), {{QStringLiteral("code"), trimmed}}, true,
            [this](int status, const QJsonObject &json, const QString &error) {
                handleAccountReply(status, json, error, isActive() ? QString() : tr("Code accepted. Pro is active."));
            });
}

void ProService::removeDevice(const QString &id)
{
    if (m_busy || !signedIn() || id.isEmpty() || id == m_deviceId || (!isActive() && !m_deviceLimitReached))
        return;
    setBusy(true);
    request(QStringLiteral("POST"), QStringLiteral("/api/devices/remove"), {{QStringLiteral("device_id"), id}}, true,
            [this](int status, const QJsonObject &json, const QString &error) {
                // No fixed ok text: removing a computer from the pending
                // 4th computer registers this one and activates Pro, and
                // the status should say so.
                handleAccountReply(status, json, error, {});
            });
}

bool ProService::handlePlainRefusal(int status, const QJsonObject &json, const QString &error)
{
    setBusy(false);
    if (!error.isEmpty()) {
        // Offline: nothing changed on the server, nothing is
        // cleared here, and the signed token still decides Pro.
        setStatus(error, LiveStatus::Kind::Problem);
        emit changed();
        return true;
    }
    if (json.value(QStringLiteral("error")).toString() == QStringLiteral("device_limit")) {
        // A 409 device_limit is a plain pause, never a sign-out:
        // the pending session stays, free core keeps working.
        storeAccount(json);
        m_deviceLimitReached = true;
        m_deviceLimitApplies = true;
        setStatus(tr("Remove one old computer first, then try again."), LiveStatus::Kind::Problem);
        emit changed();
        return true;
    }
    if (status == 401) {
        // Only 401 means the session is dead; a 403/409 is a plain
        // refusal shown below and never signs the user out.
        m_sessionToken.clear();
        SecretStore::instance()->remove(QStringLiteral("pro/sessionToken"), QStringLiteral("pro/sessionTokenPlain"));
        setStatus(tr("Please sign in with Google again."), LiveStatus::Kind::Problem);
        emit changed();
        return true;
    }
    if (error.isEmpty() && (status < 200 || status >= 300)) {
        QString message = json.value(QStringLiteral("message")).toString().trimmed().left(300);
        if (message.isEmpty())
            message = tr("That did not work. Try again in a moment.");
        setStatus(message, LiveStatus::Kind::Problem);
        emit changed();
        return true;
    }
    return false;
}

// The subscription/account calls share one guard: signed in and not
// already busy. A pending device-limit session may still use
// subscription and export (server contract); only account deletion
// stays guarded while pending, like checkout/redeem/download.

void ProService::cancelSubscription()
{
    if (m_busy || !signedIn())
        return;
    setBusy(true);
    setStatus(tr("Cancelling…"));
    request(QStringLiteral("POST"), QStringLiteral("/api/subscription/cancel"), {}, true,
            [this](int status, const QJsonObject &json, const QString &error) {
                if (handlePlainRefusal(status, json, error))
                    return;
                applySubscription(json);
                QString message = json.value(QStringLiteral("message")).toString().trimmed().left(300);
                if (message.isEmpty())
                    message = m_subscriptionNote;
                if (message.isEmpty())
                    message = tr("Cancelled. Pro stays on until the end of the paid period, then stops. "
                                 "You will not be charged again.");
                setStatus(message);
                emit changed();
            });
}

void ProService::resumeSubscription()
{
    if (m_busy || !signedIn())
        return;
    setBusy(true);
    setStatus(tr("Keeping your Pro…"));
    request(QStringLiteral("POST"), QStringLiteral("/api/subscription/resume"), {}, true,
            [this](int status, const QJsonObject &json, const QString &error) {
                if (handlePlainRefusal(status, json, error))
                    return;
                applySubscription(json);
                QString message = json.value(QStringLiteral("message")).toString().trimmed().left(300);
                if (message.isEmpty())
                    message = tr("Subscription resumed. It will renew as before.");
                setStatus(message);
                emit changed();
            });
}

void ProService::manageBilling()
{
    if (m_busy || !signedIn())
        return;
    setBusy(true);
    setStatus(tr("Opening billing…"));
    request(QStringLiteral("POST"), QStringLiteral("/api/subscription/manage"), {}, true,
            [this](int status, const QJsonObject &json, const QString &error) {
                if (handlePlainRefusal(status, json, error))
                    return;
                // One-time Paddle link, opened now and never stored.
                const QString url = json.value(QStringLiteral("manage_url")).toString();
                if (!isAllowedManageUrl(url) || !QDesktopServices::openUrl(QUrl(url)))
                    setStatus(tr("Billing could not be opened. Try again in a moment."), LiveStatus::Kind::Problem);
                else
                    setStatus(tr("Billing opened in your browser. That link works once; "
                                 "tap Manage billing again for a fresh one."));
                emit changed();
            });
}

void ProService::exportAccountData(const QUrl &file)
{
    if (m_busy || !signedIn())
        return;
    QString target = file.isLocalFile() ? file.toLocalFile() : file.toString();
    if (target.isEmpty())
        return;
    if (!target.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive))
        target += QStringLiteral(".json");
    setBusy(true);
    setStatus(tr("Getting your account data…"));
    request(
        QStringLiteral("GET"), QStringLiteral("/api/account/export"), {}, true,
        [this, target](int status, const QJsonObject &json, const QString &error) {
            if (handlePlainRefusal(status, json, error))
                return;
            if (!json.value(QStringLiteral("account")).isObject()) {
                setStatus(tr("Your account data could not be downloaded. Try again in a moment."),
                          LiveStatus::Kind::Problem);
                emit changed();
                return;
            }
            QSaveFile out(target);
            const QByteArray bytes = QJsonDocument(json).toJson(QJsonDocument::Indented);
            if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit()) {
                setStatus(tr("Your account data could not be saved to that file. Choose another place."),
                          LiveStatus::Kind::Problem);
                emit changed();
                return;
            }
            setStatus(tr("Saved your account data to %1.").arg(QFileInfo(target).fileName()));
            emit changed();
        },
        kMaxExportBytes);
}

void ProService::deleteAccount(const QString &confirmEmail)
{
    if (m_busy || !signedIn() || m_deviceLimitReached)
        return;
    const QString trimmed = confirmEmail.trimmed().left(200);
    if (trimmed.isEmpty())
        return;
    setBusy(true);
    setStatus(tr("Deleting your account…"));
    request(QStringLiteral("POST"), QStringLiteral("/api/account/delete"), {{QStringLiteral("confirm_email"), trimmed}},
            true, [this](int status, const QJsonObject &json, const QString &error) {
                if (handlePlainRefusal(status, json, error))
                    return;
                QString message = json.value(QStringLiteral("message")).toString().trimmed().left(300);
                if (message.isEmpty())
                    message = tr("Your LangPlayer account is deleted. Words, history and settings "
                                 "in the app on this computer are untouched.");
                clearLocalAccount(message, true);
            });
}

void ProService::clearLocalAccount(const QString &statusText, bool clearChoice)
{
    m_sessionToken.clear();
    m_email.clear();
    m_name.clear();
    m_devices.clear();
    m_devicesMax = kDeviceLimit;
    m_deviceRemovalsUsed = 0;
    m_deviceRemovalNextText.clear();
    m_hasClaims = false;
    m_claims = {};
    m_deviceLimitReached = false;
    m_deviceLimitApplies = false;
    m_accountPlan.clear();
    m_entitlementPaused = false;
    clearSubscription();
    SecretStore::instance()->remove(QStringLiteral("pro/sessionToken"), QStringLiteral("pro/sessionTokenPlain"));
    SecretStore::instance()->remove(QStringLiteral("pro/entitlementToken"),
                                    QStringLiteral("pro/entitlementTokenPlain"));
    QSettings settings;
    settings.remove(QStringLiteral("pro/email"));
    settings.remove(QStringLiteral("pro/name"));
    settings.remove(QStringLiteral("pro/devices"));
    settings.remove(QStringLiteral("pro/devicesMax"));
    settings.remove(QStringLiteral("pro/deviceRemovalsUsed"));
    settings.remove(QStringLiteral("pro/deviceRemovalsMax"));
    settings.remove(QStringLiteral("pro/deviceRemovalNextText"));
    settings.remove(QStringLiteral("pro/accountPlan"));
    if (clearChoice) {
        m_accountChoice.clear();
        m_planChosen = false;
        settings.remove(QStringLiteral("pro/accountChoice"));
        settings.remove(QStringLiteral("pro/planChosen"));
    }
    setStatus(statusText);
    m_wasActive = false;
    emit changed();
}

void ProService::signOut()
{
    if (signedIn())
        request(QStringLiteral("POST"), QStringLiteral("/api/logout"), {}, true,
                [](int, const QJsonObject &, const QString &) {});
    clearLocalAccount(tr("Signed out. Add-ons are paused; your saved words and history are safe."), false);
}

void ProService::fail(const QString &text, LiveStatus::Kind kind)
{
    setBusy(false);
    setStatus(text, kind);
    if (m_googleServer && m_googleServer->listening()) {
        m_googleServer->markAnswered();
        m_googleServer->setDonePage(text);
        m_googleServer->closeAfter(120000);
    }
    emit changed();
}

void ProService::cancelSignIn()
{
    if (m_googleServer && m_googleServer->listening() && !m_googleServer->answered())
        fail(tr("Sign-in cancelled."), LiveStatus::Kind::Done);
}

void ProService::signInWithGoogle()
{
    if (m_busy)
        return;
    setBusy(true);
    setStatus(tr("Opening Google sign-in in your browser…"));
    m_verifier = randomToken(32);
    m_state = randomToken(16);
    if (!m_googleServer)
        m_googleServer = new OAuthLoopback(this);
    const bool started = m_googleServer->start([this](const QUrlQuery &query) -> QString {
        if (query.queryItemValue(QStringLiteral("state")) != m_state)
            return QStringLiteral("This sign-in link is old. Return to LangPlayer and try again.");
        if (!query.queryItemValue(QStringLiteral("error")).isEmpty()) {
            fail(tr("Google sign-in was cancelled."), LiveStatus::Kind::Done);
            return QStringLiteral("Sign-in was cancelled. You can close this window.");
        }
        const QString code = query.queryItemValue(QStringLiteral("code"));
        if (code.isEmpty())
            return {};
        m_googleServer->markAnswered();
        m_googleServer->setDonePage(tr("LangPlayer is finishing sign-in. Return to the app."));
        setStatus(tr("Google confirmed. Finishing sign-in…"));
        emit changed();
        exchangeGoogleCode(code);
        return tr("LangPlayer is finishing sign-in. Return to the app.");
    });
    if (!started) {
        fail(tr("Google sign-in could not start on this computer. Please try again."));
        return;
    }
    m_redirect = m_googleServer->redirectUri();

    QUrl url(QStringLiteral("https://accounts.google.com/o/oauth2/v2/auth"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("client_id"), GoogleAuth::instance()->clientId());
    query.addQueryItem(QStringLiteral("redirect_uri"), m_redirect);
    query.addQueryItem(QStringLiteral("response_type"), QStringLiteral("code"));
    // Pro sign-in asks for name + email only: no Drive, no offline access.
    query.addQueryItem(QStringLiteral("scope"), QStringLiteral("openid email profile"));
    query.addQueryItem(QStringLiteral("code_challenge"),
                       base64Url(QCryptographicHash::hash(m_verifier.toUtf8(), QCryptographicHash::Sha256)));
    query.addQueryItem(QStringLiteral("code_challenge_method"), QStringLiteral("S256"));
    query.addQueryItem(QStringLiteral("access_type"), QStringLiteral("online"));
    query.addQueryItem(QStringLiteral("prompt"), QStringLiteral("select_account"));
    query.addQueryItem(QStringLiteral("state"), m_state);
    url.setQuery(query);
    if (!QDesktopServices::openUrl(url))
        fail(tr("Could not open a browser for Google sign-in."));
}

void ProService::exchangeGoogleCode(const QString &code)
{
    if (code.isEmpty()) {
        fail(tr("Google sign-in did not finish. Try again."));
        return;
    }
    const QJsonObject body{
        {QStringLiteral("code"), code},
        {QStringLiteral("redirect_uri"), m_redirect},
        {QStringLiteral("code_verifier"), m_verifier},
        {QStringLiteral("device"), QJsonObject{{QStringLiteral("id"), m_deviceId},
                                               {QStringLiteral("name"), QSysInfo::machineHostName().left(80)},
                                               {QStringLiteral("platform"), platformName()}}}};
    request(QStringLiteral("POST"), QStringLiteral("/api/google/exchange"), body, false,
            [this](int status, const QJsonObject &json, const QString &error) {
                // A 401 here is the server failing to exchange the
                // Google code, not a dead session: show its real
                // message instead of looping "sign in again".
                if (error.isEmpty() && (status < 200 || status >= 300)) {
                    // Any exchange refusal (incl. old servers: 401 with
                    // the reason in "error", no "message") shows its
                    // real reason, never "sign in again".
                    QString message = json.value(QStringLiteral("message")).toString().trimmed().left(300);
                    if (message.isEmpty())
                        message = json.value(QStringLiteral("error")).toString().trimmed().left(300);
                    if (message.isEmpty())
                        message = tr("Google sign-in failed on the server. Try again.");
                    fail(message);
                    return;
                }
                handleAccountReply(status, json, error, {});
                if (m_googleServer) {
                    m_googleServer->setDonePage(signedIn() ? tr("LangPlayer is signed in. You can close this window.")
                                                           : m_live.text);
                    m_googleServer->closeAfter(120000);
                }
            });
}

void ProService::requestPluginDownload(const QString &id, const QString &kind,
                                       std::function<void(const Download &, const QString &)> done)
{
    // Free-flagged catalog entries (#255) are decided by the server:
    // a signed-in Free user may ask, and the server answers only for
    // free entries (403 pro_required otherwise). Signed out: no ask.
    if (!signedIn()) {
        done({}, tr("Sign in with Google on the Pro page, then try again."));
        return;
    }
    const QJsonObject body{{QStringLiteral("id"), id},
                           {QStringLiteral("kind"), kind},
                           {QStringLiteral("platform"), platformName().toLower()}};
    request(QStringLiteral("POST"), QStringLiteral("/api/plugins/download"), body, true,
            [this, id, done = std::move(done)](int status, const QJsonObject &json, const QString &error) {
                if (!error.isEmpty()) {
                    done({}, error);
                    return;
                }
                if (status == 401) {
                    done({}, tr("Please sign in with Google again on the Pro page."));
                    return;
                }
                if (error.isEmpty() && (status < 200 || status >= 300)) {
                    // 403 pro_required / 404 not ready / 409 device_limit:
                    // show the server's plain message; only 401 above is
                    // a sign-in problem.
                    if (json.value(QStringLiteral("error")).toString() == QStringLiteral("device_limit")) {
                        storeAccount(json);
                        m_deviceLimitReached = true;
                        emit changed();
                    }
                    QString message = json.value(QStringLiteral("message")).toString().trimmed().left(300);
                    if (message.isEmpty())
                        message = tr("That add-on download is not ready yet. Try again in a moment.");
                    done({}, message);
                    return;
                }
                Download download;
                download.url = json.value(QStringLiteral("download_url")).toString();
                download.sha256 = json.value(QStringLiteral("sha256")).toString().trimmed().toLower();
                download.version = json.value(QStringLiteral("version")).toString().trimmed().left(40);
                download.freeAddon = json.value(QStringLiteral("free")).toBool(false);
                download.hidden = json.value(QStringLiteral("hidden")).toBool(false);
                download.autoInstall = json.value(QStringLiteral("autoInstall")).toBool(false);
                const QString signature = json.value(QStringLiteral("signature")).toString();
                const QString kid = json.value(QStringLiteral("kid")).toString().trimmed().left(64);
                const QUrl parsed(download.url);
                const bool urlOk =
                    parsed.scheme() == u"https" && !parsed.host().isEmpty() && parsed.userInfo().isEmpty();
                // A local sandbox server may hand out a localhost http
                // link (dev/sandbox builds, or the test seam, only);
                // production is https.
                const bool localOk = (!productionBuild() || m_serverUrlForTesting) &&
                                     m_serverUrl.startsWith(QStringLiteral("http://")) &&
                                     isAllowedServerUrl(download.url, false);
                if (download.version.isEmpty() || (!urlOk && !localOk)) {
                    done({}, tr("That add-on download is not ready yet. Try again in a moment."));
                    return;
                }
                const QList<QByteArray> keys =
                    m_pluginKeysForTesting.isEmpty() ? pluginPublicKeys() : m_pluginKeysForTesting;
                if (!verifyPackageSignature(id, download.version, download.sha256, signature, keys, kid)) {
                    done({}, tr("That add-on download could not be verified, so nothing was installed."));
                    return;
                }
                // Flags grant only when server-signed (#255). An old
                // server without flags_signature: all flags false,
                // Pro behaviour exactly as before.
                download.flagsVerified = verifyCatalogFlagsSignature(
                    id, download.version, download.sha256, download.freeAddon, download.hidden, download.autoInstall,
                    json.value(QStringLiteral("flags_signature")).toString(), keys, kid);
                if (!download.flagsVerified) {
                    download.freeAddon = false;
                    download.hidden = false;
                    download.autoInstall = false;
                }
                done(download, {});
            });
}

void ProService::setEntitlementForTesting(const QString &token, const QByteArray &publicKey)
{
    Claims claims;
    QString error;
    if (verifyEntitlementToken(token, publicKey, effectiveNow(), m_deviceId, &claims, &error)) {
        m_claims = claims;
        m_hasClaims = true;
        m_email = claims.email;
        m_sessionToken = QStringLiteral("test-session");
    } else {
        m_hasClaims = false;
        m_claims = {};
    }
    m_wasActive = isActive();
    emit changed();
}

void ProService::setActiveForTesting(bool active, bool expired)
{
    const qint64 now = effectiveNow();
    m_claims.email = QStringLiteral("test@example.com");
    m_claims.plan = QStringLiteral("pro");
    m_claims.deviceId = m_deviceId;
    m_claims.issuedAt = now - 3600;
    m_claims.proUntil = expired ? now - 60 : now + 180 * 24 * 3600;
    m_claims.offlineUntil = expired ? now - 60 : now + kOfflineCapSeconds - 3600;
    m_hasClaims = active || expired;
    m_email = m_hasClaims ? m_claims.email : QString();
    m_sessionToken = m_hasClaims ? QStringLiteral("test-session") : QString();
    m_deviceLimitReached = false;
    m_deviceLimitApplies = active;
    m_accountPlan = active ? QStringLiteral("pro") : QStringLiteral("free");
    m_entitlementPaused = false;
    clearSubscription();
    // Fixture assumes an existing Pro user: no onboarding/guide.
    m_guideDone = true;
    m_wasActive = isActive();
    emit changed();
}

void ProService::setOnboardingForTesting(const QString &choice, bool guideDone, bool signedInState, bool proActive,
                                         bool languagesChosen)
{
    m_accountChoice = choice;
    m_planChosen = !choice.isEmpty();
    m_languagesChosen = languagesChosen;
    m_guideDone = guideDone;
    m_onboardingStarted = true;
    m_email = signedInState || proActive ? QStringLiteral("test@example.com") : QString();
    m_sessionToken = signedInState || proActive ? QStringLiteral("test-session") : QString();
    m_hasClaims = proActive;
    if (proActive) {
        const qint64 now = effectiveNow();
        m_claims.email = m_email;
        m_claims.plan = QStringLiteral("pro");
        m_claims.deviceId = m_deviceId;
        m_claims.issuedAt = now - 3600;
        m_claims.proUntil = now + 180 * 24 * 3600;
        m_claims.offlineUntil = now + kOfflineCapSeconds - 3600;
    } else {
        m_claims = {};
    }
    m_deviceLimitReached = false;
    m_deviceLimitApplies = proActive;
    m_accountPlan = proActive ? QStringLiteral("pro") : QStringLiteral("free");
    m_entitlementPaused = false;
    clearSubscription();
    m_wasActive = isActive();
    emit changed();
}

void ProService::setServerUrlForTesting(const QString &url)
{
    // Test seam: fake localhost servers must work in either build mode.
    if (isAllowedServerUrl(url, false)) {
        m_serverUrl = url;
        m_serverUrlForTesting = true;
    }
}

void ProService::setPluginKeysForTesting(const QList<QByteArray> &keys)
{
    m_pluginKeysForTesting = keys;
}

void ProService::setNowForTesting(qint64 unixSeconds)
{
    m_nowForTesting = unixSeconds;
    m_wasActive = isActive();
    emit changed();
}

void ProService::clearForTesting()
{
    m_nowForTesting = 0;
    m_serverUrl = productionServerUrl();
    m_serverUrlForTesting = false;
    m_pluginKeysForTesting.clear();
    m_hasClaims = false;
    m_claims = {};
    m_email.clear();
    m_name.clear();
    m_sessionToken.clear();
    m_devices.clear();
    m_devicesMax = kDeviceLimit;
    m_deviceRemovalsUsed = 0;
    m_deviceRemovalsMax = 3;
    m_deviceRemovalNextText.clear();
    m_deviceLimitReached = false;
    m_deviceLimitApplies = false;
    m_accountPlan.clear();
    m_entitlementPaused = false;
    m_checkoutPending = false;
    m_lastRefreshIfNeeded = 0;
    m_refreshFixtureOutcome = 0;
    clearSubscription();
    m_live.text.clear();
    m_accountChoice.clear();
    m_planChosen = false;
    m_languagesChosen = false;
    m_guideDone = false;
    m_onboardingStarted = true;
    m_wasActive = false;
    emit changed();
}

void ProService::setSubscriptionForTesting(const QJsonObject &summary)
{
    applySubscription(summary);
    emit changed();
}

void ProService::setRefreshFixtureForTesting(int outcome)
{
    m_refreshFixtureOutcome = outcome;
}

void ProService::setDeviceLimitForTesting(const QVariantList &devices)
{
    m_email = QStringLiteral("test@example.com");
    m_sessionToken = QStringLiteral("test-session");
    m_hasClaims = false;
    m_claims = {};
    m_devices = devices;
    m_devicesMax = kDeviceLimit;
    m_deviceLimitReached = true;
    m_deviceLimitApplies = true;
    m_accountPlan = QStringLiteral("pro");
    m_entitlementPaused = true;
    m_wasActive = false;
    emit changed();
}

QString ProService::priceTextFrom(const QJsonObject &account, const QString &plan, const QString &fallback)
{
    const auto clean = [](QString text) {
        text = text.trimmed().left(24);
        static const QRegularExpression plain(QStringLiteral("^[A-Z$€£¥]{0,3} ?[0-9]+([.,][0-9]{1,2})? ?[A-Z]{0,3}$"));
        return plain.match(text).hasMatch() ? text : QString();
    };
    const QJsonObject pricing = account.value(QStringLiteral("pricing")).toObject();
    const QJsonValue entry = pricing.value(plan);
    if (entry.isString()) {
        const QString text = clean(entry.toString());
        if (!text.isEmpty())
            return text;
    }
    if (entry.isObject()) {
        const QJsonObject row = entry.toObject();
        QString text = clean(row.value(QStringLiteral("display")).toString());
        if (text.isEmpty())
            text = clean(row.value(QStringLiteral("priceText")).toString());
        if (!text.isEmpty())
            return text;
        const double amount = row.value(QStringLiteral("amount")).toDouble(0);
        const QString currency = row.value(QStringLiteral("currency")).toString().trimmed().toUpper().left(3);
        if (amount > 0 && amount < 100000) {
            const QString number = qFuzzyCompare(amount, qRound(amount)) ? QString::number(qRound(amount))
                                                                         : QString::number(amount, 'f', 2);
            text = clean(
                (currency == QStringLiteral("USD") || currency.isEmpty() ? QStringLiteral("$") : currency + u' ') +
                number);
            if (!text.isEmpty())
                return text;
        }
    }
    for (const QJsonValue &value : account.value(QStringLiteral("plans")).toArray()) {
        const QJsonObject row = value.toObject();
        if (row.value(QStringLiteral("id")).toString() != plan &&
            row.value(QStringLiteral("interval")).toString() != plan)
            continue;
        const QString text = clean(row.value(QStringLiteral("display")).toString());
        if (!text.isEmpty())
            return text;
    }
    return fallback;
}
