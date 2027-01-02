#include "backup.h"

#include "apppaths.h"
#include "appsettings.h"
#include "archive.h"
#include "googleauth.h"
#include "plugins.h"
#include "wordstore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngine>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <memory>

namespace {
BackupService *g_instance = nullptr;
// Restore lists show the latest 200 backups; archive downloads are
// capped so a broken add-on cannot fill the disk.
constexpr int kMaxListedBackups = 200;
constexpr qint64 kMaxArchiveBytes = 2LL * 1024 * 1024 * 1024;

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

QDateTime parseIso(const QString &iso)
{
    QDateTime when = QDateTime::fromString(iso, Qt::ISODateWithMs);
    if (!when.isValid())
        when = QDateTime::fromString(iso, Qt::ISODate);
    return when;
}

QString formatWhen(const QDateTime &utc)
{
    if (!utc.isValid())
        return QStringLiteral("—");
    return utc.toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm"));
}

QString plainError(const QJsonObject &json, const QString &error, const QString &fallback)
{
    if (!error.isEmpty() && error != QStringLiteral("unauthorized"))
        return error.left(300);
    const QString message = json.value(QStringLiteral("message")).toString().trimmed();
    if (!message.isEmpty() && message != QStringLiteral("unauthorized"))
        return message.left(300);
    return fallback;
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
    const QDateTime parsed = parseIso(lastIso);
    if (!parsed.isValid())
        return true;
    return nowUtc.toUTC() >= parsed.toUTC().addSecs(intervalSeconds(schedule));
}

QDateTime nextRunUtc(const QString &lastIso, const QString &schedule, const QDateTime &nowUtc)
{
    if (intervalSeconds(schedule) <= 0)
        return {};
    const QDateTime parsed = parseIso(lastIso);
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
    connect(AppSettings::instance(), &AppSettings::backupPluginIdChanged, this, &BackupService::changed);
    connect(AppSettings::instance(), &AppSettings::backupStateChanged, this, &BackupService::changed);
    // Installed-only UI: sections follow install/enable/remove/update
    // without restarting; stale lists for gone add-ons are dropped.
    connect(Plugins::instance(), &Plugins::changed, this, [this] {
        const QList<Plugins::Plugin> current = Plugins::instance()->backupPlugins();
        for (auto it = m_archives.begin(); it != m_archives.end();) {
            const bool stillThere = std::any_of(current.cbegin(), current.cend(),
                                                [&it](const Plugins::Plugin &p) { return p.id == it.key(); });
            it = stillThere ? std::next(it) : m_archives.erase(it);
        }
        emit changed();
    });
    connect(GoogleAuth::instance(), &GoogleAuth::signInFinished, this, [this](bool ok) {
        if (!ok)
            return;
        for (const Plugins::Plugin &plugin : Plugins::instance()->backupPlugins()) {
            if (plugin.auth == QStringLiteral("google")) {
                mergeGoogleBackups(plugin.id);
                return;
            }
        }
    });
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

void BackupService::setStatus(const QString &text, LiveStatus::Kind kind)
{
    m_status.set(text, kind);
    emit changed();
}

void BackupService::setError(const QString &text)
{
    if (m_error.text == text)
        return;
    m_error.set(text, LiveStatus::Kind::Problem);
    emit changed();
}

QVariantMap BackupService::liveStatus() const
{
    LiveStatus live = !m_busy && !m_error.text.isEmpty() ? m_error : m_status;
    if (m_busy)
        live.kind = LiveStatus::Kind::Working;
    return live.toMap();
}

void BackupService::finishWithError(const QString &error)
{
    setBusy(false);
    setStatus({});
    setError(error);
}

QVariantList BackupService::sections() const
{
    QVariantList out;
    AppSettings *settings = AppSettings::instance();
    for (const Plugins::Plugin &plugin : Plugins::instance()->backupPlugins()) {
        const QString lastAt = settings->backupState(plugin.id, QStringLiteral("lastAt"));
        const bool scheduled = settings->backupPluginId() == plugin.id;
        const QDateTime next =
            scheduled ? BackupSchedule::nextRunUtc(lastAt, settings->backupSchedule(), QDateTime::currentDateTimeUtc())
                      : QDateTime();
        out << QVariantMap{{QStringLiteral("id"), plugin.id},
                           {QStringLiteral("name"), plugin.name},
                           {QStringLiteral("version"), plugin.version},
                           {QStringLiteral("auth"), plugin.auth},
                           {QStringLiteral("authProvider"),
                            Plugins::hasCapability(plugin, QStringLiteral("authProvider")) ? plugin.auth : QString()},
                           {QStringLiteral("fileExport"), plugin.fileExport},
                           {QStringLiteral("lastLabel"), formatWhen(parseIso(lastAt))},
                           {QStringLiteral("sizeLabel"),
                            formatBytes(settings->backupState(plugin.id, QStringLiteral("lastBytes")).toLongLong())},
                           {QStringLiteral("nextLabel"), formatWhen(next)},
                           {QStringLiteral("archives"), m_archives.value(plugin.id)}};
    }
    return out;
}

void BackupService::checkSchedule()
{
    if (m_busy)
        return;
    AppSettings *settings = AppSettings::instance();
    const QString pluginId = settings->backupPluginId();
    const Plugins::Plugin *plugin = Plugins::instance()->backupPlugin(pluginId);
    if (!plugin)
        return; // chosen add-on gone/disabled: schedule simply does not run
    if (!BackupSchedule::isDue(settings->backupState(pluginId, QStringLiteral("lastAt")), settings->backupSchedule(),
                               QDateTime::currentDateTimeUtc()))
        return;
    if (plugin->auth == QStringLiteral("google") && !GoogleAuth::instance()->signedIn()) {
        // Waits for the user, so it must not clear itself; said once,
        // not on every check, so it can be dismissed.
        const QString due = tr("A backup is due. Sign in with Google to run it.");
        if (m_status.text != due)
            setStatus(due, LiveStatus::Kind::Problem);
        return;
    }
    const QDateTime now = QDateTime::currentDateTimeUtc();
    if (m_lastAutoAttempt.isValid() && m_lastAutoAttempt.secsTo(now) < 3600)
        return;
    m_lastAutoAttempt = now;
    backupNow(pluginId);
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
    // exportJson excludes google/* sign-in state, add-on settings and
    // backup state: no secrets ever travel in a backup archive.
    const QByteArray settingsJson = QJsonDocument(AppSettings::instance()->exportJson()).toJson(QJsonDocument::Compact);
    QList<Archive::File> files{{QStringLiteral("words.sqlite"), db.readAll()},
                               {QStringLiteral("settings.json"), settingsJson}};
    QDir().mkpath(QFileInfo(path).absolutePath());
    return Archive::writeTar(path, files, error);
}

bool BackupService::applyArchive(const QString &path, QString *error, bool alsoSettingsHistory)
{
    if (QFileInfo(path).size() > kMaxArchiveBytes) {
        if (error)
            *error = tr("That backup file is too large.");
        return false;
    }
    const QList<Archive::File> files = Archive::readTarFile(path, error);
    if (files.isEmpty() && error && !error->isEmpty())
        return false;
    QByteArray dbBytes;
    QByteArray settingsBytes;
    for (const Archive::File &file : files) {
        if (file.first == u"words.sqlite")
            dbBytes = file.second;
        else if (file.first == u"settings.json")
            settingsBytes = file.second;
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
    // Merge instead of replace: words on this computer stay.
    const bool ok = WordStore::instance()->mergeDatabase(snapshot, nullptr, error);
    QFile::remove(snapshot);
    if (ok && alsoSettingsHistory && !settingsBytes.isEmpty()) {
        // #173: only when the user asked. importJson still refuses
        // google/*, pluginSettings/* and backup state, and history is
        // merged (newest 200 kept), never replaced.
        AppSettings::instance()->importJson(QJsonDocument::fromJson(settingsBytes).object(), true);
    }
    return ok;
}

QString BackupService::tempArchivePath(const QString &name) const
{
    const QString dir = AppPaths::dataDir() + QStringLiteral("/backup-tmp");
    QDir().mkpath(dir);
    return QDir(dir).filePath(name);
}

void BackupService::runBackup(const QString &pluginId, const QJsonObject &request,
                              std::function<void(const QJsonObject &, const QString &)> done)
{
    runBackupOnce(pluginId, request, false, std::move(done));
}

void BackupService::runBackupOnce(const QString &pluginId, const QJsonObject &request, bool retried,
                                  std::function<void(const QJsonObject &, const QString &)> done)
{
    const Plugins::Plugin *found = Plugins::instance()->backupPlugin(pluginId);
    if (!found) {
        done({}, tr("That backup add-on is not installed or is switched off."));
        return;
    }
    const Plugins::Plugin plugin = *found;
    auto deliver = [this, pluginId, request, retried, done, plugin](const QJsonObject &json, const QString &error) {
        const bool unauthorized = error == QStringLiteral("unauthorized") ||
                                  json.value(QStringLiteral("error")).toString() == QStringLiteral("unauthorized") ||
                                  json.value(QStringLiteral("errorCode")).toString() == QStringLiteral("unauthorized");
        if (unauthorized && !retried && plugin.auth == QStringLiteral("google")) {
            GoogleAuth::instance()->invalidateAccessToken();
            runBackupOnce(pluginId, request, true, done);
            return;
        }
        done(json, error);
    };
    // Generic auth capability (#232): core hands a short-lived token
    // only for auth providers core itself signs in to (google). Any
    // other declared authProvider keeps its own credentials in its
    // generic settings; core just names the provider in the request.
    if (plugin.auth != QStringLiteral("google")) {
        QJsonObject named = request;
        if (Plugins::hasCapability(plugin, QStringLiteral("authProvider")) && !plugin.auth.isEmpty())
            named.insert(QStringLiteral("authProvider"), plugin.auth);
        Plugins::instance()->runBackup(plugin, named, deliver);
        return;
    }
    if (!GoogleAuth::instance()->signedIn()) {
        done({}, tr("Sign in with Google first."));
        return;
    }
    GoogleAuth::instance()->withAccessToken(
        [this, plugin, request, deliver](const QString &token, const QString &error) {
            if (token.isEmpty()) {
                deliver({}, error);
                return;
            }
            QJsonObject withToken = request;
            // Short-lived, this request only. The plugin must never
            // log or store it; the secret never leaves core.
            withToken.insert(QStringLiteral("accessToken"), token);
            Plugins::instance()->runBackup(plugin, withToken, deliver);
        },
        retried);
}

void BackupService::backupNow(const QString &pluginId)
{
    if (m_busy)
        return;
    const Plugins::Plugin *plugin = Plugins::instance()->backupPlugin(pluginId);
    if (!plugin) {
        setError(tr("That backup add-on is not installed or is switched off."));
        return;
    }
    setBusy(true);
    setError({});
    setStatus(tr("Preparing backup…"));
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
    const QString name = QStringLiteral("langplayer-backup-%1.tar").arg(stamp);
    const QString path = tempArchivePath(name);
    QString error;
    if (!buildArchive(path, &error)) {
        QFile::remove(path);
        finishWithError(error);
        return;
    }
    const qint64 bytes = QFileInfo(path).size();
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("backup")},
                              {QStringLiteral("archivePath"), path},
                              {QStringLiteral("name"), name}};
    runBackup(pluginId, request, [this, pluginId, path, bytes](const QJsonObject &json, const QString &error) {
        QFile::remove(path);
        if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool()) {
            finishWithError(plainError(json, error, tr("Backup failed.")));
            return;
        }
        AppSettings *settings = AppSettings::instance();
        settings->setBackupState(pluginId, QStringLiteral("lastAt"),
                                 QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        const qint64 size = json.value(QStringLiteral("size")).toVariant().toLongLong();
        settings->setBackupState(pluginId, QStringLiteral("lastBytes"), QString::number(size > 0 ? size : bytes));
        settings->setBackupState(pluginId, QStringLiteral("lastId"),
                                 json.value(QStringLiteral("id")).toString().left(300));
        setBusy(false);
        setError({});
        setStatus(tr("Backup done."));
        emit changed();
        refreshArchivesKeeping(pluginId, tr("Backup done."));
    });
}

void BackupService::refreshArchives(const QString &pluginId)
{
    refreshArchivesKeeping(pluginId, {});
}

void BackupService::refreshArchivesKeeping(const QString &pluginId, const QString &statusAfter)
{
    if (m_busy)
        return;
    if (!Plugins::instance()->backupPlugin(pluginId)) {
        setError(tr("That backup add-on is not installed or is switched off."));
        return;
    }
    setBusy(true);
    setError({});
    setStatus(statusAfter.isEmpty() ? tr("Refreshing backup list…") : statusAfter);
    runBackup(pluginId, QJsonObject{{QStringLiteral("action"), QStringLiteral("list")}},
              [this, pluginId, statusAfter](const QJsonObject &json, const QString &error) {
                  if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool()) {
                      finishWithError(plainError(json, error, tr("Couldn't load the backup list.")));
                      return;
                  }
                  QVariantList list;
                  for (const QJsonValue &value : json.value(QStringLiteral("backups")).toArray()) {
                      if (list.size() >= kMaxListedBackups)
                          break;
                      const QJsonObject entry = value.toObject();
                      const QString id = entry.value(QStringLiteral("id")).toString().left(300);
                      const QString name = entry.value(QStringLiteral("name")).toString().left(200);
                      const qint64 size = entry.value(QStringLiteral("size")).toVariant().toLongLong();
                      if (id.isEmpty() || name.isEmpty() || size < 0 || size > kMaxArchiveBytes)
                          continue;
                      list << QVariantMap{{QStringLiteral("id"), id},
                                          {QStringLiteral("name"), name},
                                          {QStringLiteral("size"), formatBytes(size)},
                                          {QStringLiteral("when"), entry.value(QStringLiteral("when")).toString()}};
                  }
                  m_archives.insert(pluginId, list);
                  setBusy(false);
                  setError({});
                  setStatus(!statusAfter.isEmpty() ? statusAfter
                            : list.isEmpty()       ? tr("No backups found yet.")
                                                   : (list.size() == 1 ? tr("1 backup found.")
                                                                       : tr("%1 backups found.").arg(list.size())));
                  emit changed();
              });
}

void BackupService::restoreArchive(const QString &pluginId, const QString &archiveId, bool alsoSettingsHistory)
{
    if (m_busy || archiveId.isEmpty())
        return;
    setBusy(true);
    setError({});
    setStatus(tr("Downloading backup…"));
    const QString path = tempArchivePath(QStringLiteral("restore.tar"));
    QFile::remove(path);
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("download")},
                              {QStringLiteral("id"), archiveId},
                              {QStringLiteral("archivePath"), path}};
    runBackup(pluginId, request, [this, path, alsoSettingsHistory](const QJsonObject &json, const QString &error) {
        if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool()) {
            QFile::remove(path);
            finishWithError(plainError(json, error, tr("Couldn't download the backup.")));
            return;
        }
        QString applyError;
        const bool ok = applyArchive(path, &applyError, alsoSettingsHistory);
        QFile::remove(path);
        if (!ok) {
            finishWithError(applyError.isEmpty() ? tr("Couldn't restore that backup.") : applyError);
            return;
        }
        setBusy(false);
        setError({});
        setStatus(tr("Restore finished. Words from the backup were merged with the words saved on this computer."));
        emit changed();
    });
}

void BackupService::deleteArchive(const QString &pluginId, const QString &archiveId)
{
    if (m_busy || archiveId.isEmpty())
        return;
    setBusy(true);
    setError({});
    setStatus(tr("Deleting backup…"));
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("delete")}, {QStringLiteral("id"), archiveId}};
    runBackup(pluginId, request, [this, pluginId](const QJsonObject &json, const QString &error) {
        if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool()) {
            finishWithError(plainError(json, error, tr("Couldn't delete that backup.")));
            return;
        }
        setBusy(false);
        setStatus(tr("Backup deleted."));
        refreshArchivesKeeping(pluginId, tr("Backup deleted."));
    });
}

void BackupService::exportToFile(const QString &pluginId, const QUrl &file)
{
    if (m_busy)
        return;
    QString target = file.isLocalFile() ? file.toLocalFile() : file.toString();
    if (target.isEmpty())
        return;
    if (!target.endsWith(QStringLiteral(".tar")))
        target += QStringLiteral(".tar");
    setBusy(true);
    setError({});
    setStatus(tr("Saving your words to %1…").arg(QFileInfo(target).fileName()));
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
    const QString path = tempArchivePath(QStringLiteral("langplayer-backup-%1.tar").arg(stamp));
    QString error;
    if (!buildArchive(path, &error)) {
        QFile::remove(path);
        finishWithError(error);
        return;
    }
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("export")},
                              {QStringLiteral("archivePath"), path},
                              {QStringLiteral("path"), target}};
    runBackup(pluginId, request, [this, path, target](const QJsonObject &json, const QString &error) {
        QFile::remove(path);
        if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool()) {
            finishWithError(plainError(json, error, tr("Could not save your words to that file.")));
            return;
        }
        setBusy(false);
        setError({});
        setStatus(tr("Saved your words to %1").arg(target));
    });
}

void BackupService::importFromFile(const QString &pluginId, const QUrl &file, bool alsoSettingsHistory)
{
    if (m_busy)
        return;
    const QString source = file.isLocalFile() ? file.toLocalFile() : file.toString();
    if (source.isEmpty())
        return;
    setBusy(true);
    setError({});
    setStatus(tr("Loading words from %1…").arg(QFileInfo(source).fileName()));
    const QString path = tempArchivePath(QStringLiteral("import.tar"));
    QFile::remove(path);
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("import")},
                              {QStringLiteral("path"), source},
                              {QStringLiteral("archivePath"), path}};
    runBackup(pluginId, request, [this, path, alsoSettingsHistory](const QJsonObject &json, const QString &error) {
        if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool()) {
            QFile::remove(path);
            finishWithError(plainError(json, error, tr("Could not load words from that file.")));
            return;
        }
        QString applyError;
        const bool ok = applyArchive(path, &applyError, alsoSettingsHistory);
        QFile::remove(path);
        if (!ok) {
            finishWithError(applyError.isEmpty() ? tr("Could not load words from that file.") : applyError);
            return;
        }
        setBusy(false);
        setError({});
        setStatus(tr("Loaded. Words from the file were merged with the words saved on this computer."));
        emit changed();
    });
}

void BackupService::mergeGoogleBackups(const QString &pluginId)
{
    if (m_busy)
        return;
    setBusy(true);
    setError({});
    setStatus(tr("Checking Google backup…"));
    runBackup(pluginId, QJsonObject{{QStringLiteral("action"), QStringLiteral("list")}},
              [this, pluginId](const QJsonObject &json, const QString &error) {
                  if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool()) {
                      finishWithError(plainError(json, error, tr("Couldn't check Google backup.")));
                      return;
                  }
                  QStringList ids;
                  for (const QJsonValue &value : json.value(QStringLiteral("backups")).toArray()) {
                      if (ids.size() >= kMaxListedBackups)
                          break;
                      const QString id = value.toObject().value(QStringLiteral("id")).toString().left(300);
                      if (!id.isEmpty())
                          ids << id;
                  }
                  if (ids.isEmpty()) {
                      setBusy(false);
                      setStatus(tr("No Google backups found for %1 yet.").arg(GoogleAuth::instance()->email()));
                      return;
                  }
                  setStatus(tr("Merging words from Google backups…"));
                  auto remaining = std::make_shared<int>(ids.size());
                  auto failures = std::make_shared<int>(0);
                  for (const QString &id : ids) {
                      const QString path =
                          tempArchivePath(QStringLiteral("merge-%1.tar").arg(QString::number(qHash(id), 16)));
                      const QJsonObject request{{QStringLiteral("action"), QStringLiteral("download")},
                                                {QStringLiteral("id"), id},
                                                {QStringLiteral("archivePath"), path}};
                      runBackup(
                          pluginId, request,
                          [this, path, remaining, failures](const QJsonObject &dl, const QString &dlError) {
                              bool ok = dlError.isEmpty() && dl.value(QStringLiteral("ok")).toBool();
                              if (ok) {
                                  QString applyError;
                                  ok = applyArchive(path, &applyError);
                              }
                              QFile::remove(path);
                              if (!ok)
                                  ++*failures;
                              if (--*remaining == 0) {
                                  setBusy(false);
                                  setStatus(tr("Google backups merged. Words already on this computer were kept."));
                                  if (*failures > 0)
                                      setError(
                                          tr("Google backups that could not be downloaded or merged: %1.").arg(*failures));
                                  emit changed();
                              }
                          });
                  }
              });
}
