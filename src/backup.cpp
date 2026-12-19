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
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrlQuery>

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
    if (!WordStore::instance()->replaceDatabase(snapshot, error))
        return false;
    QFile::remove(snapshot);
    if (!settingsBytes.isEmpty()) {
        const QJsonObject obj = QJsonDocument::fromJson(settingsBytes).object();
        AppSettings::instance()->importJson(obj);
    }
    if (havePrompt)
        AppSettings::instance()->setContextPrompt(QString::fromUtf8(promptBytes));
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
            connect(reply, &QNetworkReply::finished, this, [this, reply, bytes, path] {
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
                setBusy(false);
                setStatus(tr("Backup uploaded."));
                setError({});
                refreshArchives();
            });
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
            setStatus(tr("Restore finished. Saved words, settings and the prompt template were replaced."));
            emit changed();
        });
    });
}
