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
const QUrl kLatestReleaseUrl(QStringLiteral("https://langplayer.palashh.com.bd/assets/data/latest-release.json"));
// Detached Ed25519 signature over the exact JSON bytes (#189), used
// once a public key is built in; see docs/update-signing.md.
const QUrl
    kLatestReleaseSigUrl(QStringLiteral("https://langplayer.palashh.com.bd/assets/data/latest-release.json.sig"));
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
    QNetworkReply *reply = Network::shared()->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            m_checking = false;
            setStatus(tr("Could not check for updates. Please check your internet connection."));
            return;
        }
        const QByteArray metadata = reply->read(kMaxMetadataBytes + 1);
        if (metadata.size() > kMaxMetadataBytes) {
            m_checking = false;
            setStatus(tr("Could not check for updates. Please try again later."));
            return;
        }
        if (!UpdateSignature::required()) {
            // No signing key built in yet (#189): HTTPS only, as
            // before. Verification activates with the public key.
            finishCheck(metadata);
            return;
        }
        // A public key is built in: trust nothing until the detached
        // signature over these exact bytes verifies.
        QNetworkRequest sigRequest(kLatestReleaseSigUrl);
        sigRequest.setTransferTimeout(15000);
        sigRequest.setHeader(QNetworkRequest::UserAgentHeader,
                             QStringLiteral("LangPlayer/%1").arg(QCoreApplication::applicationVersion()));
        QNetworkReply *sigReply = Network::shared()->get(sigRequest);
        connect(sigReply, &QNetworkReply::finished, this, [this, sigReply, metadata] {
            sigReply->deleteLater();
            m_checking = false;
            const QByteArray signature =
                sigReply->error() == QNetworkReply::NoError ? sigReply->read(4096) : QByteArray();
            if (!UpdateSignature::verifyMetadata(metadata, signature)) {
                m_updateAvailable = false;
                m_latestVersion.clear();
                setStatus(tr("Could not check for updates. Please try again later."));
                return;
            }
            finishCheck(metadata);
        });
    });
}

void UpdateChecker::finishCheck(const QByteArray &metadata)
{
    m_checking = false;
    const QJsonObject root = QJsonDocument::fromJson(metadata).object();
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
}
