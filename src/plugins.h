#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <QUrl>
#include <QVariantList>

#include <functional>

class QJSEngine;
class QQmlEngine;

// Plugins: small external programs run as a subprocess with one JSON request
// on stdin and one JSON answer on stdout (contract v1). Source plugins turn a
// link from one site into playable streams, subtitles, a title and quality
// choices. Voice plugins (manifest "type": "voice", "hosts": [], optional
// "languages": ["en", ...]) speak one word. Translate plugins (manifest
// "type": "translate", "hosts": [], optional "languages") translate one word
// or line: the fast-changing provider code lives in the add-on, not in main
// (issue #98). The speech add-on is separate again and speaks its own
// protocol (see docs/PLUGINS.md).
// A plugin is a folder under <app data>/plugins/<id>/ with a plugin.json
// manifest and an entry file (python / node / executable).
//
// Official add-ons are Python programs. A normal Windows PC may have no
// Python, so bundling it would make every download bigger for a runtime
// only add-on users need (issue #113, option B): if a usable system Python
// is already installed it is used and nothing is downloaded; only when
// there is none does installing (or first using) a Python add-on download
// the pinned official embeddable runtime once, into app data. The main
// app download stays the same size, and people who never install an
// add-on never download Python.
//
// Plugins are code running as the user. They are never installed or updated
// without the user confirming in Settings, and LangPlayer only ever sends a
// plugin the link the user opened (for a voice, the word to speak; for a
// translate add-on, the word or line to translate and its languages).
// Right after a source or voice plugin is installed or updated, LangPlayer
// also sends it {"action":"setup"} so it can prepare itself before first
// use; setup failure never fails the install, and first use simply retries.
//
// Theme plugins (manifest "type": "theme", issue #150) are data only:
// colours and a font file, never code. They have no entry file, core never
// runs anything for them, and a theme package holding code or icon files
// is refused at install. The manifest "theme" object carries variants
// ({id, label, mode: dark|light, colors: {token: "#RRGGBB"}}) and an
// optional font ({family, file}, .ttf/.otf inside the add-on folder).
// Only known colour tokens are kept; a colour that is malformed or too
// hard to read against the theme background falls back to the built-in
// colour for that one part, so a theme can never make text unreadable.
// Layout, icon shapes, and corner radius stay core; existing icons simply
// take the theme colours they already use. The chosen variant is a normal
// generic choice setting ("variant"), so switching it re-applies at once.
//
// Generic add-on settings (issue #132): a manifest may declare "settings"
// fields ({key, label, type: text|password|textarea|choice|switch, help,
// placeholder, default, options}). Core only renders the fields, stores
// values per add-on, masks password fields, and passes the values to the
// add-on as request "settings". What the fields mean (an AI provider, a
// key, a prompt, ...) is the add-on's own business, so defaults and
// choices can change in an add-on update with no LangPlayer release.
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
    // Installed-only feature UI (issue #133): core QML binds feature
    // surfaces to these, so they appear/disappear on install, enable,
    // disable, or remove without restarting. JSON schema stays limited
    // to simple add-on settings fields; it never describes core UI.
    Q_PROPERTY(bool translationAvailable READ translationAvailable NOTIFY changed)
    Q_PROPERTY(bool contextAvailable READ contextAvailable NOTIFY changed)
    Q_PROPERTY(bool voiceAvailable READ voiceAvailable NOTIFY changed)
    Q_PROPERTY(bool speechAvailable READ speechAvailable NOTIFY changed)
    Q_PROPERTY(bool backupAvailable READ backupAvailable NOTIFY changed)
    Q_PROPERTY(bool gameAvailable READ gameAvailable NOTIFY changed)
    Q_PROPERTY(bool themeAvailable READ themeAvailable NOTIFY changed)
    // The theme in use right now: {id, name, variantId, variantLabel,
    // mode, colors, fontFamily}, or an empty map for the Default look
    // (no theme chosen, or the chosen one removed/switched off).
    Q_PROPERTY(QVariantMap activeTheme READ activeTheme NOTIFY changed)
    Q_PROPERTY(bool subtitleSearchAvailable READ subtitleSearchAvailable NOTIFY changed)
    Q_PROPERTY(bool dictionaryAvailable READ dictionaryAvailable NOTIFY changed)
    Q_PROPERTY(bool tutorAvailable READ tutorAvailable NOTIFY changed)
    Q_PROPERTY(bool podcastAvailable READ podcastAvailable NOTIFY changed)

public:
    // A resolve may spend ~80 s across the plugin's own attempts, plus a
    // first-use setup retry, so the kill timeout must clear that budget.
    static constexpr int kResolveTimeoutMs = 180000;
    // Post-install setup gets about five minutes of its own.
    static constexpr int kSetupTimeoutMs = 300000;
    // Speaking one word should be quick; a voice that hangs falls back to
    // the built-in system voice instead of leaving the user waiting.
    static constexpr int kSpeakTimeoutMs = 20000;
    // One word or line through a translate add-on (it may try more than one
    // online provider, each with its own timeout); a hang is a plain
    // failure message, there is no built-in provider behind it.
    static constexpr int kTranslateTimeoutMs = 30000;
    static constexpr int kContextTimeoutMs = 60000;
    // Backup add-on storing/retrieving one archive (Drive upload allows
    // 120 s today); a hang is a plain failure, core data stays safe.
    static constexpr int kBackupTimeoutMs = 180000;
    // One word-game round from read-only saved words; a hang is a plain
    // failure and Practice keeps Word List/Stats.
    static constexpr int kGameTimeoutMs = 15000;
    // One subtitle search / download through a subtitle-search add-on
    // (#141); a hang is a plain failure, playback is unaffected.
    static constexpr int kSubtitleSearchTimeoutMs = 45000;
    static constexpr int kSubtitleDownloadTimeoutMs = 90000;
    static constexpr int kDictionaryTimeoutMs = 30000;
    static constexpr int kTutorTimeoutMs = 60000;
    static constexpr int kPodcastTimeoutMs = 45000;

    struct Plugin {
        QString id;
        QString name;
        QString version;
        QString author;
        QStringList hosts;
        // Voice plugins: language codes it can speak ("en", "pt-BR", ...).
        // Translate plugins: language codes it can translate between; both
        // the source and the target must be named. Empty (or "*") means it
        // claims every language.
        QStringList languages;
        QStringList permissions;
        QString type;
        QString entryType;
        QString entryFile;
        QString updateUrl;
        QString dir;
        bool enabled = true;
        // Backup add-ons (#134): "google" means core hands this add-on a
        // short-lived Google access token per request (secret stays in
        // core). fileExport means it can export/import a chosen file
        // (Local backup); cloud add-ons leave it off.
        QString auth;
        bool fileExport = false;
        // Word-game add-ons (#135): manifest "game" metadata. Kind picks
        // the standard core Practice screen (match/recall/choices/input/
        // statistics); tab is the Practice tab label. No plugin UI.
        QString gameKind;
        QString gameTab;
        QString gameDescription;
        // Theme add-ons (#150): validated manifest "theme" object
        // ({font: {family, file}, variants: [...]}), empty otherwise.
        QJsonObject theme;
        // Validated manifest "settings" schema (generic, see above).
        QJsonArray settingsSchema;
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
    bool translationAvailable() const;
    bool contextAvailable() const;
    bool voiceAvailable() const;
    bool speechAvailable() const;
    bool backupAvailable() const;
    bool gameAvailable() const;
    bool themeAvailable() const;
    QVariantMap activeTheme() const;
    bool subtitleSearchAvailable() const;
    bool dictionaryAvailable() const;
    bool tutorAvailable() const;
    bool podcastAvailable() const;
    // Enabled add-ons of one type, install order. Each provider/service
    // is its own add-on; core never combines providers (#145-#149).
    QList<Plugin> pluginsOfType(const QString &type) const;
    const Plugin *pluginOfType(const QString &type, const QString &id) const;
    // Run a contract request, re-looked up by id/type so updated add-ons
    // apply without restart and removed/disabled ones fail plainly.
    void runTyped(const Plugin &plugin, const QJsonObject &request, int timeoutMs,
                  std::function<void(const QJsonObject &, const QString &)> done);
    // Source-contract validation (#145): only plain http/https stream
    // URLs and a small header allowlist ever reach the player.
    static bool safeStreamUrl(const QString &url);
    static QStringList safeStreamHeaders(const QJsonObject &headers);
    // Enabled plugin claiming this URL's host, if any.
    const Plugin *match(const QUrl &url) const;
    // Ask a plugin to resolve a link. Callback gets the contract JSON, or an error.
    void resolve(const Plugin &plugin, const QString &url, int qualityHeight,
                 std::function<void(const QJsonObject &, const QString &)> done);
    // Ask a source plugin to download one subtitle track itself:
    // {"action":"subtitle","url":...,"language":...,"auto":bool}. Some
    // sites (YouTube manual captions) answer a plain app fetch with an
    // empty body; the plugin's own downloader can still get the text.
    // Callback gets the subtitle text, or an error.
    // translated marks a kept auto-translated track (served directly
    // through its caption playlist); if that playlist comes back
    // empty the plugin may try once only and fail clearly. Dead
    // tlang-only entries are hidden before this point. Older plugins
    // ignore the field.
    void fetchSubtitle(const Plugin &plugin, const QString &url, const QString &language, bool autoGenerated,
                       std::function<void(const QString &, const QString &)> done, bool translated = false);
    // Enabled voice plugin for this language, if any. A plugin naming the
    // language wins over one claiming every language (empty "languages").
    const Plugin *voicePluginFor(const QString &lang) const;
    // Ask a voice plugin to speak text: {"action":"speak","text":...,"lang":base}.
    // Callback gets true only when the plugin answers {"ok":true}; any other
    // answer, a crash or a timeout is a failure the caller falls back from.
    void speak(const Plugin &plugin, const QString &text, const QString &lang,
               std::function<void(bool, const QString &)> done);
    // Enabled translate plugin for this language pair, if any. A plugin
    // naming both languages wins over one claiming every language.
    const Plugin *translatePluginFor(const QString &source, const QString &target) const;
    // Ask a translate plugin to translate text:
    // {"action":"translate","text":...,"source":...,"target":...}. Callback
    // gets the translation only when the plugin answers
    // {"ok":true,"text":...} with non-empty text; any other answer, a crash
    // or a timeout is a failure the caller reports plainly. No AI API
    // choice is passed: the add-on owns its provider/service choice.
    void translate(const Plugin &plugin, const QString &text, const QString &source, const QString &target,
                   std::function<void(const QString &, const QString &)> done);
    const Plugin *contextPlugin() const;
    // Enabled backup add-ons, in install order (#134).
    QList<Plugin> backupPlugins() const;
    const Plugin *backupPlugin(const QString &id) const;
    // Run one backup contract request. Callback gets the answer JSON
    // (ok true/false inside), or a plain error. Settings ride along
    // generically; a Google access token, when needed, is added by
    // BackupService for that one request only.
    void runBackup(const Plugin &plugin, const QJsonObject &request,
                   std::function<void(const QJsonObject &, const QString &)> done);
    // Enabled word-game add-ons, in install order (#135).
    QList<Plugin> gamePlugins() const;
    const Plugin *gamePlugin(const QString &id) const;
    // Run one word-game contract request. Re-looked up by id, so an
    // updated game is used without restarting and a removed/disabled
    // one fails plainly. Settings ride along generically.
    void runGame(const Plugin &plugin, const QJsonObject &request,
                 std::function<void(const QJsonObject &, const QString &)> done);
    // Enabled subtitle-search add-ons, in install order (#141). Each
    // subtitle service is its own add-on; core uses the first enabled
    // one and names it in the dialog, never a hardcoded service.
    QList<Plugin> subtitleSearchPlugins() const;
    const Plugin *subtitleSearchPlugin(const QString &id) const;
    // Run one subtitle-search contract request. Re-looked up by id, so
    // an updated add-on is used without restarting and a
    // removed/disabled one fails plainly. Settings ride along.
    void runSubtitleSearch(const Plugin &plugin, const QJsonObject &request, int timeoutMs,
                           std::function<void(const QJsonObject &, const QString &)> done);
    void explain(const Plugin &plugin, const QJsonObject &request,
                 std::function<void(const QString &, const QString &)> done);
    // Does a voice plugin's "languages" cover lang? Base codes are compared,
    // so "en" covers "en-US" and "pt-BR" covers "pt". Empty (or "*") covers all.
    static bool languageMatches(const QStringList &languages, const QString &lang);

    Q_INVOKABLE void refresh();
    // Install a .zip/.lpplugin package (or a plugin folder). Returns false + status on error.
    Q_INVOKABLE bool installFromFile(const QUrl &url);
    Q_INVOKABLE void removePlugin(const QString &id);
    Q_INVOKABLE void setEnabled(const QString &id, bool enabled);
    // Fetch the plugin's updateUrl, and if newer, download + verify + install it.
    Q_INVOKABLE void checkUpdate(const QString &id);
    Q_INVOKABLE void refreshRegistry();
    Q_INVOKABLE void installFromRegistry(const QString &key);
    // Generic per-add-on settings: stored values with schema defaults
    // applied. Password values are stored on this computer only, shown
    // masked, and never included in backup exports.
    QJsonObject pluginSettings(const Plugin &plugin) const;
    Q_INVOKABLE void setPluginSetting(const QString &id, const QString &key, const QVariant &value);
    // Schema validation, public for tests: drops unsafe/unknown fields.
    static QJsonArray validatedSettingsSchema(const QJsonValue &value);
    // Theme validation, public for tests: keeps only known colour tokens
    // with plain hex values and readable contrast, and a font file that
    // really sits inside pluginDir. Returns an empty object when there is
    // no usable variant. A bad colour or font is dropped on its own (the
    // built-in colour/font shows instead); it never fails the whole theme.
    static QJsonObject validatedTheme(const QJsonValue &value, const QString &pluginDir);
    // WCAG contrast ratio between two hex colours, public for tests.
    static double contrastRatio(const QString &a, const QString &b);

    static QString pluginsDir();
    // Python for add-ons (issue #113): a usable system Python always wins,
    // so nothing is downloaded when Python is already installed. The
    // Windows Store "python.exe" stub under WindowsApps is not a real
    // Python (it only opens the Store), so it never counts as installed.
    static bool isPythonStoreStub(const QString &path);
    static QString systemPython();
    // Where the one-time downloaded runtime lives (app data, not beside
    // the exe, so the app download itself does not grow).
    static QString downloadedPythonDir();
    static QString downloadedPythonPath();
    // Pinned official embeddable runtime (python.org), SHA-256 verified.
    static QString pythonDownloadUrl();
    static QString pythonDownloadSha256();
    static QString pythonVersion();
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
    // Load the active theme's font (if any) and make it the app font, or
    // restore the font LangPlayer started with. Called whenever the
    // installed set, the chosen theme, or its variant changes, so themes
    // apply, update, and fall back without restarting.
    void applyActiveThemeFont();
    QString m_appliedThemeFontKey;
    QString m_resolvedThemeFontFamily;
    QString m_defaultFontFamily;
    bool m_defaultFontCaptured = false;
    bool installPackage(const QByteArray &zipBytes, const QString &expectedSha256, QString *error);
    // Run one JSON request against a plugin. Callback gets the answer JSON,
    // or an error; the process is killed after timeoutMs.
    void runPlugin(const Plugin &plugin, const QJsonObject &request, int timeoutMs,
                   std::function<void(const QJsonObject &, const QString &)> done, bool announcePythonDownload = false);
    void runPluginWithProgram(const Plugin &plugin, const QJsonObject &request, int timeoutMs, const QString &program,
                              const QStringList &args, std::function<void(const QJsonObject &, const QString &)> done);
    // Resolve a Python interpreter for an add-on: system Python first,
    // then an already-downloaded runtime, and only then (Windows, or a
    // test override) download the pinned runtime once. Concurrent
    // callers share the one download. Callback gets the interpreter
    // path, or an empty path plus a plain error.
    void ensurePython(bool announce, std::function<void(const QString &, const QString &)> done);
    bool installDownloadedPython(const QByteArray &zipBytes, QString *error);
    QList<std::function<void(const QString &, const QString &)>> m_pythonWaiters;
    bool m_pythonDownloading = false;
    // {"action":"setup"} after install/update. Plain status only: whatever
    // the plugin reports, no tool names reach the user, and failure just
    // leaves setup to the first resolve.
    void runSetupAfterInstall(const Plugin &plugin, const QString &version);
    QList<Plugin> m_plugins;
    QVariantList m_registry;
    bool m_registryLoaded = false;
    QString m_status;
    bool m_busy = false;
};
