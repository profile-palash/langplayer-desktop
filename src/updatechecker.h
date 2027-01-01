#pragma once

#include "livestatus.h"

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QQmlEngine;

// In-app update check: asks the LangPlayer website which version is latest and
// tells the user if it is newer than this build. It never downloads or installs
// anything by itself; the user opens the download page and chooses. When a
// signing public key is built in (#189), the metadata must carry a valid
// detached Ed25519 signature or nothing in it is trusted.
class UpdateChecker : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(UpdateChecker)
    QML_SINGLETON

    Q_PROPERTY(bool checking READ checking NOTIFY changed)
    Q_PROPERTY(bool updateAvailable READ updateAvailable NOTIFY changed)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QVariantMap liveStatus READ liveStatus NOTIFY changed)
    Q_PROPERTY(QString downloadUrl READ downloadUrl CONSTANT)

public:
    // No default parent: QML must use create() below, so QML and C++ share one instance.
    explicit UpdateChecker(QObject *parent);
    static UpdateChecker *instance();
    static UpdateChecker *create(QQmlEngine *, QJSEngine *);

    bool checking() const { return m_checking; }
    bool updateAvailable() const { return m_updateAvailable; }
    QString latestVersion() const { return m_latestVersion; }
    QString status() const { return m_live.text; }
    QVariantMap liveStatus() const { return m_live.toMap(); }
    QString downloadUrl() const;

    Q_INVOKABLE void check();

    // True when `latest` (e.g. "v0.1.4") is a newer version than `current`
    // (e.g. "0.1.3"). Unparseable versions are never "newer".
    static bool isNewer(const QString &latest, const QString &current);

signals:
    void changed();

private:
    void setStatus(const QString &status, LiveStatus::Kind kind = LiveStatus::Kind::Done);
    void checkSource(int index);
    bool finishCheck(const QByteArray &metadata);

    bool m_checking = false;
    bool m_updateAvailable = false;
    QString m_latestVersion;
    LiveStatus m_live;
};
