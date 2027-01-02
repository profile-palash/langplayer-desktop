#include "updatechecker.h"

#include "network.h"
#include "updatesignature.h"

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
struct Source {
    QUrl metadata;
    QUrl signature;
};
// Website mirror first, then the same signed files from the website
// repository (#236). Both must pass the same signature check; there
// is no unsigned fallback.
const Source kSources[] = {
    {QUrl(QStringLiteral("https://langplayer.palashh.com.bd/assets/data/latest-release.json")),
     QUrl(QStringLiteral("https://langplayer.palashh.com.bd/assets/data/latest-release.json.sig"))},
    {QUrl(QStringLiteral(
         "https://raw.githubusercontent.com/profile-palash/LangPlayer/main/assets/data/latest-release.json")),
     QUrl(QStringLiteral(
         "https://raw.githubusercontent.com/profile-palash/LangPlayer/main/assets/data/latest-release.json.sig"))},
};
// The metadata is a few hundred bytes; never buffer an unbounded reply.
constexpr qint64 kMaxMetadataBytes = 64 * 1024;
} // namespace

UpdateChecker::UpdateChecker(QObject *parent)
    : QObject(parent)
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

void UpdateChecker::setStatus(const QString &status, LiveStatus::Kind kind)
{
    m_live.set(status, kind);
    emit changed();
}

void UpdateChecker::check()
{
    if (m_checking)
        return;
    m_checking = true;
    setStatus(tr("Checking for updates…"), LiveStatus::Kind::Working);
    checkSource(0);
}

void UpdateChecker::checkSource(int index)
{
    const auto fail = [this, index] {
        if (index + 1 < int(sizeof(kSources) / sizeof(kSources[0]))) {
            checkSource(index + 1);
            return;
        }
        m_checking = false;
        m_updateAvailable = false;
        m_latestVersion.clear();
        setStatus(tr("Could not check for updates. Please try again later."), LiveStatus::Kind::Problem);
    };
    QNetworkRequest request(kSources[index].metadata);
    request.setTransferTimeout(15000);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("LangPlayer/%1").arg(QCoreApplication::applicationVersion()));
    QNetworkReply *reply = Network::shared()->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, index, fail] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            fail();
            return;
        }
        const QByteArray metadata = reply->read(kMaxMetadataBytes + 1);
        if (metadata.size() > kMaxMetadataBytes) {
            fail();
            return;
        }
        if (!UpdateSignature::required()) {
            if (!finishCheck(metadata))
                fail();
            return;
        }
        QNetworkRequest sigRequest(kSources[index].signature);
        sigRequest.setTransferTimeout(15000);
        sigRequest.setHeader(QNetworkRequest::UserAgentHeader,
                             QStringLiteral("LangPlayer/%1").arg(QCoreApplication::applicationVersion()));
        QNetworkReply *sigReply = Network::shared()->get(sigRequest);
        connect(sigReply, &QNetworkReply::finished, this, [this, sigReply, metadata, fail] {
            sigReply->deleteLater();
            const QByteArray signature =
                sigReply->error() == QNetworkReply::NoError ? sigReply->read(4096) : QByteArray();
            if (!UpdateSignature::verifyMetadata(metadata, signature) || !finishCheck(metadata))
                fail();
        });
    });
}

bool UpdateChecker::finishCheck(const QByteArray &metadata)
{
    const QJsonObject root = QJsonDocument::fromJson(metadata).object();
    const QString tag = root.value(QStringLiteral("tag")).toString();
    if (tag.isEmpty())
        return false;
    m_checking = false;
    m_latestVersion = tag.startsWith(u'v') ? tag.mid(1) : tag;
    m_updateAvailable = isNewer(tag, QCoreApplication::applicationVersion());
    if (m_updateAvailable)
        setStatus(tr("LangPlayer %1 is available.").arg(m_latestVersion));
    else
        setStatus(tr("You are using the latest version."));
    return true;
}
