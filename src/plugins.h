#pragma once

#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <QUrl>
#include <QVariantList>

#include <functional>

class QJSEngine;
class QQmlEngine;

// Source plugins: small external programs that turn a link from one site into
// playable streams, subtitles, a title and quality choices (JSON contract v1).
// A plugin is a folder under <app data>/plugins/<id>/ with a plugin.json manifest
// and an entry file (python / node / executable) run as a subprocess: LangPlayer
// sends one JSON request on stdin and reads one JSON answer on stdout.
//
// Plugins are code running as the user. They are never installed or updated
// without the user confirming in Settings, and LangPlayer only ever sends a
// plugin the link the user opened.
class Plugins : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Plugins)
    QML_SINGLETON

    Q_PROPERTY(QVariantList plugins READ plugins NOTIFY changed)
    Q_PROPERTY(QVariantList registry READ registry NOTIFY changed)
    Q_PROPERTY(bool registryLoaded READ registryLoaded NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY statusChanged)

public:
    struct Plugin {
        QString id;
        QString name;
        QString version;
        QString author;
        QStringList hosts;
        QStringList permissions;
        QString type;
        QString entryType;
        QString entryFile;
        QString updateUrl;
        QString dir;
        bool enabled = true;
    };

    // No default parent: QML must use create() below, so QML and C++ share one instance.
    explicit Plugins(QObject *parent);
    static Plugins *instance();
    static Plugins *create(QQmlEngine *, QJSEngine *);

    QVariantList plugins() const;
    QVariantList registry() const;
    bool registryLoaded() const { return m_registryLoaded; }
    QString status() const { return m_status; }
    bool busy() const { return m_busy; }

    // Enabled plugin claiming this URL's host, if any.
    const Plugin *match(const QUrl &url) const;
    // Ask a plugin to resolve a link. Callback gets the contract JSON, or an error.
    void resolve(const Plugin &plugin, const QString &url, int qualityHeight,
                 std::function<void(const QJsonObject &, const QString &)> done);

    Q_INVOKABLE void refresh();
    // Install a .zip/.lpplugin package (or a plugin folder). Returns false + status on error.
    Q_INVOKABLE bool installFromFile(const QUrl &url);
    Q_INVOKABLE void removePlugin(const QString &id);
    Q_INVOKABLE void setEnabled(const QString &id, bool enabled);
    // Fetch the plugin's updateUrl, and if newer, download + verify + install it.
    Q_INVOKABLE void checkUpdate(const QString &id);
    Q_INVOKABLE void refreshRegistry();
    Q_INVOKABLE void installFromRegistry(const QString &key);

    static QString pluginsDir();
    // Installed speech add-on executable (Whisper plugin), empty if not installed.
    static QString speechPluginPath();
    Q_INVOKABLE bool speechPluginInstalled() const;
    // Host pattern match: exact, or "*.example.com" for subdomains.
    static bool hostMatches(const QString &pattern, const QString &host);

signals:
    void changed();
    void statusChanged();

private:
    void setStatus(const QString &text, bool busy = false);
    bool installPackage(const QByteArray &zipBytes, const QString &expectedSha256, QString *error);
    QList<Plugin> m_plugins;
    QVariantList m_registry;
    bool m_registryLoaded = false;
    QString m_status;
    bool m_busy = false;
};
