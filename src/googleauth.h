#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <functional>

class QJSEngine;
class QQmlEngine;
class QTcpServer;

// One Google account for Translation Free channels and Drive backups.
// Scopes requested together so the user signs in once:
//   openid, email, https://www.googleapis.com/auth/drive.appdata
//
// The OAuth client id and secret are never compiled in. They come from
// LANGPLAYER_GOOGLE_CLIENT_ID / LANGPLAYER_GOOGLE_CLIENT_SECRET, or from
// Settings → Google account (a Desktop client created in Google Cloud).
class GoogleAuth : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY signedInChanged)
    Q_PROPERTY(QString email READ email NOTIFY emailChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString clientId READ clientId NOTIFY clientChanged)
    Q_PROPERTY(bool hasClientSecret READ hasClientSecret NOTIFY clientChanged)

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
    bool hasClientSecret() const { return !clientSecret().isEmpty(); }

    Q_INVOKABLE void signIn();
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void cancel();
    // Re-read tokens after a backup restore.
    void reload();

    // Refreshes the access token when it is missing or close to expiry.
    void withAccessToken(const std::function<void(const QString &token, const QString &error)> &callback);

signals:
    void signedInChanged();
    void emailChanged();
    void busyChanged();
    void errorChanged();
    void clientChanged();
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
