#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>
#include <QUrl>

#include <functional>

class QJSEngine;
class QQmlEngine;
class QTcpServer;

namespace GoogleApi {

// Turns a Google API / OAuth error response into a message worth showing the user:
// "Google request failed (HTTP 401, authError): Invalid Credentials". Falls back to the
// network error text when the body carries no usable detail. Never includes tokens.
QString errorMessage(int httpStatus, const QByteArray &body, const QString &fallback);
// True when an OAuth token response says the refresh token is dead (revoked/expired).
bool isInvalidGrant(const QByteArray &body);
// Parses a Google Cloud Console OAuth client JSON download
// (client_secret_*.json, "installed" / Desktop app type). On success fills
// clientId/clientSecret and returns true; on failure sets error to a message
// worth showing. Never logs the secret.
bool parseClientJson(const QByteArray &json, QString *clientId, QString *clientSecret, QString *error);

} // namespace GoogleApi

// Core Google OAuth/token service for the Google backup add-on (#134).
// Scopes requested together so the user signs in once:
//   openid, email, https://www.googleapis.com/auth/drive.appdata
//
// Palash's decision: the client secret stays compiled into the core binary
// from the Actions secret, so the backup plugin can use sign-in without
// ever receiving the secret. Core does sign-in, code exchange and refresh,
// keeps the refresh token in core storage, and hands the plugin only a
// short-lived access token. The secret is never in a plugin repo/package,
// add-on settings, logs, screenshots or backup archives.
class GoogleAuth : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY signedInChanged)
    // True when sign-in can work: a compiled-in client secret, or the user's
    // own OAuth client (bring-your-own, for no-secret builds).
    Q_PROPERTY(bool configured READ configured NOTIFY configuredChanged)
    Q_PROPERTY(bool usingOwnClient READ usingOwnClient NOTIFY configuredChanged)
    Q_PROPERTY(QString ownClientId READ ownClientId NOTIFY configuredChanged)
    Q_PROPERTY(QString email READ email NOTIFY emailChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)

public:
    // No default parent: QML must use create() below, so QML and C++ share one instance.
    explicit GoogleAuth(QObject *parent);

    static GoogleAuth *instance();
    static GoogleAuth *create(QQmlEngine *, QJSEngine *);

    bool signedIn() const;
    bool configured() const;
    bool usingOwnClient() const;
    QString ownClientId() const;
    // Save/remove the user's own OAuth client. Changing the effective client
    // signs the current account out: refresh tokens and Drive backups are
    // tied to the client that created them. Returns false + sets error on
    // invalid input.
    Q_INVOKABLE bool setOwnClient(const QString &clientId, const QString &clientSecret);
    Q_INVOKABLE bool importOwnClientJson(const QUrl &fileUrl);
    Q_INVOKABLE void clearOwnClient();
    QString email() const { return m_email; }
    bool busy() const { return m_busy; }
    QString error() const { return m_error; }
    QString clientId() const;
    QString clientSecret() const;

    Q_INVOKABLE void signIn();
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void cancel();
    // Re-read tokens after a backup restore.
    void reload();

    // Refreshes the access token when it is missing or close to expiry. With forceRefresh the
    // cached token is dropped first (used to recover from a Drive 401).
    void withAccessToken(const std::function<void(const QString &token, const QString &error)> &callback,
                         bool forceRefresh = false);
    // Drops the cached access token so the next withAccessToken() refreshes it.
    void invalidateAccessToken();

signals:
    void signedInChanged();
    void emailChanged();
    void busyChanged();
    void errorChanged();
    void signInFinished(bool ok);
    void configuredChanged();

private:
    void setError(const QString &text);
    void setBusy(bool on);
    void setEmail(const QString &email);
    void fail(const QString &text);
    void onRedirect();
    void exchangeCode(const QString &code);
    void fetchEmail(const QString &accessToken, const QString &refreshToken, int expiresIn);
    void refreshAccessToken(const std::function<void(const QString &token, const QString &error)> &callback);

    QTcpServer *m_server = nullptr;
    QString m_email;
    QString m_accessToken;
    QString m_verifier;
    QString m_redirect;
    QString m_state;
    QString m_error;
    qint64 m_accessExpiryMs = 0;
    bool m_busy = false;
};
