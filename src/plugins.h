#pragma once

#include "livestatus.h"

#include <QDateTime>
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
// "languages": ["en", ...]) speak one word. A voice add-on with
// downloadable per-language voices (issue #161) also answers
// {"action":"status"} with {"ok":true,"languages":[{code, name,
// sizeBytes, downloaded}]}, and {"action":"download"|"remove","lang":code}
// to fetch or delete one language voice when the user asks in
// Settings → Words. Speaking never downloads a voice: if
// the language voice is not downloaded, speak answers an error and the
// user is told where to download it. Translate plugins (manifest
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
    // Where add-on keys are kept, in plain words (#188): the OS
    // keychain when available, otherwise the settings file, said
    // plainly so the fallback is never mistaken for secure storage.
    Q_PROPERTY(QString secretStorageText READ secretStorageText NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY statusChanged)
    // The same message with its kind and percentage (livestatus.h), and
    // the add-on list's own one, for the status line in Settings.
    Q_PROPERTY(QVariantMap liveStatus READ liveStatus NOTIFY statusChanged)
    Q_PROPERTY(QVariantMap registryStatus READ registryStatus NOTIFY statusChanged)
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
    // Downloadable voice languages of the enabled voice add-on (#161):
    // [{pluginId, pluginName, code, name, sizeBytes, downloaded}], as
    // last reported by its {"action":"status"} answer. Empty until
    // refreshVoiceLanguages() has run (Settings does that when opened).
    Q_PROPERTY(QVariantList voiceLanguages READ voiceLanguages NOTIFY voiceLanguagesChanged)
    // A voice status/download/remove run is in flight, and its plain
    // status line for Settings → Words.
    Q_PROPERTY(bool voiceBusy READ voiceBusy NOTIFY voiceLanguagesChanged)
    Q_PROPERTY(QString voiceStatus READ voiceStatus NOTIFY voiceLanguagesChanged)
    // Remaining-downloads counter of the subtitle-search add-on
    // (#165): {pluginId, remaining, used, resetTimeUtc, known}, as
    // last reported by a download answer or quota refusal and kept
    // across restarts. known=false until the first download report;
    // a connection test cannot refresh it (the service only reports
    // the counter on download answers).
    Q_PROPERTY(QVariantMap subtitleQuota READ subtitleQuota NOTIFY subtitleQuotaChanged)
    Q_PROPERTY(bool subtitleTestBusy READ subtitleTestBusy NOTIFY subtitleQuotaChanged)
    Q_PROPERTY(QString subtitleTestStatus READ subtitleTestStatus NOTIFY subtitleQuotaChanged)
    // Generic capability/provider discovery (#227, #232): one group
    // per capability that has installed providers, for the preferred
    // add-on picker. [{capability, label, preferredId, providers:
    // [{id, name, type, category}]}]. Same shape with 1 or many.
    Q_PROPERTY(QVariantList providerGroups READ providerGroups NOTIFY changed)
    // Per-plugin state (#229, #227): voice catalogues and subtitle
    // quota/test keyed by plugin id, never one global slot.
    Q_PROPERTY(QVariantMap voiceCatalogues READ voiceCatalogues NOTIFY voiceLanguagesChanged)
    Q_PROPERTY(QVariantMap voiceStates READ voiceStates NOTIFY voiceStatesChanged)
    Q_PROPERTY(QVariantMap subtitleQuotas READ subtitleQuotas NOTIFY subtitleQuotaChanged)
    Q_PROPERTY(QVariantMap subtitleTestStates READ subtitleTestStates NOTIFY subtitleQuotaChanged)
    // Capability -> any enabled provider, for installed-only UI of
    // capabilities core has no named boolean for (#232).
    Q_PROPERTY(QVariantMap capabilities READ capabilities NOTIFY changed)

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
    // One batch of up to 10 lines through a batch-capable translate
    // add-on (issue #167): one provider call, so it gets a little
    // longer than one line before core falls back to one-by-one.
    static constexpr int kTranslateBatchTimeoutMs = 45000;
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
    // Voice language list / download / remove (#161). A voice download
    // is tens of megabytes on a slow connection, so it gets a generous
    // ten minutes; it only ever starts from the user's own tap in
    // Settings, never from speaking a word.
    static constexpr int kVoiceStatusTimeoutMs = 30000;
    static constexpr int kVoiceDownloadTimeoutMs = 600000;
    static constexpr int kVoiceRemoveTimeoutMs = 120000;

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
        // Translate add-ons (#167): manifest "batchTranslate": true means
        // the add-on answers {"action":"translateMany","texts":[...]}
        // with the same count/order. Absent/false keeps the old
        // one-line-at-a-time contract.
        bool batchTranslate = false;
        // Speech add-ons (#226): which engine contract it speaks,
        // "whisper" (per-chunk) or "tinyasr" (one session process).
        QString speechEngine;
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
        // Pluggable-core manifest extensions (#227-#235). All optional;
        // old manifests get defaults from their type for one release.
        // category: plain group for the Add-ons list ("subtitle", "ai",
        // "dictionary", "video", "games", "themes", "backup",
        // "translation", or a new word -> its own group, never Video).
        QString category;
        // capabilities: setup, quota, testConnection,
        // downloadableVoices, downloadableModels, authProvider,
        // batchTranslate, hideUndirectTranslated, pluginSubtitleDownload.
        QStringList capabilities;
        // Declared modes (ai-tutor chat/grammar/... or any type):
        // [{id, label}] validated; empty = the type's old defaults.
        QJsonArray modes;
        // Theme/game/etc. migration data declared by the add-on itself
        // instead of core id/name special cases (#235): this add-on
        // replaces those ids; a stored variant named by a key of
        // variantAliases now lives in the named add-on/variant;
        // retiredSettings keys are deleted from stored settings.
        QStringList replaces;
        QJsonObject variantAliases;
        QStringList retiredSettings;
        // Add-on-declared model/language catalogue (#228, #234):
        // validated [{id,label,sizeBytes,url,sha256,file,languages,
        // maxVersion}] core can render/download/verify generically.
        QJsonArray modelCatalogue;
        // Speech contract: "session" (one process, chunk lines) or
        // "chunk" (one process per chunk). Empty = by engine (legacy).
        QString sessionMode;
        // Source contract: lower runs first after the user's per-host
        // choice; retryClass permanent|transient|"" (answer errorCode
        // wins); subtitleCapabilities mirrors capabilities for sources.
        int priority = 0;
        QString retryClass;
        // Install policy (#234): true when installed through the
        // signed Pro download (marker written by core), or grandfathered
        // once for installs that predate the marker. Manual folder
        // copies are unsigned and do not run in production builds.
        bool signedInstall = false;
        bool policyBlocked = false;
        // Catalog flags (#255), generic for any add-on: free = runs
        // without Pro, hidden = no Add-ons/Settings list row,
        // autoInstall = install/update after login. Written by core
        // into the signed-install marker from the server answer;
        // never read from the add-on's own manifest.
        bool freeAddon = false;
        bool hidden = false;
        bool autoInstall = false;
    };

    // No default parent: QML must use create() below, so QML and C++ share one instance.
    explicit Plugins(QObject *parent);
    static Plugins *instance();
    static Plugins *create(QQmlEngine *, QJSEngine *);

    QVariantList plugins() const;
    QVariantList registry() const;
    bool registryLoaded() const { return m_registryLoaded; }
    QString status() const { return m_live.text; }
    QVariantMap liveStatus() const { return m_live.toMap(); }
    QVariantMap registryStatus() const { return m_registryLive.toMap(); }
    QString secretStorageText() const;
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
    QVariantList voiceLanguages() const { return m_voiceLanguages; }
    bool voiceBusy() const { return m_voiceBusy; }
    QString voiceStatus() const { return m_voiceStatus; }
    // Enabled add-ons of one type, install order. Each provider/service
    // is its own add-on; core never combines providers (#145-#149).
    // Enabled add-ons of one type in provider order: the user's
    // preferred provider for that capability first, then install
    // order. With no preference this is exactly the old order, so
    // single-plugin behaviour is unchanged (#227).
    QList<Plugin> pluginsOfType(const QString &type) const;
    const Plugin *pluginOfType(const QString &type, const QString &id) const;
    // Generic discovery: enabled providers for a capability key
    // (a type, "source:<host>", "translate:<from>><to>",
    // "dictionary:<lang>><native>", "word-game:<kind>"), preferred
    // first. Labels always come from the manifest name.
    QList<Plugin> providersFor(const QString &capability) const;
    QVariantList providerGroups() const;
    QVariantMap capabilities() const;
    bool capabilityAvailable(const QString &capability) const;
    Q_INVOKABLE QString preferredProvider(const QString &capability) const;
    Q_INVOKABLE void setPreferredProvider(const QString &capability, const QString &pluginId);
    static bool hasCapability(const Plugin &plugin, const QString &capability);
    // Category for grouping/filtering; unknown types are "other",
    // never silently Video sources (#232).
    static QString categoryOf(const QString &type, const QString &kind, const QString &declared);
    // Plain-settings: which Settings section owns this add-on (type wins).
    Q_INVOKABLE QString settingsSectionFor(const QString &type, const QString &category = QString()) const;
    // Add-ons tab group label; same rules as settingsSectionFor (#plain-settings).
    Q_INVOKABLE QString addonCatalogGroup(const QString &type, const QString &category = QString()) const;
    // Install policy (#234), public for tests: may an unsigned manual
    // folder copy run? Production: no. Dev build: yes. The explicit
    // dev override only counts outside production.
    static bool unsignedMayRun(bool production, bool devOverride);
    // Settings schema v2 validation of one stored value (#233):
    // returns the value to store/use, or an invalid QVariant to reject.
    static QVariant validatedSettingValue(const QJsonObject &field, const QVariant &value);
    // Generic model catalogue validation (#228/#234), public for tests.
    static QJsonArray validatedModelCatalogue(const QJsonValue &value);
    // Order providers: preferred id first, then priority, then the
    // given (install) order. Public for two-of-a-type tests (#238).
    static QList<Plugin> orderedProviders(QList<Plugin> providers, const QString &preferredId);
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
    // The enabled voice add-on Settings manages voices for (the first
    // one, install order), or nullptr. Speaking prefers a language
    // match (voicePluginFor) and falls back to this one, so a chosen
    // Downloaded voice that is not downloaded yet answers its plain error
    // instead of silently using another voice (#161).
    const Plugin *voicePlugin() const;
    // Ask the voice add-on which language voices it offers and which
    // are downloaded: {"action":"status"}. Updates voiceLanguages,
    // voiceBusy and voiceStatus; a no-op while a voice run is busy or
    // no voice add-on is enabled (the list is then cleared).
    // Per-plugin catalogue/state (#229). The no-id forms act on the
    // preferred/first voice add-on, as before.
    QVariantMap voiceCatalogues() const;
    QVariantMap voiceStates() const;
    Q_INVOKABLE QVariantList voiceCatalogue(const QString &pluginId) const;
    Q_INVOKABLE void refreshVoiceLanguages(const QString &pluginId = QString());
    // Download or remove one language voice at the user's request:
    // {"action":"download"|"remove","lang":code}. The list refreshes
    // afterwards either way, so Settings always shows the real state.
    Q_INVOKABLE void downloadVoice(const QString &lang, const QString &pluginId = QString());
    Q_INVOKABLE void removeVoice(const QString &lang, const QString &pluginId = QString());
    // Status-answer validation, public for tests: keeps only sane
    // {code, name, sizeBytes, downloaded} rows, capped and deduped.
    // Size of the biggest ".part" file under dir written since then, or
    // -1. Public for tests.
    static qint64 partialDownloadBytes(const QString &dir, const QDateTime &since);
    static QVariantList validatedVoiceLanguages(const QJsonObject &answer, const QString &pluginId,
                                                const QString &pluginName);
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
    // Batch form (#167), only for add-ons declaring "batchTranslate":
    // {"action":"translateMany","texts":[...],"source":...,"target":...}
    // answered by {"ok":true,"texts":[...]} with exactly the same
    // count/order, every entry non-empty and capped. Any other answer
    // is an error and the caller falls back to one line at a time.
    void translateMany(const Plugin &plugin, const QStringList &texts, const QString &source, const QString &target,
                       std::function<void(const QStringList &, const QString &)> done);
    // Batch-answer validation, public for tests.
    static QStringList validatedBatchTranslations(const QJsonObject &answer, qsizetype expectedCount);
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
    QVariantMap subtitleQuota() const;
    QVariantMap subtitleQuotas() const;
    QVariantMap subtitleTestStates() const;
    bool subtitleTestBusy() const;
    QString subtitleTestStatus() const;
    // Settings -> Subtitles "Check connection" (#165): asks the
    // subtitle-search add-on to check its service and key without
    // using a download; the plain result lands in subtitleTestStatus.
    Q_INVOKABLE void testSubtitleSearch(const QString &id);
    // Quota-answer validation, public for tests: keeps only a sane
    // {remaining, used, resetTimeUtc} counter, capped.
    static QVariantMap validatedSubtitleQuota(const QJsonObject &answer, const QString &pluginId);
    void explain(const Plugin &plugin, const QJsonObject &request,
                 std::function<void(const QString &, const QString &)> done);
    // Does a voice plugin's "languages" cover lang? Base codes are compared,
    // so "en" covers "en-US" and "pt-BR" covers "pt". Empty (or "*") covers all.
    static bool languageMatches(const QStringList &languages, const QString &lang);

    Q_INVOKABLE void refresh();
    // Test fixture only (not QML): install-from-file was removed for
    // users; Pro add-ons install from the private signed download.
    bool installFromFileForTesting(const QUrl &url);
    Q_INVOKABLE void removePlugin(const QString &id);
    Q_INVOKABLE void setEnabled(const QString &id, bool enabled);
    // Fetch the plugin's updateUrl, and if newer, download + verify + install it.
    Q_INVOKABLE void checkUpdate(const QString &id);
    Q_INVOKABLE void refreshRegistry();
    Q_INVOKABLE void installFromRegistry(const QString &key);
    // Catalog flags (#255): may this add-on run on this account?
    // Pro runs everything; a free-flagged add-on also runs signed-in
    // Free. Public for tests.
    bool addonAllowed(const Plugin &plugin) const;
    static bool catalogFlagsAllow(bool proActive, bool freeAddon)
    {
        return proActive || freeAddon;
    }
    // Install/update every autoInstall registry entry (after login).
    Q_INVOKABLE void ensureAutoInstallAddons();
    // Generic per-add-on settings: stored values with schema defaults
    // applied. Password values go to the OS keychain when available
    // (plain settings-file fallback otherwise, #188), are shown
    // masked, and are never included in backup exports.
    QJsonObject pluginSettings(const Plugin &plugin) const;
    Q_INVOKABLE void setPluginSetting(const QString &id, const QString &key, const QVariant &value);
    // Settings schema v2 dynamic options (#233): ask the add-on
    // {"action":"options","key":...} and merge its validated answer
    // into that field's options in plugins(). No-op for other fields.
    Q_INVOKABLE void refreshSettingOptions(const QString &id, const QString &key);
    // Generic model-catalogue installer (#234): download one declared
    // catalogue item of any add-on (HTTPS + SHA-256 verified, streamed)
    // into plugin-data/<id>/models/, or remove it. Status rides the
    // normal add-on status line. Speech/voice keep their own richer
    // flows; this is the shared contract for everything else.
    Q_INVOKABLE void downloadCatalogueItem(const QString &pluginId, const QString &itemId);
    Q_INVOKABLE void removeCatalogueItem(const QString &pluginId, const QString &itemId);
    Q_INVOKABLE bool catalogueItemInstalled(const QString &pluginId, const QString &itemId) const;
    static QString catalogueItemPath(const QString &pluginId, const QJsonObject &item);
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
    // Enabled speech add-ons (#226): Whisper and TinyASR can both be
    // installed; the user picks one in Generate subtitles / Settings.
    struct SpeechPluginInfo {
        QString id;
        QString name;
        QString engine;      // manifest speechEngine, legacy "whisper"/"tinyasr"
        QString path;        // executable (manifest entry)
        QString sessionMode; // "session" | "chunk"
        QJsonArray modelCatalogue;
        QStringList capabilities;
    };
    QList<SpeechPluginInfo> speechPlugins() const;
    Q_INVOKABLE bool speechPluginInstalled() const;
    // Host pattern match: exact, or "*.example.com" for subdomains.
    static bool hostMatches(const QString &pattern, const QString &host);

signals:
    void changed();
    void statusChanged();
    void voiceLanguagesChanged();
    // Apart from the list, so a new percentage does not rebuild its rows.
    void voiceStatesChanged();
    void subtitleQuotaChanged();

private:
    void setStatus(const QString &text, LiveStatus::Kind kind = LiveStatus::Kind::Done);
    // Puts download progress on the current status.
    std::function<void(qint64, qint64)> progressReporter(qint64 expected = 0);
    static QVariantMap liveState(const QString &text, LiveStatus::Kind kind);
    void watchVoiceDownload(const Plugin &plugin, qint64 sizeBytes);
    void setVoiceState(bool busy, const QString &status);
    void setVoiceStateFor(const QString &pluginId, const QString &status, LiveStatus::Kind kind);
    // Status run that keeps a just-finished download/remove message on
    // screen instead of replacing it with "Checking…".
    void refreshVoiceLanguagesKeeping(const QString &statusAfter, LiveStatus::Kind kindAfter,
                                      const QString &pluginId = QString());
    void changeVoice(const QString &lang, bool download, const QString &pluginId = QString());
    // Issue #162: Tokyo Night / Catppuccin no longer carry a Glass
    // variant; Glass is its own theme add-on. If the active theme is
    // one of those, its stored variant is "glass", and that variant is
    // gone, move to the Glass theme when it is installed and switched
    // on, otherwise reset the variant to the theme's first variant.
    // Runs inside refresh(), so an update, install, enable, disable or
    // remove all migrate without restarting.
    void migrateGlassVariant();
    // Load the active theme's font (if any) and make it the app font, or
    // restore the font LangPlayer started with. Called whenever the
    // installed set, the chosen theme, or its variant changes, so themes
    // apply, update, and fall back without restarting.
    void applyActiveThemeFont();
    QString m_appliedThemeFontKey;
    QString m_resolvedThemeFontFamily;
    QString m_defaultFontFamily;
    bool m_defaultFontCaptured = false;
    // Install a package file already on disk (downloaded streamed to a
    // partial file, or chosen by the user), extracting it streamed so
    // neither the zip nor its contents are held whole in memory
    // (#185). downloadedSha256 is the hash computed while downloading.
    bool installPackageFile(const QString &path, const QString &downloadedSha256, const QString &expectedSha256,
                            QString *error, bool requireChecksum = false,
                            const QJsonObject &catalogFlags = {});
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
    bool installDownloadedPython(const QString &path, const QString &downloadedSha256, QString *error);
    QList<std::function<void(const QString &, const QString &)>> m_pythonWaiters;
    bool m_pythonDownloading = false;
    // The last one-time download for add-ons failed. Setup shows that
    // message as it is; checked by this flag, not by the message text.
    bool m_pythonDownloadFailed = false;
    // {"action":"setup"} after install/update. Plain status only: whatever
    // the plugin reports, no tool names reach the user, and failure just
    // leaves setup to the first resolve.
    void runSetupAfterInstall(const Plugin &plugin, const QString &version);
    QList<Plugin> m_plugins;
    // Auto-install (#255): ids already tried this run, so login /
    // registry refreshes never loop downloads. A failure retries on
    // the next app start or sign-in.
    QStringList m_autoInstallTried;
    bool m_autoInstallBusy = false;
    void installAutoEntry(const QVariantMap &entry);
    QVariantList m_registry;
    bool m_registryLoaded = false;
    LiveStatus m_live;
    LiveStatus m_registryLive;
    bool m_busy = false;
    QVariantList m_voiceLanguages;
    bool m_voiceBusy = false;
    QString m_voiceStatus;
    // Per-plugin voice catalogue/state (#229); the singular members
    // above mirror the preferred/first voice add-on for old bindings.
    QMap<QString, QVariantList> m_voiceCatalogues;
    QMap<QString, QVariantMap> m_voiceStates;
    QMap<QString, QVariantMap> m_subtitleQuotas;
    QMap<QString, QVariantMap> m_subtitleTestStates;
    // Dynamic settings options by "pluginId/key" (#233).
    QMap<QString, QJsonArray> m_dynamicOptions;
    void noteSubtitleQuota(const QString &pluginId, const QJsonObject &answer);
    void loadSubtitleQuota();
};
