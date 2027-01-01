#pragma once

#include "livestatus.h"

#include <QDateTime>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>
#include <QUrl>
#include <QVariantList>

#include <functional>

class QJSEngine;
class QQmlEngine;

namespace BackupSchedule {

int intervalSeconds(const QString &schedule);
bool isDue(const QString &lastIso, const QString &schedule, const QDateTime &nowUtc);
QDateTime nextRunUtc(const QString &lastIso, const QString &schedule, const QDateTime &nowUtc);

} // namespace BackupSchedule

// Backup add-ons (#134): core keeps the stable data work — making the
// archive, restoring/merging it safely, the schedule trigger, generic
// add-on settings and installed-only UI. A backup add-on (type
// "backup") only stores/retrieves the archive: Local backup, Google
// backup, and community cloud add-ons later use the same contract.
// The Google client secret stays compiled in core; core OAuth hands
// the Google add-on a short-lived access token per request, never
// the secret or refresh token. No backup add-on installed/enabled
// means no Backup page or controls at all.
class BackupService : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // Status or error, whichever counts now.
    Q_PROPERTY(QVariantMap liveStatus READ liveStatus NOTIFY changed)
    // One section per installed+enabled backup add-on, for the fixed
    // core Backup page: id, name, version, auth, fileExport,
    // lastLabel, sizeLabel, nextLabel, archives (latest 200).
    Q_PROPERTY(QVariantList sections READ sections NOTIFY changed)

public:
    explicit BackupService(QObject *parent);

    static BackupService *instance();
    static BackupService *create(QQmlEngine *, QJSEngine *);

    bool busy() const { return m_busy; }
    QString status() const { return m_status.text; }
    QString error() const { return m_error.text; }
    QVariantMap liveStatus() const;
    QVariantList sections() const;

    Q_INVOKABLE void checkSchedule();
    Q_INVOKABLE void backupNow(const QString &pluginId);
    Q_INVOKABLE void refreshArchives(const QString &pluginId);
    Q_INVOKABLE void restoreArchive(const QString &pluginId, const QString &archiveId,
                                    bool alsoSettingsHistory = false);
    Q_INVOKABLE void deleteArchive(const QString &pluginId, const QString &archiveId);
    // Export/Import are the Local backup add-on's job (installed-only):
    // core builds/applies the archive, the add-on copies the file.
    Q_INVOKABLE void exportToFile(const QString &pluginId, const QUrl &file);
    Q_INVOKABLE void importFromFile(const QString &pluginId, const QUrl &file, bool alsoSettingsHistory = false);

signals:
    void changed();

private:
    void setBusy(bool on);
    void setStatus(const QString &text, LiveStatus::Kind kind = LiveStatus::Kind::Done);
    void setError(const QString &text);
    bool buildArchive(const QString &path, QString *error);
    bool applyArchive(const QString &path, QString *error, bool alsoSettingsHistory = false);
    QString tempArchivePath(const QString &name) const;
    // One contract request through an add-on, adding a short-lived
    // Google access token when the add-on declares auth "google", with
    // one force-refresh retry when it answers "unauthorized".
    void runBackup(const QString &pluginId, const QJsonObject &request,
                   std::function<void(const QJsonObject &, const QString &)> done);
    void runBackupOnce(const QString &pluginId, const QJsonObject &request, bool retried,
                       std::function<void(const QJsonObject &, const QString &)> done);
    void finishWithError(const QString &error);
    // statusAfter: what just happened ("Backup done."), kept in place of
    // the number of backups found.
    void refreshArchivesKeeping(const QString &pluginId, const QString &statusAfter);
    void mergeGoogleBackups(const QString &pluginId);

    bool m_busy = false;
    QDateTime m_lastAutoAttempt;
    LiveStatus m_status;
    LiveStatus m_error;
    QMap<QString, QVariantList> m_archives;
    class QTimer *m_timer = nullptr;
};
