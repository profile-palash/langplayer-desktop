#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <QUrl>
#include <QVariantList>

class QJSEngine;
class QQmlEngine;

namespace BackupSchedule {

int intervalSeconds(const QString &schedule);
bool isDue(const QString &lastIso, const QString &schedule, const QDateTime &nowUtc);
QDateTime nextRunUtc(const QString &lastIso, const QString &schedule, const QDateTime &nowUtc);

} // namespace BackupSchedule

// WhatsApp-style Drive backup: Off, hourly, twice a day, daily, weekly.
// The archive is a tar of a SQLite snapshot (VACUUM INTO), settings and the prompt template,
// uploaded to the hidden Drive appDataFolder of the shared Google sign-in.
class BackupService : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString lastBackupLabel READ lastBackupLabel NOTIFY changed)
    Q_PROPERTY(QString nextRunLabel READ nextRunLabel NOTIFY changed)
    Q_PROPERTY(QString sizeLabel READ sizeLabel NOTIFY changed)
    Q_PROPERTY(QVariantList archives READ archives NOTIFY changed)

public:
    // No default parent: QML must use create() below, so QML and C++ share one instance.
    explicit BackupService(QObject *parent);

    static BackupService *instance();
    static BackupService *create(QQmlEngine *, QJSEngine *);

    bool busy() const { return m_busy; }
    QString status() const { return m_status; }
    QString error() const { return m_error; }
    QString lastBackupLabel() const;
    QString nextRunLabel() const;
    QString sizeLabel() const;
    QVariantList archives() const { return m_archives; }

    Q_INVOKABLE void checkSchedule();
    Q_INVOKABLE void backupNow();
    Q_INVOKABLE void refreshArchives();
    Q_INVOKABLE void restoreArchive(const QString &fileId);
    // Local backup file (same tar format as Drive backups).
    Q_INVOKABLE bool exportToFile(const QUrl &file);
    Q_INVOKABLE bool importFromFile(const QUrl &file);
    // Downloads every LangPlayer backup in Drive and merges its words into this computer.
    Q_INVOKABLE void mergeDriveBackups();

signals:
    void changed();

private:
    void setBusy(bool on);
    void setStatus(const QString &text);
    void setError(const QString &text);
    bool buildArchive(const QString &path, QString *error);
    bool applyArchive(const QString &path, QString *error);
    // After a successful upload: delete every older LangPlayer backup in the Drive app folder.
    void pruneOldBackups(const QString &token, const QString &keepId);
    void listBackupsForPrune(const QString &token, const QString &keepId, const QString &pageToken, QStringList found,
                             bool keepSeen);
    // retried: this attempt already used a force-refreshed token after a 401.
    // keepMessage: do not clear/overwrite the current status/error on success (the caller,
    // e.g. merge or prune, has a more specific message to keep on screen).
    void refreshArchives(bool retried, bool keepMessage);
    void mergeDriveBackups(bool retried);

    bool m_busy = false;
    QDateTime m_lastAutoAttempt;
    QString m_status;
    QString m_error;
    QVariantList m_archives;
    class QTimer *m_timer = nullptr;
};
