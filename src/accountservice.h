#pragma once
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>
class QJSEngine;
class QNetworkAccessManager;
class QQmlEngine;
// LangPlayer account: sign in, premium status, coupon redeem.
// Premium is cached with a signed entitlement token so it keeps working
// offline for the server's grace period (30 days).
class AccountService : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(AccountService)
    QML_SINGLETON
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY changed)
    Q_PROPERTY(bool premium READ premium NOTIFY changed)
    Q_PROPERTY(QString email READ email NOTIFY changed)
    Q_PROPERTY(QString premiumUntil READ premiumUntil NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
public:
    explicit AccountService(QObject *parent = nullptr);
    static AccountService *create(QQmlEngine *, QJSEngine *);
    bool busy() const { return m_busy; }
    bool signedIn() const { return !m_token.isEmpty(); }
    bool premium() const;
    QString email() const { return m_email; }
    QString premiumUntil() const { return m_premiumUntil; }
    QString status() const { return m_status; }
    void applyServerResponse(const QJsonObject &o);
    QString token() const { return m_token; }
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void redeem(const QString &code);
    Q_INVOKABLE void checkout(const QString &plan);
    static bool entitlementValid(const QString &token, qint64 nowSecs);
signals:
    void changed();

private:
    void post(const QString &path, const QJsonObject &body, bool auth);
    void apply(const QJsonObject &o);
    void save();
    void load();
    QNetworkAccessManager *m_nam = nullptr;
    bool m_busy = false;
    QString m_token, m_email, m_premiumUntil, m_status, m_entitlement;
    qint64 m_premiumUntilSecs = 0;
};
