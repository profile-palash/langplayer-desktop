#include "accountservice.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QUrl>

static QString serverUrl()
{
    const QString env = qEnvironmentVariable("LANGPLAYER_SERVER_URL");
    return env.isEmpty() ? QStringLiteral("https://account.palashh.com.bd") : env;
}
AccountService::AccountService(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{
    load();
}
AccountService *AccountService::create(QQmlEngine *, QJSEngine *)
{
    return new AccountService;
}

bool AccountService::entitlementValid(const QString &token, qint64 nowSecs)
{
    const auto parts = token.split('.');
    if (parts.size() != 2)
        return false;
    const auto doc = QJsonDocument::fromJson(
        QByteArray::fromBase64(parts[0].toUtf8(), QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    return doc.object().value("exp").toVariant().toLongLong() > nowSecs;
}
bool AccountService::premium() const
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    return m_premiumUntilSecs > now && entitlementValid(m_entitlement, now);
}
void AccountService::load()
{
    QSettings s;
    s.beginGroup("account");
    m_token = s.value("token").toString();
    m_email = s.value("email").toString();
    m_premiumUntil = s.value("premiumUntil").toString();
    m_premiumUntilSecs = s.value("premiumUntilSecs").toLongLong();
    m_entitlement = s.value("entitlement").toString();
}
void AccountService::save()
{
    QSettings s;
    s.beginGroup("account");
    s.setValue("token", m_token);
    s.setValue("email", m_email);
    s.setValue("premiumUntil", m_premiumUntil);
    s.setValue("premiumUntilSecs", m_premiumUntilSecs);
    s.setValue("entitlement", m_entitlement);
    s.sync();
}
void AccountService::apply(const QJsonObject &o)
{
    if (o.contains("token"))
        m_token = o.value("token").toString();
    m_email = o.value("email").toString(m_email);
    m_premiumUntil = o.value("premium_until").toString();
    m_premiumUntilSecs = QDateTime::fromString(m_premiumUntil, Qt::ISODate).toSecsSinceEpoch();
    m_entitlement = o.value("entitlement_token").toString(m_entitlement);
    m_status = premium() ? tr("Premium until %1").arg(m_premiumUntil.left(10)) : tr("Free account");
    save();
    emit changed();
}
void AccountService::post(const QString &path, const QJsonObject &body, bool auth)
{
    if (m_busy)
        return;
    m_busy = true;
    m_status = tr("Please wait…");
    emit changed();
    QNetworkRequest req(QUrl(serverUrl() + path));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (auth)
        req.setRawHeader("Authorization", "Bearer " + m_token.toUtf8());
    auto *reply =
        body.isEmpty() && path == "/api/me" ? m_nam->get(req) : m_nam->post(req, QJsonDocument(body).toJson());
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        m_busy = false;
        const auto doc = QJsonDocument::fromJson(reply->readAll());
        if (reply->error() == QNetworkReply::NoError)
            apply(doc.object());
        else {
            const QString err = doc.object().value("error").toString();
            m_status = err.isEmpty()
                           ? tr("Could not reach the LangPlayer server. Premium still works offline for a while.")
                           : err;
            emit changed();
        }
        reply->deleteLater();
    });
}
void AccountService::applyServerResponse(const QJsonObject &o)
{
    apply(o);
}
void AccountService::refresh()
{
    if (signedIn())
        post("/api/me", {}, true);
}
void AccountService::checkout(const QString &plan)
{
    // Server creates the Paddle checkout; payment happens in the browser.
    QNetworkRequest req(QUrl(serverUrl() + "/api/checkout"));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Authorization", "Bearer " + m_token.toUtf8());
    auto *reply = m_nam->post(req, QJsonDocument({{"plan", plan}}).toJson());
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        const auto doc = QJsonDocument::fromJson(reply->readAll());
        const QString url = doc.object().value("checkout_url").toString();
        if (!url.isEmpty()) {
            QDesktopServices::openUrl(QUrl(url));
            m_status = tr("Finish payment in your browser, then press Refresh.");
        } else {
            m_status = doc.object().value("error").toString(tr("Payments are not live yet."));
        }
        emit changed();
        reply->deleteLater();
    });
}
void AccountService::redeem(const QString &code)
{
    post("/api/redeem", {{"code", code.trimmed().toUpper()}}, true);
}
void AccountService::signOut()
{
    m_token.clear();
    m_email.clear();
    m_premiumUntil.clear();
    m_premiumUntilSecs = 0;
    m_entitlement.clear();
    m_status.clear();
    save();
    emit changed();
}
