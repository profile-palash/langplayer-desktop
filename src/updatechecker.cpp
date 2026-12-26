#include "updatechecker.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QQmlEngine>
#include <QUrl>
#include <QVersionNumber>

namespace {
// The website mirror of the latest release; same file the download page uses.
const QUrl kLatestReleaseUrl(QStringLiteral("https://langplayer.palashh.com.bd/assets/data/latest-release.json"));
} // namespace

UpdateChecker::UpdateChecker(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{}

UpdateChecker *UpdateChecker::instance()
{
    static UpdateChecker *checker = new UpdateChecker(QCoreApplication::instance());
    return checker;
}

UpdateChecker *UpdateChecker::create(QQmlEngine *, QJSEngine *)
{
    UpdateChecker *checker = instance();
    QQmlEngine::setObjectOwnership(checker, QQmlEngine::CppOwnership);
    return checker;
}

QString UpdateChecker::downloadUrl() const
{
    return QStringLiteral("https://langplayer.palashh.com.bd/");
}

bool UpdateChecker::isNewer(const QString &latest, const QString &current)
{
    const QVersionNumber latestVersion = QVersionNumber::fromString(latest.trimmed().remove(u'v'));
    const QVersionNumber currentVersion = QVersionNumber::fromString(current.trimmed().remove(u'v'));
    if (latestVersion.isNull() || currentVersion.isNull())
        return false;
    return latestVersion > currentVersion;
}

void UpdateChecker::setStatus(const QString &status)
{
    m_status = status;
    emit changed();
}

void UpdateChecker::check()
{
    if (m_checking)
        return;
    m_checking = true;
    setStatus(tr("Checking for updates…"));

    QNetworkRequest request(kLatestReleaseUrl);
    request.setTransferTimeout(15000);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("LangPlayer/%1").arg(QCoreApplication::applicationVersion()));
    QNetworkReply *reply = m_nam->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        m_checking = false;
        if (reply->error() != QNetworkReply::NoError) {
            setStatus(tr("Could not check for updates. Please check your internet connection."));
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        const QString tag = root.value(QStringLiteral("tag")).toString();
        if (tag.isEmpty()) {
            setStatus(tr("Could not check for updates. Please try again later."));
            return;
        }
        m_latestVersion = tag.startsWith(u'v') ? tag.mid(1) : tag;
        m_updateAvailable = isNewer(tag, QCoreApplication::applicationVersion());
        if (m_updateAvailable)
            setStatus(tr("LangPlayer %1 is available.").arg(m_latestVersion));
        else
            setStatus(tr("You are using the latest version."));
    });
}
