#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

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

} // namespace GoogleApi

// One Google account for Translation Free channels and Drive backups.
// Scopes requested together so the user signs in once:
//   openid, email, https://www.googleapis.com/auth/drive.appdata
//
// The OAuth client is LangPlayer's own Desktop client. Its ID is built into googleauth.cpp;
// its secret is compiled in from a build-time value (LANGPLAYER_GOOGLE_CLIENT_SECRET).
// Neither is a setting, and neither is written to the settings file.
class GoogleAuth : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY signedInChanged)
    Q_PROPERTY(QString email READ email NOTIFY emailChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)

public:
    explicit GoogleAuth(QObject *parent = nullptr);

    static GoogleAuth *instance();
    static GoogleAuth *create(QQmlEngine *, QJSEngine *);

    bool signedIn() const;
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
