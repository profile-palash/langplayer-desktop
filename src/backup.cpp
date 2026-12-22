#include "backup.h"

#include "apppaths.h"
#include "appsettings.h"
#include "archive.h"
#include "googleauth.h"
#include "wordstore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <memory>

namespace {
BackupService *g_instance = nullptr;

QNetworkAccessManager *nam()
{
    static QNetworkAccessManager manager;
    return &manager;
}

QString formatBytes(qint64 n)
{
    if (n < 0)
        return QStringLiteral("—");
    if (n < 1024)
        return QStringLiteral("%1 B").arg(n);
    if (n < 1024 * 1024)
        return QStringLiteral("%1 KB").arg(double(n) / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(double(n) / (1024.0 * 1024.0), 0, 'f', 1);
}

QString formatWhen(const QDateTime &utc)
{
    if (!utc.isValid())
        return QStringLiteral("—");
    return utc.toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm"));
}

QByteArray multipartBody(const QByteArray &meta, const QByteArray &payload, const QByteArray &boundary)
{
    QByteArray body;
    body += "--" + boundary + "\r\n";
    body += "Content-Type: application/json; charset=UTF-8\r\n\r\n";
    body += meta + "\r\n";
    body += "--" + boundary + "\r\n";
    body += "Content-Type: application/x-tar\r\n\r\n";
    body += payload + "\r\n";
    body += "--" + boundary + "--\r\n";
    return body;
}
} // namespace

namespace BackupSchedule {

int intervalSeconds(const QString &schedule)
{
    if (schedule == u"hour")
        return 60 * 60;
    if (schedule == u"twice")
        return 12 * 60 * 60;
    if (schedule == u"daily")
        return 24 * 60 * 60;
    if (schedule == u"weekly")
        return 7 * 24 * 60 * 60;
    return 0;
}

bool isDue(const QString &lastIso, const QString &schedule, const QDateTime &nowUtc)
{
    if (intervalSeconds(schedule) <= 0)
        return false;
    const QDateTime last = QDateTime::fromString(lastIso, Qt::ISODateWithMs);
    const QDateTime parsed = last.isValid() ? last : QDateTime::fromString(lastIso, Qt::ISODate);
    if (!parsed.isValid())
        return true;
    return nowUtc.toUTC() >= parsed.toUTC().addSecs(intervalSeconds(schedule));
}

QDateTime nextRunUtc(const QString &lastIso, const QString &schedule, const QDateTime &nowUtc)
{
    if (intervalSeconds(schedule) <= 0)
        return {};
    const QDateTime last = QDateTime::fromString(lastIso, Qt::ISODateWithMs);
    const QDateTime parsed = last.isValid() ? last : QDateTime::fromString(lastIso, Qt::ISODate);
    if (!parsed.isValid())
        return nowUtc.toUTC();
    return parsed.toUTC().addSecs(intervalSeconds(schedule));
}

} // namespace BackupSchedule

BackupService::BackupService(QObject *parent)
    : QObject(parent)
    , m_timer(new QTimer(this))
{
    m_timer->setInterval(60 * 1000);
    connect(m_timer, &QTimer::timeout, this, &BackupService::checkSchedule);
    m_timer->start();
    connect(AppSettings::instance(), &AppSettings::backupScheduleChanged, this, &BackupService::changed);
    connect(GoogleAuth::instance(), &GoogleAuth::signInFinished, this, [this](bool ok) {
        if (ok)
            mergeDriveBackups();
    });
    connect(AppSettings::instance(), &AppSettings::lastBackupAtChanged, this, &BackupService::changed);
    // A backup that was missed while the app was closed runs on the next open.
    QTimer::singleShot(2000, this, &BackupService::checkSchedule);
}

BackupService *BackupService::instance()
{
    if (!g_instance)
        g_instance = new BackupService(QCoreApplication::instance());
    return g_instance;
}

BackupService *BackupService::create(QQmlEngine *, QJSEngine *)
{
    BackupService *service = instance();
    QQmlEngine::setObjectOwnership(service, QQmlEngine::CppOwnership);
    return service;
}

void BackupService::setBusy(bool on)
{
    if (m_busy == on)
        return;
    m_busy = on;
    emit changed();
}

void BackupService::setStatus(const QString &text)
{
    if (m_status == text)
        return;
    m_status = text;
    emit changed();
}

void BackupService::setError(const QString &text)
{
    if (m_error == text)
        return;
    m_error = text;
    emit changed();
}

QString BackupService::lastBackupLabel() const
{
    const QString iso = AppSettings::instance()->lastBackupAt();
    QDateTime when = QDateTime::fromString(iso, Qt::ISODateWithMs);
    if (!when.isValid())
        when = QDateTime::fromString(iso, Qt::ISODate);
    return formatWhen(when);
}

QString BackupService::nextRunLabel() const
{
    const QDateTime next =
        BackupSchedule::nextRunUtc(AppSettings::instance()->lastBackupAt(), AppSettings::instance()->backupSchedule(),
                                   QDateTime::currentDateTimeUtc());
    if (!next.isValid())
        return QStringLiteral("—");
    return formatWhen(next);
}

QString BackupService::sizeLabel() const
{
    return formatBytes(AppSettings::instance()->lastBackupBytes());
}

void BackupService::checkSchedule()
{
    if (m_busy)
        return;
    AppSettings *settings = AppSettings::instance();
    if (!BackupSchedule::isDue(settings->lastBackupAt(), settings->backupSchedule(), QDateTime::currentDateTimeUtc()))
        return;
    if (!GoogleAuth::instance()->signedIn()) {
        setStatus(tr("A backup is due. Sign in with Google to run it."));
        return;
    }
    backupNow();
}

bool BackupService::buildArchive(const QString &path, QString *error)
{
    QTemporaryDir dir;
    if (!dir.isValid()) {
        if (error)
            *error = tr("Couldn't create a temporary folder.");
        return false;
    }
    const QString dbPath = dir.filePath(QStringLiteral("words.sqlite"));
    if (!WordStore::instance()->backupTo(dbPath, error))
        return false;
    QFile db(dbPath);
    if (!db.open(QIODevice::ReadOnly)) {
        if (error)
            *error = tr("Couldn't read the database snapshot.");
        return false;
    }
    const QByteArray settingsJson = QJsonDocument(AppSettings::instance()->exportJson()).toJson(QJsonDocument::Compact);
    const QByteArray prompt = AppSettings::instance()->contextPrompt().toUtf8();
    QList<Archive::File> files{{QStringLiteral("words.sqlite"), db.readAll()},
                               {QStringLiteral("settings.json"), settingsJson},
                               {QStringLiteral("context-prompt.txt"), prompt}};
    return Archive::writeTar(path, files, error);
}

bool BackupService::applyArchive(const QString &path, QString *error)
{
    const QList<Archive::File> files = Archive::readTarFile(path, error);
    if (files.isEmpty() && error && !error->isEmpty())
        return false;
    QByteArray dbBytes;
    QByteArray settingsBytes;
    QByteArray promptBytes;
    bool havePrompt = false;
    for (const Archive::File &file : files) {
        if (file.first == u"words.sqlite")
            dbBytes = file.second;
        else if (file.first == u"settings.json")
            settingsBytes = file.second;
        else if (file.first == u"context-prompt.txt") {
            promptBytes = file.second;
            havePrompt = true;
        }
    }
    if (dbBytes.isEmpty()) {
        if (error)
            *error = tr("That backup has no word database.");
        return false;
    }
    const QString snapshot =
        QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/langplayer-restore.sqlite");
    QFile out(snapshot);
    if (!out.open(QIODevice::WriteOnly) || out.write(dbBytes) != dbBytes.size()) {
        if (error)
            *error = tr("Couldn't write the restored database.");
        return false;
    }
    out.close();
    // Merge instead of replace: words saved on this computer stay, and words from the backup
    // that are missing here are added. Settings on this computer are kept.
    Q_UNUSED(settingsBytes);
    Q_UNUSED(promptBytes);
    Q_UNUSED(havePrompt);
    const bool ok = WordStore::instance()->mergeDatabase(snapshot, nullptr, error);
    QFile::remove(snapshot);
    if (!ok)
        return false;
    GoogleAuth::instance()->reload();
    return true;
}

void BackupService::backupNow()
{
    if (m_busy)
        return;
    if (!GoogleAuth::instance()->signedIn()) {
        setError(tr("Sign in with Google before backing up."));
        return;
    }
    setBusy(true);
    setError({});
    setStatus(tr("Preparing backup…"));
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
    const QString name = QStringLiteral("langplayer-backup-%1.tar").arg(stamp);
    const QString path = AppPaths::dataDir() + u'/' + name;
    QString error;
    if (!buildArchive(path, &error)) {
        setBusy(false);
        setError(error);
        setStatus({});
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setBusy(false);
        setError(tr("Couldn't read the backup archive."));
        return;
    }
    const QByteArray payload = file.readAll();
    file.close();
    const qint64 bytes = payload.size();
    GoogleAuth::instance()->withAccessToken(
        [this, name, payload, bytes, path](const QString &token, const QString &error) {
            if (token.isEmpty()) {
                setBusy(false);
                setError(error);
                setStatus({});
                return;
            }
            const QByteArray boundary = QByteArrayLiteral("langplayerbackup");
            const QJsonObject meta{{QStringLiteral("name"), name},
                                   {QStringLiteral("parents"), QJsonArray{QStringLiteral("appDataFolder")}}};
            QNetworkRequest req{QUrl(QStringLiteral(
                "https://www.googleapis.com/upload/drive/v3/files?uploadType=multipart&fields=id,name,size"))};
            req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
            req.setHeader(QNetworkRequest::ContentTypeHeader,
                          QStringLiteral("multipart/related; boundary=%1").arg(QString::fromLatin1(boundary)));
            QNetworkReply *reply =
                nam()->post(req, multipartBody(QJsonDocument(meta).toJson(QJsonDocument::Compact), payload, boundary));
            connect(reply, &QNetworkReply::finished, this, [this, reply, bytes, path, token] {
                reply->deleteLater();
                QFile::remove(path);
                const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
                if (reply->error() != QNetworkReply::NoError) {
                    const QString message =
                        obj.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString();
                    setBusy(false);
                    setError(message.isEmpty() ? reply->errorString() : message);
                    setStatus({});
                    return;
                }
                AppSettings *settings = AppSettings::instance();
                settings->setLastBackupAt(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
                settings->setLastBackupBytes(bytes);
                settings->setLastBackupFileId(obj.value(QStringLiteral("id")).toString());
                const QString keepId = obj.value(QStringLiteral("id")).toString();
                setStatus(tr("Backup uploaded."));
                setError({});
                if (keepId.isEmpty()) {
                    setBusy(false);
                    refreshArchives();
                    return;
                }
                // Only now that the new backup is safely uploaded, remove the older ones.
                pruneOldBackups(token, keepId);
            });
        });
}

namespace {
// Only files LangPlayer itself uploads: langplayer-backup-<UTC stamp>.tar.
bool isLangPlayerBackup(const QString &name)
{
    static const QRegularExpression pattern(QStringLiteral("^langplayer-backup-\\d{8}T\\d{6}Z\\.tar$"));
    return pattern.match(name).hasMatch();
}
} // namespace

void BackupService::pruneOldBackups(const QString &token, const QString &keepId)
{
    listBackupsForPrune(token, keepId, {}, {}, false);
}

void BackupService::listBackupsForPrune(const QString &token, const QString &keepId, const QString &pageToken,
                                        QStringList found, bool keepSeen)
{
    QUrl url(QStringLiteral("https://www.googleapis.com/drive/v3/files"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("spaces"), QStringLiteral("appDataFolder"));
    query.addQueryItem(QStringLiteral("pageSize"), QStringLiteral("100"));
    query.addQueryItem(QStringLiteral("fields"), QStringLiteral("nextPageToken,files(id,name)"));
    query.addQueryItem(QStringLiteral("q"), QStringLiteral("name contains 'langplayer-backup-' and trashed = false"));
    if (!pageToken.isEmpty())
        query.addQueryItem(QStringLiteral("pageToken"), pageToken);
    url.setQuery(query);
    QNetworkRequest req{url};
    req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
    QNetworkReply *reply = nam()->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, token, keepId, found, keepSeen]() mutable {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            // Listing failed: keep every existing backup rather than guess.
            setBusy(false);
            refreshArchives();
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
        for (const QJsonValue &value : obj.value(QStringLiteral("files")).toArray()) {
            const QJsonObject file = value.toObject();
            const QString id = file.value(QStringLiteral("id")).toString();
            if (id == keepId) {
                keepSeen = true;
                continue;
            }
            if (!id.isEmpty() && isLangPlayerBackup(file.value(QStringLiteral("name")).toString()))
                found.append(id);
        }
        const QString next = obj.value(QStringLiteral("nextPageToken")).toString();
        if (!next.isEmpty()) {
            listBackupsForPrune(token, keepId, next, found, keepSeen);
            return;
        }
        // If the new backup is not in the listing, something is off; delete nothing.
        if (!keepSeen || found.isEmpty()) {
            setBusy(false);
            refreshArchives();
            return;
        }
        auto remaining = std::make_shared<int>(found.size());
        for (const QString &id : found) {
            QNetworkRequest del{QUrl(QStringLiteral("https://www.googleapis.com/drive/v3/files/%1").arg(id))};
            del.setRawHeader("Authorization", "Bearer " + token.toUtf8());
            QNetworkReply *d = nam()->deleteResource(del);
            connect(d, &QNetworkReply::finished, this, [this, d, remaining] {
                d->deleteLater();
                if (--*remaining == 0) {
                    setBusy(false);
                    refreshArchives();
                }
            });
        }
    });
}

void BackupService::refreshArchives()
{
    if (!GoogleAuth::instance()->signedIn()) {
        m_archives.clear();
        emit changed();
        return;
    }
    GoogleAuth::instance()->withAccessToken([this](const QString &token, const QString &error) {
        if (token.isEmpty()) {
            setError(error);
            return;
        }
        QUrl url(QStringLiteral("https://www.googleapis.com/drive/v3/files"));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("spaces"), QStringLiteral("appDataFolder"));
        query.addQueryItem(QStringLiteral("pageSize"), QStringLiteral("40"));
        query.addQueryItem(QStringLiteral("orderBy"), QStringLiteral("modifiedTime desc"));
        query.addQueryItem(QStringLiteral("fields"), QStringLiteral("files(id,name,size,modifiedTime)"));
        query.addQueryItem(QStringLiteral("q"),
                           QStringLiteral("name contains 'langplayer-backup-' and trashed = false"));
        url.setQuery(query);
        QNetworkRequest req{url};
        req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
        QNetworkReply *reply = nam()->get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError)
                return;
            QVariantList list;
            const QJsonArray files =
                QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("files")).toArray();
            for (const QJsonValue &value : files) {
                const QJsonObject obj = value.toObject();
                list.append(QVariantMap{
                    {QStringLiteral("id"), obj.value(QStringLiteral("id")).toString()},
                    {QStringLiteral("name"), obj.value(QStringLiteral("name")).toString()},
                    {QStringLiteral("size"), formatBytes(obj.value(QStringLiteral("size")).toString().toLongLong())},
                    {QStringLiteral("when"), obj.value(QStringLiteral("modifiedTime")).toString()}});
            }
            m_archives = list;
            emit changed();
        });
    });
}

void BackupService::restoreArchive(const QString &fileId)
{
    if (m_busy || fileId.isEmpty())
        return;
    if (!GoogleAuth::instance()->signedIn()) {
        setError(tr("Sign in with Google before restoring."));
        return;
    }
    setBusy(true);
    setError({});
    setStatus(tr("Downloading backup…"));
    GoogleAuth::instance()->withAccessToken([this, fileId](const QString &token, const QString &error) {
        if (token.isEmpty()) {
            setBusy(false);
            setError(error);
            return;
        }
        QUrl url(QStringLiteral("https://www.googleapis.com/drive/v3/files/%1").arg(fileId));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("alt"), QStringLiteral("media"));
        url.setQuery(query);
        QNetworkRequest req{url};
        req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
        QNetworkReply *reply = nam()->get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                setBusy(false);
                setError(reply->errorString());
                setStatus({});
                return;
            }
            const QString path = AppPaths::dataDir() + QStringLiteral("/restore.tar");
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly)) {
                setBusy(false);
                setError(tr("Couldn't store the download."));
                return;
            }
            file.write(reply->readAll());
            file.close();
            QString error;
            const bool ok = applyArchive(path, &error);
            QFile::remove(path);
            setBusy(false);
            if (!ok) {
                setError(error);
                setStatus({});
                return;
            }
            setError({});
            setStatus(tr("Restore finished. Words from the backup were merged with the words saved on this computer."));
            emit changed();
        });
    });
}

namespace {
QString localPath(const QUrl &url)
{
    return url.isLocalFile() ? url.toLocalFile() : url.toString();
}
} // namespace

bool BackupService::exportToFile(const QUrl &file)
{
    QString path = localPath(file);
    if (path.isEmpty())
        return false;
    if (!path.endsWith(QStringLiteral(".tar")))
        path += QStringLiteral(".tar");
    QString error;
    if (!buildArchive(path, &error)) {
        setError(error);
        return false;
    }
    setError({});
    setStatus(tr("Exported to %1").arg(path));
    return true;
}

bool BackupService::importFromFile(const QUrl &file)
{
    const QString path = localPath(file);
    QString error;
    if (!applyArchive(path, &error)) {
        setError(error.isEmpty() ? tr("Couldn't import that file.") : error);
        return false;
    }
    setError({});
    setStatus(tr("Imported. Words from the file were merged with the words saved on this computer."));
    return true;
}

void BackupService::mergeDriveBackups()
{
    if (!GoogleAuth::instance()->signedIn())
        return;
    GoogleAuth::instance()->withAccessToken([this](const QString &token, const QString &error) {
        if (token.isEmpty()) {
            setError(error);
            return;
        }
        QUrl url(QStringLiteral("https://www.googleapis.com/drive/v3/files"));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("spaces"), QStringLiteral("appDataFolder"));
        query.addQueryItem(QStringLiteral("pageSize"), QStringLiteral("100"));
        query.addQueryItem(QStringLiteral("fields"), QStringLiteral("files(id,name)"));
        query.addQueryItem(QStringLiteral("q"),
                           QStringLiteral("name contains 'langplayer-backup-' and trashed = false"));
        url.setQuery(query);
        QNetworkRequest req{url};
        req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
        QNetworkReply *reply = nam()->get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply, token] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError)
                return;
            QStringList ids;
            const QJsonArray files =
                QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("files")).toArray();
            static const QRegularExpression pattern(QStringLiteral("^langplayer-backup-\\d{8}T\\d{6}Z\\.tar$"));
            for (const QJsonValue &value : files) {
                const QJsonObject obj = value.toObject();
                if (pattern.match(obj.value(QStringLiteral("name")).toString()).hasMatch())
                    ids << obj.value(QStringLiteral("id")).toString();
            }
            if (ids.isEmpty()) {
                refreshArchives();
                return;
            }
            setStatus(tr("Merging words from Drive backups…"));
            auto remaining = std::make_shared<int>(ids.size());
            auto addedTotal = std::make_shared<int>(0);
            for (const QString &id : ids) {
                QUrl durl(QStringLiteral("https://www.googleapis.com/drive/v3/files/%1").arg(id));
                QUrlQuery dq;
                dq.addQueryItem(QStringLiteral("alt"), QStringLiteral("media"));
                durl.setQuery(dq);
                QNetworkRequest dreq{durl};
                dreq.setRawHeader("Authorization", "Bearer " + token.toUtf8());
                QNetworkReply *d = nam()->get(dreq);
                connect(d, &QNetworkReply::finished, this, [this, d, remaining, addedTotal] {
                    d->deleteLater();
                    if (d->error() == QNetworkReply::NoError) {
                        const QList<Archive::File> files = Archive::readTar(d->readAll(), nullptr);
                        for (const Archive::File &f : files) {
                            if (f.first != u"words.sqlite")
                                continue;
                            const QString snapshot =
                                QStandardPaths::writableLocation(QStandardPaths::TempLocation) +
                                QStringLiteral("/langplayer-merge-%1.sqlite").arg(QString::number(quintptr(d), 16));
                            QFile out(snapshot);
                            if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                                out.write(f.second);
                                out.close();
                                int added = 0;
                                WordStore::instance()->mergeDatabase(snapshot, &added, nullptr);
                                *addedTotal += added;
                                QFile::remove(snapshot);
                            }
                        }
                    }
                    if (--*remaining == 0) {
                        setStatus(
                            tr("Drive backups merged. %1 word(s) added; words already on this computer were kept.")
                                .arg(*addedTotal));
                        refreshArchives();
                    }
                });
            }
        });
    });
}
