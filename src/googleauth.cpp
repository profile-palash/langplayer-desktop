#include "googleauth.h"

#include "accountservice.h"
#include "appsettings.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QQmlEngine>
#include <QRandomGenerator>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>

namespace GoogleApi {

QString errorMessage(int httpStatus, const QByteArray &body, const QString &fallback)
{
    const QJsonObject root = QJsonDocument::fromJson(body).object();
    QString message;
    QString reason;
    const QJsonValue error = root.value(QStringLiteral("error"));
    if (error.isObject()) {
        // Drive API: {"error": {"code": 401, "message": "...", "errors": [{"reason": "authError"}]}}
        const QJsonObject obj = error.toObject();
        message = obj.value(QStringLiteral("message")).toString();
        const QJsonArray errors = obj.value(QStringLiteral("errors")).toArray();
        if (!errors.isEmpty())
            reason = errors.first().toObject().value(QStringLiteral("reason")).toString();
        if (reason.isEmpty())
            reason = obj.value(QStringLiteral("status")).toString();
    } else if (error.isString()) {
        // OAuth token endpoint: {"error": "invalid_grant", "error_description": "..."}
        reason = error.toString();
        message = root.value(QStringLiteral("error_description")).toString();
    }
    if (message.isEmpty())
        message = fallback;
    QString detail;
    if (httpStatus > 0)
        detail = QStringLiteral("HTTP %1").arg(httpStatus);
    if (!reason.isEmpty())
        detail += (detail.isEmpty() ? QString() : QStringLiteral(", ")) + reason;
    if (detail.isEmpty())
        return message;
    return QStringLiteral("Google request failed (%1): %2").arg(detail, message);
}

bool isInvalidGrant(const QByteArray &body)
{
    return QJsonDocument::fromJson(body).object().value(QStringLiteral("error")).toString() ==
           QStringLiteral("invalid_grant");
}

bool parseClientJson(const QByteArray &json, QString *clientId, QString *clientSecret, QString *error)
{
    const auto failWith = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return failWith(QStringLiteral("That file is not a Google OAuth client JSON file."));
    const QJsonObject root = doc.object();
    if (root.contains(QStringLiteral("web")) && !root.contains(QStringLiteral("installed")))
        return failWith(
            QStringLiteral("That is a Web application client. Create a Desktop app client in Google Cloud Console "
                           "and download its JSON instead."));
    const QJsonObject installed = root.value(QStringLiteral("installed")).toObject();
    const QString id = installed.value(QStringLiteral("client_id")).toString().trimmed();
    const QString secret = installed.value(QStringLiteral("client_secret")).toString().trimmed();
    if (id.isEmpty() || secret.isEmpty())
        return failWith(QStringLiteral("That JSON has no client_id/client_secret. Download the Desktop app client JSON "
                                       "(client_secret_*.json) from Google Cloud Console."));
    if (!id.endsWith(QStringLiteral(".apps.googleusercontent.com")) || id.contains(QLatin1Char(' ')) ||
        secret.contains(QLatin1Char(' ')))
        return failWith(QStringLiteral("That does not look like a Google Desktop app client ID and secret."));
    if (clientId)
        *clientId = id;
    if (clientSecret)
        *clientSecret = secret;
    if (error)
        error->clear();
    return true;
}

} // namespace GoogleApi

namespace {
GoogleAuth *g_instance = nullptr;
QNetworkAccessManager *nam()
{
    static QNetworkAccessManager manager;
    return &manager;
}

QString base64Url(const QByteArray &bytes)
{
    return QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QString randomToken(int bytes)
{
    QByteArray raw(bytes, '\0');
    for (int i = 0; i < bytes; ++i)
        raw[i] = char(QRandomGenerator::system()->generate() & 0xFF);
    return base64Url(raw);
}

QString codeChallenge(const QString &verifier)
{
    return base64Url(QCryptographicHash::hash(verifier.toUtf8(), QCryptographicHash::Sha256));
}

void replyHtml(QTcpSocket *socket, const QString &body)
{
    const QByteArray html = body.toUtf8();
    const QByteArray head =
        QByteArrayLiteral("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: "
                          "close\r\nContent-Length: ") +
        QByteArray::number(html.size()) + QByteArrayLiteral("\r\n\r\n");
    socket->write(head);
    socket->write(html);
    socket->disconnectFromHost();
}
} // namespace

GoogleAuth::GoogleAuth(QObject *parent)
    : QObject(parent)
{
    reload();
}

GoogleAuth *GoogleAuth::instance()
{
    if (!g_instance)
        g_instance = new GoogleAuth(QCoreApplication::instance());
    return g_instance;
}

GoogleAuth *GoogleAuth::create(QQmlEngine *, QJSEngine *)
{
    GoogleAuth *auth = instance();
    QQmlEngine::setObjectOwnership(auth, QQmlEngine::CppOwnership);
    return auth;
}

bool GoogleAuth::usingOwnClient() const
{
    AppSettings *settings = AppSettings::instance();
    return !settings->googleOwnClientId().trimmed().isEmpty() && !settings->googleOwnClientSecret().trimmed().isEmpty();
}

QString GoogleAuth::ownClientId() const
{
    return AppSettings::instance()->googleOwnClientId();
}

bool GoogleAuth::configured() const
{
    // Official client: secret is on the server. Own client: user supplied both.
    return usingOwnClient() ? (!clientId().isEmpty() && !clientSecret().isEmpty()) : !clientId().isEmpty();
}

bool GoogleAuth::setOwnClient(const QString &clientId, const QString &clientSecret)
{
    const QString id = clientId.trimmed();
    const QString secret = clientSecret.trimmed();
    if (id.isEmpty() || secret.isEmpty() || !id.endsWith(QStringLiteral(".apps.googleusercontent.com")) ||
        id.contains(QLatin1Char(' ')) || secret.contains(QLatin1Char(' '))) {
        setError(tr("Enter a Google Desktop app client ID (ending in "
                    ".apps.googleusercontent.com) and its client secret."));
        return false;
    }
    AppSettings *settings = AppSettings::instance();
    if (settings->googleOwnClientId() == id && settings->googleOwnClientSecret() == secret)
        return true;
    // Refresh tokens and Drive appDataFolder backups belong to the client that
    // created them, so changing client ends the current sign-in.
    if (signedIn())
        signOut();
    settings->setGoogleOwnClientId(id);
    settings->setGoogleOwnClientSecret(secret);
    invalidateAccessToken();
    setError({});
    emit configuredChanged();
    return true;
}

bool GoogleAuth::importOwnClientJson(const QUrl &fileUrl)
{
    const QString path = fileUrl.toLocalFile();
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        setError(tr("Could not read that file."));
        return false;
    }
    QString id;
    QString secret;
    QString parseError;
    if (!GoogleApi::parseClientJson(file.readAll(), &id, &secret, &parseError)) {
        setError(parseError);
        return false;
    }
    return setOwnClient(id, secret);
}

void GoogleAuth::clearOwnClient()
{
    AppSettings *settings = AppSettings::instance();
    if (settings->googleOwnClientId().isEmpty() && settings->googleOwnClientSecret().isEmpty())
        return;
    if (usingOwnClient() && signedIn())
        signOut();
    settings->setGoogleOwnClientId({});
    settings->setGoogleOwnClientSecret({});
    invalidateAccessToken();
    setError({});
    emit configuredChanged();
}

bool GoogleAuth::signedIn() const
{
    return !m_email.isEmpty() && !AppSettings::instance()->googleRefreshToken().isEmpty();
}

QString GoogleAuth::clientId() const
{
    // Bring-your-own credentials win over the compiled-in client, so no-secret
    // builds (no compiled secret) and anyone who prefers their own Google Cloud
    // project can still use Drive backups.
    if (usingOwnClient())
        return AppSettings::instance()->googleOwnClientId().trimmed();
    // LangPlayer's published Google Cloud "Desktop app" OAuth client. A client ID is public.
    return QStringLiteral("98984485296-tg9kkbk2jbsmg983e0p46nnl0ob52bbu.apps.googleusercontent.com");
}

QString GoogleAuth::clientSecret() const
{
    // Official secret lives only on the LangPlayer server (env var), never here.
    return usingOwnClient() ? AppSettings::instance()->googleOwnClientSecret().trimmed() : QString();
}
static QString serverUrl()
{
    const QString env = qEnvironmentVariable("LANGPLAYER_SERVER_URL");
    return env.isEmpty() ? QStringLiteral("https://account.palashh.com.bd") : env;
}

void GoogleAuth::reload()
{
    const QString email = AppSettings::instance()->googleEmail();
    const bool was = signedIn();
    m_accessToken.clear();
    m_accessExpiryMs = 0;
    if (m_email != email) {
        m_email = email;
        emit emailChanged();
    }
    if (was != signedIn())
        emit signedInChanged();
}

void GoogleAuth::setError(const QString &text)
{
    if (m_error == text)
        return;
    m_error = text;
    emit errorChanged();
}

void GoogleAuth::setBusy(bool on)
{
    if (m_busy == on)
        return;
    m_busy = on;
    emit busyChanged();
}

void GoogleAuth::setEmail(const QString &email)
{
    AppSettings::instance()->setGoogleEmail(email);
    if (m_email == email)
        return;
    m_email = email;
    emit emailChanged();
    emit signedInChanged();
}

void GoogleAuth::fail(const QString &text)
{
    setBusy(false);
    setError(text);
    if (m_server) {
        m_server->close();
        m_server->deleteLater();
        m_server = nullptr;
    }
    emit signInFinished(false);
}

void GoogleAuth::cancel()
{
    if (!m_busy && !m_server)
        return;
    fail(tr("Sign-in cancelled."));
}

void GoogleAuth::signOut()
{
    // Drop the cached email immediately so the next MyMemory call omits `de`.
    m_accessToken.clear();
    m_accessExpiryMs = 0;
    AppSettings::instance()->setGoogleRefreshToken({});
    AppSettings::instance()->setGoogleEmail({});
    m_email.clear();
    setError({});
    emit emailChanged();
    emit signedInChanged();
}

void GoogleAuth::signIn()
{
    if (m_busy)
        return;
    if (!configured()) {
        // Builds without a compiled-in client secret (e.g. self-compiled) cannot complete
        // Google's token exchange; say so instead of failing at Google with a
        // cryptic invalid_request. Export/Import still moves words between computers.
        fail(tr("Google Drive backup is not available in this build. "
                "Use Export to file and Import from file to move your words."));
        return;
    }
    setError({});
    setBusy(true);
    m_verifier = randomToken(32);
    m_state = randomToken(16);
    if (m_server) {
        m_server->close();
        m_server->deleteLater();
    }
    m_server = new QTcpServer(this);
    if (!m_server->listen(QHostAddress::LocalHost, 0)) {
        fail(tr("Couldn't open a local port for Google sign-in."));
        return;
    }
    connect(m_server, &QTcpServer::newConnection, this, &GoogleAuth::onRedirect);
    m_redirect = QStringLiteral("http://127.0.0.1:%1").arg(m_server->serverPort());

    QUrl url(QStringLiteral("https://accounts.google.com/o/oauth2/v2/auth"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("client_id"), clientId());
    query.addQueryItem(QStringLiteral("redirect_uri"), m_redirect);
    query.addQueryItem(QStringLiteral("response_type"), QStringLiteral("code"));
    // openid + email for the verified address, Drive appDataFolder for private backups.
    query.addQueryItem(QStringLiteral("scope"),
                       QStringLiteral("openid email https://www.googleapis.com/auth/drive.appdata"));
    query.addQueryItem(QStringLiteral("code_challenge"), codeChallenge(m_verifier));
    query.addQueryItem(QStringLiteral("code_challenge_method"), QStringLiteral("S256"));
    query.addQueryItem(QStringLiteral("access_type"), QStringLiteral("offline"));
    query.addQueryItem(QStringLiteral("prompt"), QStringLiteral("consent"));
    query.addQueryItem(QStringLiteral("state"), m_state);
    url.setQuery(query);
    if (!QDesktopServices::openUrl(url))
        fail(tr("Couldn't open a browser for Google sign-in."));
}

void GoogleAuth::onRedirect()
{
    QTcpSocket *socket = m_server ? m_server->nextPendingConnection() : nullptr;
    if (!socket)
        return;
    connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
        const QByteArray raw = socket->readAll();
        const int lineEnd = raw.indexOf("\r\n");
        const QByteArray request = lineEnd > 0 ? raw.left(lineEnd) : raw;
        const QList<QByteArray> parts = request.split(' ');
        QUrl url(QStringLiteral("http://127.0.0.1"));
        if (parts.size() >= 2)
            url = QUrl(QStringLiteral("http://127.0.0.1") + QString::fromLatin1(parts.at(1)));
        const QUrlQuery query(url);
        if (query.queryItemValue(QStringLiteral("state")) != m_state) {
            replyHtml(socket, QStringLiteral("<p>Sign-in could not be confirmed. You can close this window.</p>"));
            fail(tr("Google sign-in was rejected (state mismatch)."));
            return;
        }
        const QString error = query.queryItemValue(QStringLiteral("error"));
        if (!error.isEmpty()) {
            replyHtml(socket, QStringLiteral("<p>Sign-in was cancelled. You can close this window.</p>"));
            fail(tr("Google sign-in was cancelled."));
            return;
        }
        const QString code = query.queryItemValue(QStringLiteral("code"));
        replyHtml(socket, QStringLiteral("<p>LangPlayer is signed in. You can close this window.</p>"));
        if (m_server) {
            m_server->close();
            m_server->deleteLater();
            m_server = nullptr;
        }
        exchangeCode(code);
    });
}

void GoogleAuth::exchangeCode(const QString &code)
{
    if (!usingOwnClient()) {
        QNetworkRequest req{QUrl(serverUrl() + QStringLiteral("/api/google/exchange"))};
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setTransferTimeout(30000);
        const QJsonObject body{{"code", code}, {"redirect_uri", m_redirect}, {"code_verifier", m_verifier}};
        QNetworkReply *reply = nam()->post(req, QJsonDocument(body).toJson());
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            reply->deleteLater();
            const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
            if (reply->error() != QNetworkReply::NoError) {
                fail(obj.value(QStringLiteral("error")).toString(tr("Google sign-in failed.")));
                return;
            }
            AccountService account;
            account.applyServerResponse(obj);
            m_accessToken = obj.value(QStringLiteral("google_access_token")).toString();
            const int expiresIn = obj.value(QStringLiteral("google_expires_in")).toInt();
            m_accessExpiryMs = QDateTime::currentMSecsSinceEpoch() + qMax(30, expiresIn - 60) * 1000;
            setEmail(obj.value(QStringLiteral("email")).toString());
            setBusy(false);
            setError({});
            emit signInFinished(true);
        });
        return;
    }
    QUrlQuery form;
    form.addQueryItem(QStringLiteral("code"), code);
    form.addQueryItem(QStringLiteral("client_id"), clientId());
    form.addQueryItem(QStringLiteral("redirect_uri"), m_redirect);
    form.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("authorization_code"));
    form.addQueryItem(QStringLiteral("code_verifier"), m_verifier);
    form.addQueryItem(QStringLiteral("client_secret"), clientSecret());
    QNetworkRequest req{QUrl(QStringLiteral("https://oauth2.googleapis.com/token"))};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    req.setTransferTimeout(30000);
    QNetworkReply *reply = nam()->post(req, form.query(QUrl::FullyEncoded).toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QByteArray body = reply->readAll();
        const QJsonObject obj = QJsonDocument::fromJson(body).object();
        if (reply->error() != QNetworkReply::NoError) {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            fail(GoogleApi::errorMessage(status, body, reply->errorString()));
            return;
        }
        const QString access = obj.value(QStringLiteral("access_token")).toString();
        const QString refresh = obj.value(QStringLiteral("refresh_token")).toString();
        if (access.isEmpty()) {
            fail(tr("Google did not return an access token."));
            return;
        }
        if (!refresh.isEmpty())
            AppSettings::instance()->setGoogleRefreshToken(refresh);
        else if (AppSettings::instance()->googleRefreshToken().isEmpty()) {
            // Without a refresh token the sign-in would look successful but every backup
            // call would quietly do nothing, so fail loudly instead.
            fail(tr("Google did not return a refresh token, so backups cannot stay signed in. "
                    "Please sign in again."));
            return;
        }
        fetchEmail(access, AppSettings::instance()->googleRefreshToken(),
                   obj.value(QStringLiteral("expires_in")).toInt());
    });
}

void GoogleAuth::fetchEmail(const QString &accessToken, const QString &refreshToken, int expiresIn)
{
    Q_UNUSED(refreshToken);
    QNetworkRequest req{QUrl(QStringLiteral("https://openidconnect.googleapis.com/v1/userinfo"))};
    req.setRawHeader("Authorization", "Bearer " + accessToken.toUtf8());
    req.setTransferTimeout(30000);
    QNetworkReply *reply = nam()->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, accessToken, expiresIn] {
        reply->deleteLater();
        const QByteArray body = reply->readAll();
        const QJsonObject obj = QJsonDocument::fromJson(body).object();
        if (reply->error() != QNetworkReply::NoError) {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            fail(GoogleApi::errorMessage(status, body, reply->errorString()));
            return;
        }
        if (obj.contains(QStringLiteral("email_verified")) && !obj.value(QStringLiteral("email_verified")).toBool()) {
            fail(tr("Google did not verify this email address."));
            return;
        }
        const QString email = obj.value(QStringLiteral("email")).toString();
        if (email.isEmpty()) {
            fail(tr("Google did not return an email address."));
            return;
        }
        m_accessToken = accessToken;
        m_accessExpiryMs = QDateTime::currentMSecsSinceEpoch() + qMax(30, expiresIn - 60) * 1000;
        setEmail(email);
        setBusy(false);
        setError({});
        emit signInFinished(true);
    });
}

void GoogleAuth::invalidateAccessToken()
{
    m_accessToken.clear();
    m_accessExpiryMs = 0;
}

void GoogleAuth::withAccessToken(const std::function<void(const QString &, const QString &)> &callback,
                                 bool forceRefresh)
{
    if (!configured()) {
        callback({}, tr("Google Drive backup is not available in this build."));
        return;
    }
    if (!signedIn()) {
        callback({}, tr("Sign in with Google first."));
        return;
    }
    if (forceRefresh)
        invalidateAccessToken();
    if (!m_accessToken.isEmpty() && QDateTime::currentMSecsSinceEpoch() < m_accessExpiryMs) {
        callback(m_accessToken, {});
        return;
    }
    refreshAccessToken(callback);
}

void GoogleAuth::refreshAccessToken(const std::function<void(const QString &, const QString &)> &callback)
{
    if (!usingOwnClient()) {
        QSettings settings;
        settings.beginGroup(QStringLiteral("account"));
        const QString accountToken = settings.value(QStringLiteral("token")).toString();
        if (accountToken.isEmpty()) {
            callback({}, tr("Sign in with Google again."));
            return;
        }
        QNetworkRequest req{QUrl(serverUrl() + QStringLiteral("/api/google/access-token"))};
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setRawHeader("Authorization", "Bearer " + accountToken.toUtf8());
        req.setTransferTimeout(30000);
        QNetworkReply *reply = nam()->post(req, QByteArray("{}"));
        connect(reply, &QNetworkReply::finished, this, [this, reply, callback] {
            reply->deleteLater();
            const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
            if (reply->error() != QNetworkReply::NoError) {
                callback({}, obj.value(QStringLiteral("error")).toString(tr("Sign in with Google again.")));
                return;
            }
            m_accessToken = obj.value(QStringLiteral("google_access_token")).toString();
            const int expiresIn = obj.value(QStringLiteral("google_expires_in")).toInt();
            m_accessExpiryMs = QDateTime::currentMSecsSinceEpoch() + qMax(30, expiresIn - 60) * 1000;
            callback(m_accessToken, {});
        });
        return;
    }
    const QString refresh = AppSettings::instance()->googleRefreshToken();
    if (refresh.isEmpty() || clientId().isEmpty()) {
        callback({}, tr("Sign in with Google again."));
        return;
    }
    QUrlQuery form;
    form.addQueryItem(QStringLiteral("client_id"), clientId());
    form.addQueryItem(QStringLiteral("refresh_token"), refresh);
    form.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("refresh_token"));
    form.addQueryItem(QStringLiteral("client_secret"), clientSecret());
    QNetworkRequest req{QUrl(QStringLiteral("https://oauth2.googleapis.com/token"))};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    req.setTransferTimeout(30000);
    QNetworkReply *reply = nam()->post(req, form.query(QUrl::FullyEncoded).toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply, callback] {
        reply->deleteLater();
        const QByteArray body = reply->readAll();
        const QJsonObject obj = QJsonDocument::fromJson(body).object();
        if (reply->error() != QNetworkReply::NoError) {
            if (GoogleApi::isInvalidGrant(body)) {
                // The stored refresh token is dead (revoked or expired). Clear the stored
                // sign-in so the UI honestly shows "Not signed in" and asks for a fresh
                // sign-in, instead of every backup call failing silently. Other settings
                // are untouched.
                invalidateAccessToken();
                AppSettings::instance()->setGoogleRefreshToken({});
                AppSettings::instance()->setGoogleEmail({});
                m_email.clear();
                emit emailChanged();
                emit signedInChanged();
                callback({}, tr("Google sign-in has expired. Sign in with Google again."));
                return;
            }
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            callback({}, GoogleApi::errorMessage(status, body, reply->errorString()));
            return;
        }
        m_accessToken = obj.value(QStringLiteral("access_token")).toString();
        const int expiresIn = obj.value(QStringLiteral("expires_in")).toInt();
        m_accessExpiryMs = QDateTime::currentMSecsSinceEpoch() + qMax(30, expiresIn - 60) * 1000;
        if (m_accessToken.isEmpty()) {
            callback({}, tr("Google did not refresh the sign-in."));
            return;
        }
        callback(m_accessToken, {});
    });
}
