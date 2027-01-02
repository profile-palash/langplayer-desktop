#pragma once

#include "livestatus.h"

#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>
#include <QUrl>
#include <QVariantList>

#include <functional>

class QJSEngine;
class QQmlEngine;
class OAuthLoopback;
class QTimer;

// LangPlayer Pro (monetization, desktop client).
//
// Settled model: the core player is free; every add-on (video sources,
// subtitles, translation, dictionary, AI, voice, speech/Whisper, games,
// themes, backup, podcast) needs Pro. One Pro page beside Add-ons; nothing
// about Pro is spread through general Settings.
//
// How trust works, in plain terms:
// - Sign-in is Google only. The app runs the usual loopback PKCE flow with
//   scope "openid email profile" (name + email only, never Drive) and sends the one-time code to the
//   account server, which exchanges it and returns a session token plus a
//   signed entitlement token. The Google client secret never leaves core
//   for Pro: the server holds its own copy for the exchange.
// - The entitlement token is "<base64url payload>.<base64url signature>",
//   Ed25519 over the payload segment, verified offline against a licence
//   public key built into the app (separate from the update-signing key
//   and from the plugin-package signing key). The payload binds the
//   account email, this computer's device id, the Pro expiry and an
//   offline deadline. Offline use is capped at 30 days from issue and
//   never runs past the Pro expiry, whichever comes first, so editing
//   the local clock cannot extend access beyond those signed dates. A
//   last-seen timestamp also stops the clock being wound back after use.
// - Add-on packages are never downloaded from public links any more.
//   Install/update asks the account server for a short-lived private
//   download (session + Pro checked server-side) and the answer carries
//   the package SHA-256 plus an Ed25519 signature over
//   "id\nversion\nsha256" from the separate plugin signing key. A
//   missing/bad signature or checksum means nothing is installed.
// - The server URL defaults to https://account.palashh.com.bd and can be
//   pointed at a sandbox/local server with LANGPLAYER_ACCOUNT_URL or the
//   pro/serverUrl setting (https anywhere, http only on localhost) —
//   in dev/sandbox builds only. Production builds
//   (-DLANGPLAYER_PRODUCTION_BUILD=ON, which every packaging script
//   passes) pin the production server, refuse sandbox checkout pages,
//   and compile out every key/server environment override; CMake also
//   refuses to configure a production build whose pinned public keys
//   are empty or a known sandbox/test key.
// - Key rotation: each purpose trusts a list of public keys (current
//   first, next/previous during overlap). The server stamps tokens and
//   package downloads with a kid (first 16 hex of SHA-256 of the public
//   key); a present kid must name a trusted key and only that key is
//   tried, an absent kid (older server) tries the whole list.
//
// Full client/server contract: docs/PRO.md.
class ProService : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Pro)
    QML_SINGLETON

    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY changed)
    // A verified entitlement exists but its time has run out (Pro expiry
    // or the 30-day offline cap). Add-ons are paused; saved words,
    // history and the free player are untouched.
    Q_PROPERTY(bool expired READ expired NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString email READ email NOTIFY changed)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QVariantMap liveStatus READ liveStatus NOTIFY changed)
    Q_PROPERTY(QString expiresText READ expiresText NOTIFY changed)
    Q_PROPERTY(QString offlineUntilText READ offlineUntilText NOTIFY changed)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    Q_PROPERTY(int devicesMax READ devicesMax NOTIFY changed)
    Q_PROPERTY(bool deviceLimitReached READ deviceLimitReached NOTIFY changed)
    // Device management/limit is Pro-only. False for Free/expired.
    Q_PROPERTY(bool deviceLimitApplies READ deviceLimitApplies NOTIFY changed)
    // Self-service removals: at most 3 in any rolling 30 days
    // (server-enforced; support can reset). Plain note for the
    // computers card, empty when nothing used yet.
    Q_PROPERTY(int deviceRemovalsUsed READ deviceRemovalsUsed NOTIFY changed)
    Q_PROPERTY(int deviceRemovalsMax READ deviceRemovalsMax NOTIFY changed)
    Q_PROPERTY(bool deviceRemovalLimitReached READ deviceRemovalLimitReached NOTIFY changed)
    Q_PROPERTY(QString deviceRemovalNote READ deviceRemovalNote NOTIFY changed)
    // First-run onboarding (#241): learning language, native
    // language, Google sign-in, then — only for a new/Free account —
    // Pro-or-Free choice and a short key guide once. An account that
    // already owns Pro and existing signed-in users go straight to
    // the main screen.
    Q_PROPERTY(bool onboardingRequired READ onboardingRequired NOTIFY changed)
    Q_PROPERTY(bool guideRequired READ guideRequired NOTIFY changed)
    Q_PROPERTY(bool languagesChosen READ languagesChosen NOTIFY changed)
    Q_PROPERTY(bool planChosen READ planChosen NOTIFY changed)
    Q_PROPERTY(bool proOwned READ proOwned NOTIFY changed)
    Q_PROPERTY(QString accountChoice READ accountChoice NOTIFY changed)
    Q_PROPERTY(QString serverUrl READ serverUrl CONSTANT)
    // Subscription state from the server's plain summary (in every
    // account answer, and the answer to cancel/resume). Known=false
    // until the server has told us (or a stored summary is loaded);
    // the Pro page hides the subscription card until then rather
    // than guessing. A code-only Pro has known=true,
    // hasSubscription=false: nothing renews, nothing to cancel.
    Q_PROPERTY(bool subscriptionKnown READ subscriptionKnown NOTIFY changed)
    Q_PROPERTY(bool hasSubscription READ hasSubscription NOTIFY changed)
    // The server says a subscription is currently paying for Pro
    // (active/trialing/past_due, including cancelled-but-not-yet-ended,
    // until the paid period ends). This is about owning Pro, not about
    // unlocking add-ons: only the verified licence token (active) does
    // that. The Pro page uses it so an active subscriber whose licence
    // has not landed/verified on this computer is never shown Free
    // pricing or invited to buy Pro again.
    Q_PROPERTY(bool subscriptionActive READ subscriptionActive NOTIFY changed)
    Q_PROPERTY(QString subscriptionPlan READ subscriptionPlan NOTIFY changed)
    Q_PROPERTY(QString monthlyPriceText READ monthlyPriceText NOTIFY changed)
    Q_PROPERTY(QString yearlyPriceText READ yearlyPriceText NOTIFY changed)
    Q_PROPERTY(QString subscriptionStatus READ subscriptionStatus NOTIFY changed)
    Q_PROPERTY(QString subscriptionNote READ subscriptionNote NOTIFY changed)
    Q_PROPERTY(QString subscriptionPeriodEndText READ subscriptionPeriodEndText NOTIFY changed)
    Q_PROPERTY(bool cancelAtPeriodEnd READ cancelAtPeriodEnd NOTIFY changed)
    Q_PROPERTY(bool canCancelSubscription READ canCancelSubscription NOTIFY changed)
    Q_PROPERTY(bool canResumeSubscription READ canResumeSubscription NOTIFY changed)
    Q_PROPERTY(bool canManageBilling READ canManageBilling NOTIFY changed)
    // The server refuses account deletion while a subscription would
    // still renew; the delete dialog says so up front instead of
    // letting the user type their email for nothing.
    Q_PROPERTY(bool subscriptionBlocksDelete READ subscriptionBlocksDelete NOTIFY changed)
    // Server account shape (PR #6): account_plan free|pro says what
    // the account owns even when this computer's entitlement is
    // paused (device limit) or has not verified; entitlement_paused
    // is that pause, plainly. duplicate_subscriptions > 1 in the
    // summary means support must fix an extra subscription.
    Q_PROPERTY(QString accountPlan READ accountPlan NOTIFY changed)
    Q_PROPERTY(bool entitlementPaused READ entitlementPaused NOTIFY changed)
    Q_PROPERTY(int duplicateSubscriptions READ duplicateSubscriptions NOTIFY changed)

public:
    static constexpr qint64 kOfflineCapSeconds = 30 * 24 * 3600;
    static constexpr int kDeviceLimit = 3;

    struct Claims {
        QString email;
        QString plan;
        QString deviceId;
        // kid of the licence key that signed this token (may be empty
        // for tokens from a server that predates kids).
        QString kid;
        qint64 issuedAt = 0;
        qint64 proUntil = 0;
        // min(signed exp, issuedAt + 30 days, proUntil): the moment
        // offline access really ends.
        qint64 offlineUntil = 0;
    };

    struct Download {
        QString url;
        QString sha256;
        QString version;
        // Catalog flags (#255) from the server manifest answer.
        bool freeAddon = false;
        bool hidden = false;
        bool autoInstall = false;
        // True only when flags_signature verified against a pinned
        // plugin key (#255). Unverified flags are forced false.
        bool flagsVerified = false;
    };

    explicit ProService(QObject *parent);
    static ProService *instance();
    static ProService *create(QQmlEngine *, QJSEngine *);

    // Live check (not just the cached QML value): every add-on run,
    // install and update asks this, so expiry pauses add-ons at once.
    bool isActive() const;
    bool active() const { return isActive(); }
    bool signedIn() const { return !m_email.isEmpty() && !m_sessionToken.isEmpty(); }
    bool expired() const;
    bool busy() const { return m_busy; }
    QString email() const { return m_email; }
    QString name() const { return m_name; }
    QString status() const { return m_live.text; }
    QVariantMap liveStatus() const;
    QString expiresText() const;
    QString offlineUntilText() const;
    QVariantList devices() const { return m_devices; }
    int devicesMax() const { return m_devicesMax; }
    bool deviceLimitReached() const { return m_deviceLimitReached; }
    bool deviceLimitApplies() const { return m_deviceLimitApplies; }
    int deviceRemovalsUsed() const { return m_deviceRemovalsUsed; }
    int deviceRemovalsMax() const { return m_deviceRemovalsMax; }
    bool deviceRemovalLimitReached() const
    {
        return m_deviceLimitApplies && m_deviceRemovalsMax > 0 && m_deviceRemovalsUsed >= m_deviceRemovalsMax;
    }
    QString deviceRemovalNote() const;
    QString serverUrl() const { return m_serverUrl; }
    bool onboardingRequired() const;
    bool guideRequired() const;
    bool languagesChosen() const { return m_languagesChosen; }
    bool planChosen() const { return m_planChosen; }
    QString accountChoice() const { return m_accountChoice; }
    bool subscriptionKnown() const { return m_subscriptionKnown; }
    bool hasSubscription() const { return m_hasSubscription; }
    bool subscriptionActive() const;
    QString subscriptionPlan() const { return m_subscriptionPlan; }
    QString monthlyPriceText() const { return m_monthlyPriceText; }
    QString yearlyPriceText() const { return m_yearlyPriceText; }
    // Server pricing parse (#236), testable: plain fallback when the
    // server sends nothing usable.
    static QString priceTextFrom(const QJsonObject &account, const QString &plan, const QString &fallback);
    QString subscriptionStatus() const { return m_subscriptionStatus; }
    QString subscriptionNote() const { return m_subscriptionNote; }
    QString subscriptionPeriodEndText() const { return m_subscriptionPeriodEndText; }
    bool cancelAtPeriodEnd() const { return m_cancelAtPeriodEnd; }
    bool canCancelSubscription() const { return m_canCancel; }
    bool canResumeSubscription() const { return m_canResume; }
    bool canManageBilling() const { return m_canManage; }
    bool subscriptionBlocksDelete() const;
    QString accountPlan() const { return m_accountPlan; }
    bool entitlementPaused() const { return m_entitlementPaused; }
    int duplicateSubscriptions() const { return m_duplicateSubscriptions; }
    QString deviceId() const { return m_deviceId; }
    static QString lockedMessage();

    Q_INVOKABLE void signInWithGoogle();
    Q_INVOKABLE void cancelSignIn();
    Q_INVOKABLE void signOut();
    // Re-check the account on the server (after checkout, code redeem,
    // or removing a computer). Offline failure keeps the signed token.
    Q_INVOKABLE void refresh();
    // Quiet entitlement re-check when Settings/Add-ons opens or the
    // app regains focus after browser checkout: only when Pro may
    // have just been paid for (live subscription/account plan, or a
    // checkout page was opened), throttled so focus/open events can
    // never loop refreshes.
    Q_INVOKABLE void refreshIfNeeded();
    // Monthly silent account check: due once a month, never per use.
    // Offline failure keeps the signed token (30-day cap) and says
    // nothing; only a real server answer can pause Pro.
    static bool monthlyCheckDue(qint64 lastCheck, qint64 now);
    // plan: "monthly" ($3/month) or "yearly" ($24/year). Opens the
    // Paddle checkout page the server returns, in the browser.
    Q_INVOKABLE void checkout(const QString &plan);
    // Admin code: one-time, 6 months, must match the signed-in email
    // (checked on the server).
    Q_INVOKABLE void redeemCode(const QString &code);
    Q_INVOKABLE void removeDevice(const QString &id);
    // Cancel at the end of the paid period (never at once, no refund
    // implied). The server asks Paddle first and only then mirrors
    // it, so a failure here means nothing was cancelled.
    Q_INVOKABLE void cancelSubscription();
    // Undo a scheduled cancellation while it is still pending.
    Q_INVOKABLE void resumeSubscription();
    // Fresh one-time Paddle billing page (payment method, invoices),
    // opened in the browser. The link is never stored.
    Q_INVOKABLE void manageBilling();
    // Save everything the server holds about the account as JSON to
    // the file the user chose. Words/history/settings live in the
    // app, so they are not in it (the file says so too).
    Q_INVOKABLE void exportAccountData(const QUrl &file);
    // Delete the account on the server. The user types their email
    // to confirm (checked again on the server); refused while a
    // subscription would still renew. Local words, history and
    // settings are untouched. On success this computer is signed
    // out and the account gate comes back.
    Q_INVOKABLE void deleteAccount(const QString &confirmEmail);
    // Onboarding: "free" or "pro", remembered across restarts so a
    // quit during sign-in/checkout resumes at the same choice.
    Q_INVOKABLE void chooseAccount(const QString &choice);
    Q_INVOKABLE void finishLanguages();
    Q_INVOKABLE void finishGuide();

    // Private signed add-on download (install and update share this).
    // Callback gets the verified download, or a plain error. Nothing is
    // downloaded here; the caller streams the package and checks the
    // SHA-256 while downloading, as before.
    void requestPluginDownload(const QString &id, const QString &kind,
                               std::function<void(const Download &, const QString &)> done);

    // Pure verification, public for tests. now/deviceId are parameters
    // so expiry, the 30-day cap and device binding can be tested
    // without waiting or touching the clock. The list forms are the
    // rotation-aware ones used by the app; a token/download kid, when
    // present, selects exactly one trusted key.
    static bool verifyEntitlementToken(const QString &token, const QList<QByteArray> &publicKeys, qint64 now,
                                       const QString &deviceId, Claims *claims, QString *error);
    static bool verifyEntitlementToken(const QString &token, const QByteArray &publicKey, qint64 now,
                                       const QString &deviceId, Claims *claims, QString *error);
    static bool verifyPackageSignature(const QString &id, const QString &version, const QString &sha256,
                                       const QString &signatureBase64Url, const QList<QByteArray> &publicKeys,
                                       const QString &kid = QString());
    static bool verifyPackageSignature(const QString &id, const QString &version, const QString &sha256,
                                       const QString &signatureBase64Url, const QByteArray &publicKey);
    // Catalog flags signature (#255): Ed25519 over
    // "flags\nid\nversion\nsha256\nfree=0|1\nhidden=0|1\nautoInstall=0|1"
    // with the plugin key. Desktop trusts free/hidden/autoInstall
    // only when this verifies; registry/manifest words alone never
    // grant anything.
    static bool verifyCatalogFlagsSignature(const QString &id, const QString &version, const QString &sha256,
                                            bool freeAddon, bool hidden, bool autoInstall,
                                            const QString &signatureBase64Url, const QList<QByteArray> &publicKeys,
                                            const QString &kid = QString());
    // Production policy is a parameter so tests can assert both modes
    // in either build; the app always passes productionBuild().
    static bool isAllowedServerUrl(const QString &url, bool production = productionBuild());
    static bool isAllowedCheckoutUrl(const QString &url, bool production = productionBuild());
    // Paddle billing-page links: https on paddle.com only (never our
    // checkout page, never a sandbox host from a production build).
    static bool isAllowedManageUrl(const QString &url, bool production = productionBuild());
    static constexpr bool productionBuild()
    {
#ifdef LANGPLAYER_PRODUCTION_BUILD
        return true;
#else
        return false;
#endif
    }
    static QString productionServerUrl() { return QStringLiteral("https://account.palashh.com.bd"); }
    // kid naming a public key, exactly as the server computes it:
    // first 16 hex chars of SHA-256 of the 32 public-key bytes.
    static QString keyId(const QByteArray &publicKey);
    static QList<QByteArray> licencePublicKeys();
    static QList<QByteArray> pluginPublicKeys();
    static QByteArray licencePublicKey();
    static QByteArray pluginPublicKey();
    // Built-in key list vs environment override: production always
    // returns the built-in list; dev/sandbox prefers a non-empty,
    // well-formed env list. Pure, for tests.
    static QList<QByteArray> resolvePublicKeys(const QString &builtInHexList, const QByteArray &envHexList,
                                               bool production);

    // Test seam (same pattern as SecretStore::setKeychainForTesting):
    // installs a token verified against the given key, or clears Pro
    // state. Never called from QML or the app.
    void setEntitlementForTesting(const QString &token, const QByteArray &publicKey);
    // Fixture state for the add-on contract tests, which assume Pro.
    void setActiveForTesting(bool active, bool expired = false);
    // Point the client at a local fake/sandbox account server in tests.
    void setServerUrlForTesting(const QString &url);
    // Trust these plugin keys for download verification in tests
    // (instead of the built-in/env list).
    void setPluginKeysForTesting(const QList<QByteArray> &keys);
    void clearForTesting();
    void setOnboardingForTesting(const QString &choice, bool guideDone, bool signedIn, bool proActive,
                                 bool languagesChosen = true);
    // Fixture subscription summary, exactly as the server sends it.
    void setSubscriptionForTesting(const QJsonObject &summary);
    // Pending 4th-computer fixture: signed in, Pro owned elsewhere,
    // no licence here, these computers listed for removal.
    void setDeviceLimitForTesting(const QVariantList &devices);
    // Next refresh() answers from this fixture instead of the
    // network: 1 = entitlement granted, 2 = device limit, 3 = still
    // no Pro. For the add-on Install flow tests.
    void setRefreshFixtureForTesting(int outcome);
    // Freeze the clock the licence/subscription expiry checks read,
    // so tests can replay saved server answers after their real
    // expiry dates pass. 0 (the default, restored by
    // clearForTesting) reads the real clock. Never called from QML
    // or the app.
    void setNowForTesting(qint64 unixSeconds);

signals:
    void changed();
    // A refresh() round finished (success, refusal or offline):
    // the Install flow re-checks Pro state on this, not on every
    // changed() flicker.
    void refreshFinished();

private:
    qint64 effectiveNow() const;
    // Pro is theirs, however it is proven here: a verified licence, a
    // live subscription, or the pending device-limit answer (which
    // only a Pro account gets). Onboarding and the no-duplicate-sale
    // guards key off this; add-ons key off the licence alone.
    bool proOwned() const
    {
        return isActive() || subscriptionActive() || m_deviceLimitReached || m_accountPlan == QStringLiteral("pro");
    }
    void setBusy(bool on);
    void startRefresh(bool automatic);
    void setStatus(const QString &text, LiveStatus::Kind kind = LiveStatus::Kind::Done);
    void loadStored();
    void storeAccount(const QJsonObject &json);
    void applyEntitlementToken(const QString &token, bool store);
    void applyDevices(const QJsonObject &json);
    // One plain subscription summary (bare, or nested in an account
    // answer under "subscription"). Persisted like the computer
    // list so the card is right before the first refresh lands.
    void applySubscription(const QJsonObject &summary);
    void clearSubscription();
    void clearEntitlement();
    // Local sign-out shared by signOut() and a successful account
    // deletion; clearChoice also forgets the Free/Pro onboarding
    // choice (a deleted account starts over).
    void clearLocalAccount(const QString &statusText, bool clearChoice);
    void fail(const QString &text, LiveStatus::Kind kind = LiveStatus::Kind::Problem);
    void exchangeGoogleCode(const QString &code);
    void request(const QString &method, const QString &path, const QJsonObject &body, bool authenticated,
                 std::function<void(int, const QJsonObject &, const QString &)> done,
                 qint64 maxResponseBytes = 256 * 1024);
    void handleAccountReply(int status, const QJsonObject &json, const QString &error, const QString &okText);
    // Shared refusal handling for the subscription/account calls:
    // offline, device-limit pending session, dead session (401
    // only) and plain server messages. True when handled; the
    // caller then only deals with a 2xx answer. Clears busy.
    bool handlePlainRefusal(int status, const QJsonObject &json, const QString &error);

    QString m_serverUrl;
    qint64 m_nowForTesting = 0;
    QList<QByteArray> m_pluginKeysForTesting;
    bool m_serverUrlForTesting = false;
    QString m_deviceId;
    QString m_email;
    QString m_name;
    QString m_sessionToken;
    LiveStatus m_live;
    // The message already there when the current request began.
    int m_serialBeforeBusy = 0;
    bool m_automaticRefresh = false;
    QVariantList m_devices;
    int m_devicesMax = kDeviceLimit;
    int m_deviceRemovalsUsed = 0;
    int m_deviceRemovalsMax = 3;
    QString m_deviceRemovalNextText;
    Claims m_claims;
    bool m_hasClaims = false;
    bool m_busy = false;
    bool m_deviceLimitReached = false;
    bool m_deviceLimitApplies = false;
    bool m_subscriptionKnown = false;
    bool m_hasSubscription = false;
    QString m_subscriptionPlan;
    QString m_monthlyPriceText = QStringLiteral("$3");
    QString m_yearlyPriceText = QStringLiteral("$24");
    QString m_subscriptionStatus;
    QString m_subscriptionNote;
    QString m_subscriptionPeriodEndText;
    qint64 m_subscriptionPeriodEnd = 0;
    bool m_cancelAtPeriodEnd = false;
    bool m_canCancel = false;
    bool m_canResume = false;
    bool m_canManage = false;
    QString m_accountChoice;
    QString m_accountPlan;
    bool m_entitlementPaused = false;
    int m_duplicateSubscriptions = 0;
    bool m_checkoutPending = false;
    qint64 m_lastRefreshIfNeeded = 0;
    qint64 m_lastAccountCheck = 0;
    int m_refreshFixtureOutcome = 0;
    bool m_guideDone = false;
    bool m_onboardingStarted = false;
    bool m_languagesChosen = false;
    bool m_planChosen = false;
    mutable qint64 m_lastSeen = 0;
    bool m_wasActive = false;

    OAuthLoopback *m_googleServer = nullptr;
    QString m_verifier;
    QString m_redirect;
    QString m_state;
    QTimer *m_expiryTimer = nullptr;
};
