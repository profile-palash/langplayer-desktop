#pragma once
#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <QUrl>
#include <QVariantList>
class QJSEngine;
class QQmlEngine;
// Data-only offline dictionary packs: separate downloads, never in the app binary.
// A pack is a .lpdpack/.zip with pack.json, dictionary.db (SQLite), ATTRIBUTION.md.
// No code is accepted or run.
class DictionaryPacks : public QObject
{
Q_OBJECT QML_NAMED_ELEMENT(DictionaryPacks) QML_SINGLETON Q_PROPERTY(QVariantList packs READ packs NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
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
    QString status() const { return m_status; }
    bool busy() const { return m_busy; }
    Result lookup(const QString &word, const QString &lang, const QString &nativeLang = {}) const;
    Q_INVOKABLE void refresh();
    Q_INVOKABLE QString meaning(const QString &word, const QString &lang, const QString &nativeLang = {}) const;
    Q_INVOKABLE bool installFromFile(const QUrl &url);
    Q_INVOKABLE void removePack(const QString &id);
    Q_INVOKABLE void setEnabled(const QString &id, bool enabled);
    Q_INVOKABLE void checkUpdate(const QString &id);
    Q_INVOKABLE void installFromLatestUrl(const QString &url);
    static QString packsDir();
    static bool versionNewer(const QString &candidate, const QString &current);
signals:
    void changed();
    void statusChanged();

private:
    void setStatus(const QString &text, bool busy = false);
    bool installPackage(const QByteArray &zip, const QString &sha, QString *error, const QString &updateUrl = {},
                        bool requireChecksum = false);
    QList<Pack> m_packs;
    QString m_status;
    bool m_busy = false;
};
