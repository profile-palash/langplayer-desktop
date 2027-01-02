#pragma once
#include "livestatus.h"

#include <QHash>
#include <QObject>
#include <QSqlDatabase>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <QUrl>
#include <QVariantList>

#include <functional>
class QJSEngine;
class QQmlEngine;
// Data-only offline dictionary packs: separate downloads, never in the app binary.
// A pack is a .lpdpack/.zip with pack.json, dictionary.db (SQLite), ATTRIBUTION.md.
// No code is accepted or run.
class DictionaryPacks : public QObject
{
Q_OBJECT QML_NAMED_ELEMENT(DictionaryPacks) QML_SINGLETON Q_PROPERTY(QVariantList packs READ packs NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
        Q_PROPERTY(QVariantMap liveStatus READ liveStatus NOTIFY statusChanged)
            Q_PROPERTY(bool busy READ busy NOTIFY statusChanged) public : struct Pack {
        QString id, name, language, definitionLanguage, version, author, source, license, attribution, updateUrl, dir;
        int entryCount = 0;
        bool enabled = true;
    };
    struct Entry {
        QString partOfSpeech;
        QStringList definitions, examples;
    };
    struct Result {
        QString phonetic, packName, attribution;
        QVector<Entry> entries;
        bool found() const { return !entries.isEmpty(); }
    };
    // No default parent: QML must use create() below, so QML and C++ share one instance.
    explicit DictionaryPacks(QObject *parent);
    static DictionaryPacks *instance();
    static DictionaryPacks *create(QQmlEngine *, QJSEngine *);
    QVariantList packs() const;
    QString status() const { return m_live.text; }
    QVariantMap liveStatus() const { return m_live.toMap(); }
    bool busy() const { return m_busy; }
    Result lookup(const QString &word, const QString &lang, const QString &nativeLang = {}) const;
    Q_INVOKABLE void refresh();
    Q_INVOKABLE QString meaning(const QString &word, const QString &lang, const QString &nativeLang = {}) const;
    bool installFromFileForTesting(const QUrl &url); // test fixture only; no install-from-file for users
    Q_INVOKABLE void removePack(const QString &id);
    Q_INVOKABLE void setEnabled(const QString &id, bool enabled);
    Q_INVOKABLE void checkUpdate(const QString &id);
    Q_INVOKABLE void installPack(const QString &id); // private signed Pro download by registry id
    static QString packsDir();
    static bool versionNewer(const QString &candidate, const QString &current);
signals:
    void changed();
    void statusChanged();

private:
    void setStatus(const QString &text, LiveStatus::Kind kind = LiveStatus::Kind::Done);
    std::function<void(qint64, qint64)> progressReporter();
    // Hover lookups run on every word change (#176): keep each pack's
    // read-only connection open instead of opening the file per lookup.
    // Connections close when the pack is removed, replaced or disabled,
    // so its folder can always be deleted/replaced (Windows file locks).
    QSqlDatabase connectionFor(const Pack &pack) const;
    void closeConnection(const QString &id) const;
    void closeStaleConnections() const;
    mutable QHash<QString, QSqlDatabase> m_connections;
    // Install a package file already on disk (downloaded streamed to a
    // partial file, or chosen by the user). downloadedSha256 is the
    // hash computed while downloading; empty means hash the file here
    // when a checksum is expected. The package is extracted streamed,
    // never held whole in memory (#185).
    bool installPackageFile(const QString &path, const QString &downloadedSha256, const QString &expectedSha256,
                            QString *error, const QString &updateUrl = {}, bool requireChecksum = false);
    QList<Pack> m_packs;
    LiveStatus m_live;
    bool m_busy = false;
};
