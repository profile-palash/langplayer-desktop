#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>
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
    explicit BackupService(QObject *parent = nullptr);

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

signals:
    void changed();

private:
    void setBusy(bool on);
    void setStatus(const QString &text);
    void setError(const QString &text);
    bool buildArchive(const QString &path, QString *error);
    bool applyArchive(const QString &path, QString *error);

    bool m_busy = false;
    QString m_status;
    QString m_error;
    QVariantList m_archives;
    class QTimer *m_timer = nullptr;
};
