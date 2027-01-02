#include "plugins.h"

#include "addonprocess.h"
#include "apppaths.h"
#include "appsettings.h"
#include "archive.h"
#include "envgate.h"
#include "network.h"
#include "proservice.h"
#include "secretstore.h"
#include "streamdownload.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QtMath>
#include <QUuid>

#include <algorithm>

namespace {
Plugins *g_instance = nullptr;
constexpr int kApiVersion = 1;
constexpr qint64 kMaxOutputBytes = 8 * 1024 * 1024;
// stderr is drained while the add-on runs (#184): the first chunk is
// kept for the plain failure detail, the rest is discarded, and an
// add-on flooding past the same hard cap as stdout is killed.
constexpr qint64 kMaxStderrBytes = 8 * 1024 * 1024;
constexpr qint64 kKeptStderrBytes = 64 * 1024;
constexpr qint64 kMaxPackageBytes = 64 * 1024 * 1024;
// latest.json / registry metadata is small; cap it so a hostile or
// broken server cannot stream unbounded JSON into memory.
constexpr qint64 kMaxMetadataBytes = 4 * 1024 * 1024;

bool proActive()
{
    return ProService::instance()->isActive();
}

QJsonObject flagsObject(bool freeAddon, bool hidden, bool autoInstall)
{
    return {{QStringLiteral("free"), freeAddon},
            {QStringLiteral("hidden"), hidden},
            {QStringLiteral("autoInstall"), autoInstall}};
}

// Capability defaults for manifests written before capabilities existed
// (#232): one release of type-based defaults, then the manifest word
// is the contract. A manifest that declares capabilities at all is
// taken at its word (plus auth/batch facts it also declares).
QStringList defaultCapabilities(const QString &type, const QString &auth, bool batchTranslate)
{
    QStringList caps;
    const auto add = [&caps](const char *cap) { caps << QString::fromLatin1(cap); };
    if (type == QStringLiteral("source") || type == QStringLiteral("voice") || type == QStringLiteral("translate") ||
        type == QStringLiteral("context") || type == QStringLiteral("backup") || type == QStringLiteral("word-game") ||
        type == QStringLiteral("subtitle-search"))
        add("setup");
    if (type == QStringLiteral("voice"))
        add("downloadableVoices");
    if (type == QStringLiteral("speech"))
        add("downloadableModels");
    if (type == QStringLiteral("subtitle-search")) {
        add("quota");
        add("testConnection");
    }
    if (!auth.isEmpty())
        add("authProvider");
    if (batchTranslate)
        add("batchTranslate");
    return caps;
}

// Published manifests also spell these abilities another way (#253).
// Core keeps one word for each, so no other check needs to know both.
QStringList normalizedCapabilities(const QStringList &declared)
{
    static const QHash<QString, QString> aliases = {
        {QStringLiteral("voice-catalogue"), QStringLiteral("downloadableVoices")},
        {QStringLiteral("model-catalogue"), QStringLiteral("downloadableModels")}};
    QStringList out;
    for (const QString &capability : declared)
        out << aliases.value(capability, capability);
    out.removeDuplicates();
    return out;
}

QString settingsSectionKey(const QString &type)
{
    // Type wins over category when placing an add-on in Settings (#plain-settings).
    const QString t = type.trimmed().toLower();
    if (t == QLatin1String("translate"))
        return QStringLiteral("languages");
    if (t == QLatin1String("speech") || t == QLatin1String("subtitle-search") ||
        t.startsWith(QStringLiteral("subtitle")))
        return QStringLiteral("subtitles");
    if (t == QLatin1String("source") || t == QLatin1String("podcast"))
        return QStringLiteral("watching");
    if (t == QLatin1String("dictionary") || t == QLatin1String("dictionary-pack") || t == QLatin1String("voice") ||
        t == QLatin1String("context"))
        return QStringLiteral("words");
    if (t == QLatin1String("word-game") || t == QLatin1String("ai-tutor"))
        return QStringLiteral("practice");
    if (t == QLatin1String("theme"))
        return QStringLiteral("look");
    if (t == QLatin1String("backup"))
        return QStringLiteral("backup");
    return QStringLiteral("other");
}

QString defaultCategory(const QString &type, const QString &kind)
{
    const QString t = type.isEmpty() ? kind : type;
    if (t == QStringLiteral("theme"))
        return QStringLiteral("themes");
    if (t == QStringLiteral("speech") || t == QStringLiteral("subtitle-search") ||
        t.startsWith(QStringLiteral("subtitle")))
        return QStringLiteral("subtitle");
    if (t == QStringLiteral("word-game"))
        return QStringLiteral("games");
    if (t == QStringLiteral("backup"))
        return QStringLiteral("backup");
    if (t == QStringLiteral("context") || t == QStringLiteral("ai-tutor") || t == QStringLiteral("voice"))
        return QStringLiteral("ai");
    if (t == QStringLiteral("translate"))
        return QStringLiteral("translation");
    if (t == QStringLiteral("dictionary") || t == QStringLiteral("dictionary-pack"))
        return QStringLiteral("dictionary");
    if (t == QStringLiteral("podcast") || t == QStringLiteral("source"))
        return QStringLiteral("video");
    return QStringLiteral("other");
}

// Language match strength (#227/#229): exact full locale beats base
// language beats claim-all; -1 = does not cover the language.
int languageScore(const QStringList &languages, const QString &lang)
{
    const QString wanted = lang.trimmed().toLower().replace(u'_', u'-');
    if (wanted.isEmpty())
        return -1;
    if (languages.isEmpty())
        return 0;
    int best = -1;
    for (const QString &code : languages) {
        const QString c = code.trimmed().toLower().replace(u'_', u'-');
        if (c == u"*")
            best = qMax(best, 0);
        else if (c == wanted)
            best = qMax(best, 3);
        else if (c.section(u'-', 0, 0) == wanted.section(u'-', 0, 0))
            best = qMax(best, c.contains(u'-') && wanted.contains(u'-') ? 2 : 1);
    }
    return best;
}

void capMetadataReply(QNetworkReply *reply)
{
    QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 got, qint64) {
        if (got > kMaxMetadataBytes)
            reply->abort();
    });
}

// Partial downloads live beside the installed add-ons (real disk, not
// a possibly RAM-backed temp folder) and are removed on every outcome.
QString partialDownloadPath()
{
    return QDir(Plugins::pluginsDir())
        .filePath(QStringLiteral(".download-") + QUuid::createUuid().toString(QUuid::WithoutBraces) +
                  QStringLiteral(".part"));
}

QStringList jsonStrings(const QJsonArray &array)
{
    QStringList out;
    for (const QJsonValue &v : array)
        if (!v.toString().isEmpty())
            out << v.toString();
    return out;
}

bool versionNewer(const QString &candidate, const QString &current)
{
    const QStringList a = candidate.split(u'.');
    const QStringList b = current.split(u'.');
    for (int i = 0; i < qMax(a.size(), b.size()); ++i) {
        const int x = i < a.size() ? a[i].toInt() : 0;
        const int y = i < b.size() ? b[i].toInt() : 0;
        if (x != y)
            return x > y;
    }
    return false;
}

bool safePluginId(const QString &id)
{
    static const QRegularExpression idRe(QStringLiteral("^[a-z0-9][a-z0-9._-]*$"));
    return idRe.match(id).hasMatch() && !id.contains(QStringLiteral(".."));
}

bool safeEntryFile(const QString &entry)
{
    if (entry.isEmpty() || entry.startsWith(u'/') || entry.contains(u'\\'))
        return false;
    const QString clean = QDir::cleanPath(entry);
    return clean != u"." && clean != u".." && !clean.startsWith(QStringLiteral("../"));
}

// Theme colour tokens core knows (qml/Theme.qml). A theme may set any of
// these and nothing else: no layout, shape, radius, or icon names exist
// in the contract, so a theme cannot change them (#150).
const QStringList &themeColorTokens()
{
    static const QStringList tokens = {QStringLiteral("bg"),
                                       QStringLiteral("panel"),
                                       QStringLiteral("panel2"),
                                       QStringLiteral("raised"),
                                       QStringLiteral("border"),
                                       QStringLiteral("cyan"),
                                       QStringLiteral("green"),
                                       QStringLiteral("accent"),
                                       QStringLiteral("amber"),
                                       QStringLiteral("red"),
                                       QStringLiteral("text"),
                                       QStringLiteral("muted"),
                                       QStringLiteral("activeRow"),
                                       QStringLiteral("overlayText"),
                                       QStringLiteral("overlayMuted"),
                                       QStringLiteral("cueSegment"),
                                       QStringLiteral("cueActive"),
                                       QStringLiteral("hoverWash"),
                                       QStringLiteral("glass"),
                                       QStringLiteral("glassStrong"),
                                       QStringLiteral("cinemaPill"),
                                       QStringLiteral("translation"),
                                       QStringLiteral("translationOverlay"),
                                       QStringLiteral("tooltipBg"),
                                       QStringLiteral("tooltipText")};
    return tokens;
}

bool isHexColor(const QString &value, bool opaqueOnly)
{
    static const QRegularExpression opaque(QStringLiteral("^#[0-9a-fA-F]{6}$"));
    static const QRegularExpression withAlpha(QStringLiteral("^#[0-9a-fA-F]{8}$"));
    return opaque.match(value).hasMatch() || (!opaqueOnly && withAlpha.match(value).hasMatch());
}

double relativeLuminance(const QString &hex)
{
    QString digits = hex.mid(1);
    if (digits.size() == 8)
        digits = digits.mid(2);
    if (digits.size() != 6)
        return 0.0;
    const auto channel = [&digits](int at) {
        const double c = digits.mid(at, 2).toInt(nullptr, 16) / 255.0;
        return c <= 0.03928 ? c / 12.92 : qPow((c + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(0) + 0.7152 * channel(2) + 0.0722 * channel(4);
}

// Alpha-composite a #AARRGGBB colour over an opaque background, so a
// glass variant's translucent surfaces can be contrast-checked as the
// reader actually sees them, not as their raw tint.
QString compositeOver(const QString &front, const QString &back)
{
    auto channels = [](const QString &hex, int *alpha) {
        QString digits = hex.mid(1);
        *alpha = 255;
        if (digits.size() == 8) {
            *alpha = digits.left(2).toInt(nullptr, 16);
            digits = digits.mid(2);
        }
        return QList<int>{digits.mid(0, 2).toInt(nullptr, 16), digits.mid(2, 2).toInt(nullptr, 16),
                          digits.mid(4, 2).toInt(nullptr, 16)};
    };
    int alpha = 255, backAlpha = 255;
    const QList<int> f = channels(front, &alpha);
    const QList<int> b = channels(back, &backAlpha);
    QString out = QStringLiteral("#");
    for (int i = 0; i < 3; ++i)
        out += QStringLiteral("%1").arg(qRound(f[i] * alpha / 255.0 + b[i] * (255 - alpha) / 255.0), 2, 16,
                                        QLatin1Char('0'));
    return out;
}

int alphaOf(const QString &hex)
{
    return hex.size() == 9 ? hex.mid(1, 2).toInt(nullptr, 16) : 255;
}

// A theme package is data only. Anything that could run, render markup,
// or replace an icon is refused, so installing a theme can never add
// code or pictures to LangPlayer (#150).
bool themePackageFileAllowed(const QString &relative)
{
    const QString name = QFileInfo(relative).fileName().toLower();
    const QString suffix = QFileInfo(relative).suffix().toLower();
    if (relative == QStringLiteral("plugin.json") || relative == QStringLiteral(".langplayer-signed.json"))
        return true;
    if (suffix == QStringLiteral("ttf") || suffix == QStringLiteral("otf") || suffix == QStringLiteral("md") ||
        suffix == QStringLiteral("txt"))
        return true;
    return name.startsWith(QStringLiteral("license")) || name.startsWith(QStringLiteral("licence")) ||
           name.startsWith(QStringLiteral("copying")) || name.startsWith(QStringLiteral("notice")) ||
           name.startsWith(QStringLiteral("readme")) || name.startsWith(QStringLiteral("changelog"));
}

bool themeDirHasDisallowedFile(const QString &dir)
{
    int seen = 0;
    QList<QString> stack{dir};
    while (!stack.isEmpty()) {
        const QDir current(stack.takeLast());
        for (const QFileInfo &info : current.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (++seen > 64)
                return true;
            if (info.isDir()) {
                if (info.isSymLink())
                    return true;
                stack << info.filePath();
            } else if (!themePackageFileAllowed(QDir(dir).relativeFilePath(info.filePath()))) {
                return true;
            }
        }
    }
    return false;
}

// Pinned official embeddable Python for Windows add-ons (issue #113).
// Downloaded only on first Python add-on use and only when no usable
// system Python exists, so the app download itself does not grow.
// Bump version + SHA-256 together, from python.org only.
constexpr auto kPythonVersion = "3.13.17";
constexpr auto kPythonArchiveSha256 = "9e35319bffedab8b36ad44d8f377cb4f1733bcec257a0b6d04d94f01486ddb38";
constexpr qint64 kMaxPythonBytes = 64 * 1024 * 1024;
} // namespace

Plugins::Plugins(QObject *parent)
    : QObject(parent)
{
    // Choosing a theme (or Default) in Settings applies at once.
    connect(AppSettings::instance(), &AppSettings::activeThemeIdChanged, this, [this] {
        applyActiveThemeFont();
        emit changed();
    });
    // Pro starting/ending pauses or resumes every add-on at once:
    // feature UI, the active theme and downloaded-voice list follow.
    connect(ProService::instance(), &ProService::changed, this, [this] {
        if (!voiceAvailable() && !m_voiceBusy && !m_voiceLanguages.isEmpty()) {
            m_voiceLanguages.clear();
            m_voiceStatus.clear();
            emit voiceLanguagesChanged();
        }
        applyActiveThemeFont();
        emit changed();
    });
    connect(AppSettings::instance(), &AppSettings::preferredProvidersChanged, this, &Plugins::changed);
    // Auto-install add-ons (#255): after login, once the registry is
    // known. Sign-out clears the tried list so the next sign-in
    // retries a failed download.
    connect(ProService::instance(), &ProService::changed, this, [this] {
        if (!ProService::instance()->signedIn()) {
            m_autoInstallTried.clear();
            return;
        }
        if (m_registryLoaded)
            ensureAutoInstallAddons();
        else
            refreshRegistry();
    });
    loadSubtitleQuota();
    refresh();
}

Plugins *Plugins::instance()
{
    if (!g_instance)
        g_instance = new Plugins(QCoreApplication::instance());
    return g_instance;
}

Plugins *Plugins::create(QQmlEngine *, QJSEngine *)
{
    Plugins *plugins = instance();
    QQmlEngine::setObjectOwnership(plugins, QQmlEngine::CppOwnership);
    return plugins;
}

QString Plugins::pluginsDir()
{
    const QString override = EnvGate::devEnv("LANGPLAYER_PLUGIN_DIR");
    return override.isEmpty() ? AppPaths::dataDir() + QStringLiteral("/plugins") : override;
}

QString Plugins::pythonVersion()
{
    return QString::fromLatin1(kPythonVersion);
}

QString Plugins::pythonDownloadUrl()
{
    // Test override only; the shipped default is the official python.org
    // archive below and is always HTTPS.
    const QString override = EnvGate::devEnv("LANGPLAYER_PYTHON_DOWNLOAD_URL");
    if (!override.isEmpty())
        return override;
    return QStringLiteral("https://www.python.org/ftp/python/%1/python-%1-embed-amd64.zip").arg(pythonVersion());
}

QString Plugins::pythonDownloadSha256()
{
    const QString override = EnvGate::devEnv("LANGPLAYER_PYTHON_DOWNLOAD_SHA256");
    return override.isEmpty() ? QString::fromLatin1(kPythonArchiveSha256) : override;
}

bool Plugins::isPythonStoreStub(const QString &path)
{
    // Windows ships a python.exe/python3.exe stub under
    // %LOCALAPPDATA%\Microsoft\WindowsApps that only opens the Microsoft
    // Store. It is on PATH on a PC with no Python, so it must never
    // count as "Python already installed".
    QString normalized = QDir::fromNativeSeparators(path).toLower();
    normalized.replace(u'\\', u'/');
    return normalized.contains(QStringLiteral("/microsoft/windowsapps/"));
}

QString Plugins::systemPython()
{
    // Test override: a path to use, or "none" to simulate a computer
    // with no Python installed (the Windows case in issue #113).
    const QString override = EnvGate::devEnv("LANGPLAYER_SYSTEM_PYTHON");
    if (!override.isEmpty())
        return override == QStringLiteral("none") ? QString() : override;
    for (const QString &name : {QStringLiteral("python3"), QStringLiteral("python"), QStringLiteral("py")}) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty() && !isPythonStoreStub(found))
            return found;
    }
    return {};
}

QString Plugins::downloadedPythonDir()
{
    const QString override = EnvGate::devEnv("LANGPLAYER_PYTHON_DIR");
    return override.isEmpty() ? AppPaths::dataDir() + QStringLiteral("/python/") + pythonVersion() : override;
}

QString Plugins::downloadedPythonPath()
{
    const QString exe = QDir(downloadedPythonDir()).filePath(QStringLiteral("python.exe"));
    return QFileInfo::exists(exe) ? exe : QString();
}

bool Plugins::addonAllowed(const Plugin &plugin) const
{
    return catalogFlagsAllow(proActive(), plugin.freeAddon);
}

QString Plugins::speechPluginPath()
{
    const QString override = EnvGate::devEnv("LANGPLAYER_WHISPER_PLUGIN");
    if (!override.isEmpty() && QFileInfo::exists(override))
        return override;
    const QString exe =
#ifdef Q_OS_WIN
        QStringLiteral("langplayer-whisper-plugin.exe");
#else
        QStringLiteral("langplayer-whisper-plugin");
#endif
    const QStringList candidates = {
        QDir(pluginsDir()).filePath(QStringLiteral("whisper/") + exe),
        QDir(QCoreApplication::applicationDirPath()).filePath(exe),
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("plugins/whisper/") + exe),
    };
    for (const QString &c : candidates)
        if (QFileInfo::exists(c))
            return c;
    return {};
}

bool Plugins::speechPluginInstalled() const
{
    return speechAvailable();
}

bool Plugins::translationAvailable() const
{
    return capabilityAvailable(QStringLiteral("translate"));
}

bool Plugins::contextAvailable() const
{
    return contextPlugin() != nullptr;
}

bool Plugins::voiceAvailable() const
{
    return capabilityAvailable(QStringLiteral("voice"));
}

QList<Plugins::SpeechPluginInfo> Plugins::speechPlugins() const
{
    // Manifest entry is the contract (#228): any enabled speech add-on
    // whose entry file exists, preferred first. The legacy beside-app
    // Whisper binary (no manifest) still counts when no Whisper
    // manifest is installed, and legacy models/whisper/ is dual-read
    // by AsrEngine, so existing users never re-download.
    QList<SpeechPluginInfo> out;
    bool hasWhisperManifest = false;
    const QString preferred = preferredProvider(QStringLiteral("speech"));
    QList<Plugin> speech;
    for (const Plugin &p : m_plugins) {
        if (p.type != QStringLiteral("speech"))
            continue;
        if (p.speechEngine == QStringLiteral("whisper"))
            hasWhisperManifest = true;
        if (p.enabled && !p.policyBlocked && addonAllowed(p))
            speech << p;
    }
    speech = orderedProviders(speech, preferred.isEmpty() ? AppSettings::instance()->asrPluginId() : preferred);
    for (const Plugin &p : speech) {
        QString path = QDir(p.dir).filePath(p.entryFile);
#ifdef Q_OS_WIN
        if (!QFileInfo::exists(path) && QFileInfo::exists(path + QStringLiteral(".exe")))
            path += QStringLiteral(".exe");
#endif
        // Dev/test binary override, gated out of production (#236).
        const QString override = EnvGate::devEnv(
            p.speechEngine == QStringLiteral("tinyasr") ? "LANGPLAYER_TINYASR_PLUGIN" : "LANGPLAYER_WHISPER_PLUGIN");
        if (!override.isEmpty() && QFileInfo::exists(override))
            path = override;
        if (QFileInfo::exists(path))
            out << SpeechPluginInfo{p.id,          p.name,           p.speechEngine, path,
                                    p.sessionMode, p.modelCatalogue, p.capabilities};
    }
    // Dev/test override with no manifest installed yet (never production).
    const QString tinyOverride = EnvGate::devEnv("LANGPLAYER_TINYASR_PLUGIN");
    if (!tinyOverride.isEmpty() && QFileInfo::exists(tinyOverride) &&
        std::none_of(out.cbegin(), out.cend(),
                     [](const SpeechPluginInfo &i) { return i.engine == QStringLiteral("tinyasr"); }))
        out << SpeechPluginInfo{QStringLiteral("tinyasr"),
                                QStringLiteral("Make subtitles (TinyASR)"),
                                QStringLiteral("tinyasr"),
                                tinyOverride,
                                QStringLiteral("session"),
                                {},
                                {}};
    if (!hasWhisperManifest && proActive()) {
        const QString legacy = speechPluginPath();
        if (!legacy.isEmpty() && std::none_of(out.cbegin(), out.cend(), [](const SpeechPluginInfo &i) {
                return i.engine == QStringLiteral("whisper");
            }))
            out << SpeechPluginInfo{QStringLiteral("whisper"),
                                    QStringLiteral("Speech add-on (Whisper)"),
                                    QStringLiteral("whisper"),
                                    legacy,
                                    QStringLiteral("chunk"),
                                    {},
                                    {}};
    }
    return out;
}

bool Plugins::speechAvailable() const
{
    return !speechPlugins().isEmpty();
}

bool Plugins::backupAvailable() const
{
    return capabilityAvailable(QStringLiteral("backup"));
}

QList<Plugins::Plugin> Plugins::backupPlugins() const
{
    return pluginsOfType(QStringLiteral("backup"));
}

const Plugins::Plugin *Plugins::backupPlugin(const QString &id) const
{
    for (const Plugin &p : m_plugins)
        if (p.enabled && addonAllowed(p) && p.type == QStringLiteral("backup") && p.id == id)
            return &p;
    return nullptr;
}

bool Plugins::gameAvailable() const
{
    return capabilityAvailable(QStringLiteral("word-game"));
}

bool Plugins::themeAvailable() const
{
    return capabilityAvailable(QStringLiteral("theme"));
}

double Plugins::contrastRatio(const QString &a, const QString &b)
{
    if (!isHexColor(a, false) || !isHexColor(b, false))
        return 1.0;
    const double la = relativeLuminance(a);
    const double lb = relativeLuminance(b);
    return (qMax(la, lb) + 0.05) / (qMin(la, lb) + 0.05);
}

QJsonObject Plugins::validatedTheme(const QJsonValue &value, const QString &pluginDir)
{
    // A manifest is untrusted input: keep only known tokens with plain
    // hex colours, cap every count and length, and check readability.
    // A malformed or hard-to-read colour is dropped on its own and the
    // built-in colour for that part shows instead; only a variant whose
    // main text cannot be read on its own background is refused whole,
    // because no fallback could fix that pairing (#150).
    const QJsonObject theme = value.toObject();
    static const QRegularExpression variantId(QStringLiteral("^[a-z0-9][a-z0-9-]{0,39}$"));
    // Minimum contrast against the theme background and panel. Main text
    // is strictest; status hues are large/bold marks, so they get the
    // lower bar. Overlay text sits on the dark video gradient instead.
    static const QMap<QString, double> minimum = {
        {QStringLiteral("muted"), 3.5},     {QStringLiteral("accent"), 3.0}, {QStringLiteral("translation"), 3.0},
        {QStringLiteral("cueActive"), 3.0}, {QStringLiteral("cyan"), 2.5},   {QStringLiteral("green"), 2.5},
        {QStringLiteral("amber"), 2.5},     {QStringLiteral("red"), 2.5}};
    QJsonArray variants;
    QStringList seenIds;
    for (const QJsonValue &item : theme.value(QStringLiteral("variants")).toArray()) {
        if (variants.size() >= 8)
            break;
        const QJsonObject variant = item.toObject();
        const QString id = variant.value(QStringLiteral("id")).toString().trimmed();
        const QString mode = variant.value(QStringLiteral("mode")).toString().trimmed();
        if (!variantId.match(id).hasMatch() || seenIds.contains(id) ||
            (mode != QStringLiteral("dark") && mode != QStringLiteral("light")))
            continue;
        const bool glass = variant.value(QStringLiteral("glass")).toBool(false);
        const QJsonObject rawColors = variant.value(QStringLiteral("colors")).toObject();
        QJsonObject colors;
        for (const QString &token : themeColorTokens()) {
            const QString color = rawColors.value(token).toString().trimmed().toLower();
            // Text must be opaque. Translucent glass, washes, and the
            // cinema pill may carry alpha; a glass variant may also make
            // its surfaces translucent, but never so clear that text sits
            // on whatever happens to be behind the window: alpha stays
            // between 35% and 85% and contrast is checked composited.
            const bool surface = token == QStringLiteral("panel") || token == QStringLiteral("panel2") ||
                                 token == QStringLiteral("raised") || token == QStringLiteral("activeRow") ||
                                 token == QStringLiteral("border");
            const bool opaqueOnly = token != QStringLiteral("cueSegment") && token != QStringLiteral("hoverWash") &&
                                    token != QStringLiteral("glass") && token != QStringLiteral("glassStrong") &&
                                    token != QStringLiteral("cinemaPill") && !(glass && surface);
            if (isHexColor(color, opaqueOnly) && (!glass || !surface || alphaOf(color) >= 0x59))
                colors.insert(token, color);
        }
        const QString bg = colors.value(QStringLiteral("bg")).toString();
        const QString text = colors.value(QStringLiteral("text")).toString();
        if (bg.isEmpty() || text.isEmpty())
            continue;
        // The declared mode must match the background, or the built-in
        // fallback colours for that mode would clash with it.
        if (mode == QStringLiteral("dark") && contrastRatio(bg, QStringLiteral("#ffffff")) < 3.0)
            continue;
        if (mode == QStringLiteral("light") && contrastRatio(bg, QStringLiteral("#000000")) < 3.0)
            continue;
        QStringList backgrounds{bg};
        for (const QString &surface :
             {QStringLiteral("panel"), QStringLiteral("panel2"), QStringLiteral("activeRow")}) {
            if (!colors.contains(surface))
                continue;
            const QString value = colors.value(surface).toString();
            backgrounds << compositeOver(value, bg);
            if (glass && colors.contains(QStringLiteral("accent"))) {
                // The glass backdrop tints the background with the accent
                // colour; text must stay readable over that brightest
                // wash too, not only over the plain background.
                QString tint = colors.value(QStringLiteral("accent")).toString();
                if (tint.size() == 7)
                    tint = QStringLiteral("#38") + tint.mid(1);
                backgrounds << compositeOver(value, compositeOver(tint, bg));
            }
        }
        const auto readable = [&backgrounds](const QString &color, double least) {
            return std::all_of(backgrounds.cbegin(), backgrounds.cend(),
                               [&color, least](const QString &back) { return contrastRatio(color, back) >= least; });
        };
        if (!readable(text, 4.5))
            continue;
        for (auto it = minimum.cbegin(); it != minimum.cend(); ++it) {
            if (colors.contains(it.key()) && !readable(colors.value(it.key()).toString(), it.value()))
                colors.remove(it.key());
        }
        // The cinema pill floats over the picture itself: its text must
        // stay readable composited over a white frame and a black one,
        // or the pill falls back to the built-in readable one.
        if (colors.contains(QStringLiteral("cinemaPill"))) {
            const QString pill = colors.value(QStringLiteral("cinemaPill")).toString();
            if (contrastRatio(text, compositeOver(pill, QStringLiteral("#ffffff"))) < 4.0 ||
                contrastRatio(text, compositeOver(pill, QStringLiteral("#000000"))) < 4.0)
                colors.remove(QStringLiteral("cinemaPill"));
        }
        // Subtitle overlay colours are read over video, on a dark
        // gradient in every theme, so they are checked against black.
        if (colors.contains(QStringLiteral("overlayText")) &&
            contrastRatio(colors.value(QStringLiteral("overlayText")).toString(), QStringLiteral("#000000")) < 4.5)
            colors.remove(QStringLiteral("overlayText"));
        if (colors.contains(QStringLiteral("overlayMuted")) &&
            contrastRatio(colors.value(QStringLiteral("overlayMuted")).toString(), QStringLiteral("#000000")) < 3.5)
            colors.remove(QStringLiteral("overlayMuted"));
        if (colors.contains(QStringLiteral("translationOverlay")) &&
            contrastRatio(colors.value(QStringLiteral("translationOverlay")).toString(), QStringLiteral("#000000")) <
                3.0)
            colors.remove(QStringLiteral("translationOverlay"));
        // The hover dictionary is an inverse pair: keep both or neither.
        const bool hasTooltipBg = colors.contains(QStringLiteral("tooltipBg"));
        const bool hasTooltipText = colors.contains(QStringLiteral("tooltipText"));
        if (hasTooltipBg != hasTooltipText ||
            (hasTooltipBg && contrastRatio(colors.value(QStringLiteral("tooltipBg")).toString(),
                                           colors.value(QStringLiteral("tooltipText")).toString()) < 4.5)) {
            colors.remove(QStringLiteral("tooltipBg"));
            colors.remove(QStringLiteral("tooltipText"));
        }
        QString label = variant.value(QStringLiteral("label")).toString().trimmed().left(60);
        if (label.isEmpty())
            label = id;
        seenIds << id;
        QJsonObject kept{{QStringLiteral("id"), id},
                         {QStringLiteral("label"), label},
                         {QStringLiteral("mode"), mode},
                         {QStringLiteral("colors"), colors}};
        if (glass)
            kept.insert(QStringLiteral("glass"), true);
        variants << kept;
    }
    if (variants.isEmpty())
        return {};
    QJsonObject out{{QStringLiteral("variants"), variants}};
    // Optional font: one .ttf/.otf that really sits inside the add-on
    // folder (no "..", no symlink escape), capped in size. A bad font is
    // dropped and the normal font stays; colours still apply.
    const QJsonObject font = theme.value(QStringLiteral("font")).toObject();
    const QString family = font.value(QStringLiteral("family")).toString().trimmed().left(80);
    const QString file = font.value(QStringLiteral("file")).toString().trimmed();
    static const QRegularExpression familyPattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9 ._-]*$"));
    const QString suffix = QFileInfo(file).suffix().toLower();
    if (familyPattern.match(family).hasMatch() && safeEntryFile(file) &&
        (suffix == QStringLiteral("ttf") || suffix == QStringLiteral("otf")) && !pluginDir.isEmpty()) {
        const QFileInfo info(QDir(pluginDir).filePath(file));
        const QString root = QDir::fromNativeSeparators(QFileInfo(pluginDir).canonicalFilePath());
        const QString canonical = QDir::fromNativeSeparators(info.canonicalFilePath());
        // A symlink (or a Windows .lnk shortcut renamed .ttf, whose
        // canonical path stays inside the folder) must never stand in
        // for the font, so the file must also carry a real font header.
        QFile fontFile(info.absoluteFilePath());
        const QByteArray magic = fontFile.open(QIODevice::ReadOnly) ? fontFile.read(4) : QByteArray();
        const bool realFont =
            magic == QByteArray("\x00\x01\x00\x00", 4) || magic == "OTTO" || magic == "true" || magic == "ttcf";
        if (!root.isEmpty() && info.isFile() && !info.isSymLink() && realFont && info.size() >= 1024 &&
            info.size() <= 8 * 1024 * 1024 && canonical.startsWith(root + u'/'))
            out.insert(QStringLiteral("font"), QJsonObject{{QStringLiteral("family"), family},
                                                           {QStringLiteral("file"), QDir::cleanPath(file)}});
    }
    return out;
}

QVariantMap Plugins::activeTheme() const
{
    const QString wanted = AppSettings::instance()->activeThemeId();
    if (wanted.isEmpty())
        return {};
    for (const Plugin &plugin : m_plugins) {
        if (!plugin.enabled || !addonAllowed(plugin) || plugin.type != QStringLiteral("theme") ||
            plugin.id != wanted || plugin.theme.isEmpty())
            continue;
        const QJsonArray variants = plugin.theme.value(QStringLiteral("variants")).toArray();
        if (variants.isEmpty())
            return {};
        // The variant is a normal generic choice setting; an unknown or
        // missing value means the theme's first variant.
        const QString chosen = pluginSettings(plugin).value(QStringLiteral("variant")).toString();
        QJsonObject variant = variants.first().toObject();
        for (const QJsonValue &item : variants)
            if (item.toObject().value(QStringLiteral("id")).toString() == chosen)
                variant = item.toObject();
        QString fontFamily =
            plugin.theme.value(QStringLiteral("font")).toObject().value(QStringLiteral("family")).toString();
        if (!m_resolvedThemeFontFamily.isEmpty())
            fontFamily = m_resolvedThemeFontFamily;
        return {{QStringLiteral("id"), plugin.id},
                {QStringLiteral("name"), plugin.name},
                {QStringLiteral("variantId"), variant.value(QStringLiteral("id")).toString()},
                {QStringLiteral("variantLabel"), variant.value(QStringLiteral("label")).toString()},
                {QStringLiteral("mode"), variant.value(QStringLiteral("mode")).toString()},
                {QStringLiteral("glass"), variant.value(QStringLiteral("glass")).toBool(false)},
                {QStringLiteral("colors"), variant.value(QStringLiteral("colors")).toObject().toVariantMap()},
                {QStringLiteral("fontFamily"), fontFamily}};
    }
    // Chosen theme removed or switched off: the Default look.
    return {};
}

void Plugins::applyActiveThemeFont()
{
    auto *gui = qobject_cast<QGuiApplication *>(QCoreApplication::instance());
    if (!gui)
        return;
    if (!m_defaultFontCaptured) {
        m_defaultFontFamily = QGuiApplication::font().family();
        m_defaultFontCaptured = true;
    }
    const QString wanted = AppSettings::instance()->activeThemeId();
    QString key;
    QString fontPath;
    QString manifestFamily;
    for (const Plugin &plugin : m_plugins) {
        if (!plugin.enabled || !addonAllowed(plugin) || plugin.type != QStringLiteral("theme") ||
            plugin.id != wanted)
            continue;
        const QJsonObject font = plugin.theme.value(QStringLiteral("font")).toObject();
        const QString file = font.value(QStringLiteral("file")).toString();
        if (file.isEmpty())
            break;
        const QFileInfo info(QDir(plugin.dir).filePath(file));
        // Size and mtime in the key: an updated theme font reloads
        // without restarting, an unchanged one is not re-added.
        key = plugin.id + u'|' + file + u'|' + QString::number(info.size()) + u'|' +
              QString::number(info.lastModified().toMSecsSinceEpoch());
        fontPath = info.filePath();
        manifestFamily = font.value(QStringLiteral("family")).toString();
        break;
    }
    if (key == m_appliedThemeFontKey && (key.isEmpty() || !m_resolvedThemeFontFamily.isEmpty()))
        return;
    m_appliedThemeFontKey = key;
    m_resolvedThemeFontFamily.clear();
    if (!fontPath.isEmpty()) {
        const int fontId = QFontDatabase::addApplicationFont(fontPath);
        const QStringList families = fontId >= 0 ? QFontDatabase::applicationFontFamilies(fontId) : QStringList{};
        if (!families.isEmpty())
            m_resolvedThemeFontFamily = families.contains(manifestFamily) ? manifestFamily : families.first();
    }
    QFont font = QGuiApplication::font();
    if (m_resolvedThemeFontFamily.isEmpty()) {
        font.setFamily(m_defaultFontFamily);
    } else {
        // Scripts the theme font lacks (for example Bangla) fall back to
        // a system font instead of showing boxes.
        QFont::insertSubstitutions(m_resolvedThemeFontFamily,
                                   {QStringLiteral("Noto Sans Bengali"), QStringLiteral("Noto Sans"),
                                    QStringLiteral("DejaVu Sans"), QStringLiteral("sans-serif")});
        font.setFamily(m_resolvedThemeFontFamily);
    }
    QGuiApplication::setFont(font);
}

QList<Plugins::Plugin> Plugins::gamePlugins() const
{
    return pluginsOfType(QStringLiteral("word-game"));
}

const Plugins::Plugin *Plugins::gamePlugin(const QString &id) const
{
    for (const Plugin &p : m_plugins)
        if (p.enabled && addonAllowed(p) && p.type == QStringLiteral("word-game") && p.id == id)
            return &p;
    return nullptr;
}

void Plugins::runGame(const Plugin &plugin, const QJsonObject &request,
                      std::function<void(const QJsonObject &, const QString &)> done)
{
    if (!addonAllowed(plugin)) {
        done({}, ProService::lockedMessage());
        return;
    }
    const Plugin *current = gamePlugin(plugin.id);
    if (!current) {
        done({}, tr("That game add-on is not installed or is switched off."));
        return;
    }
    runPlugin(*current, request, kGameTimeoutMs, std::move(done));
}

bool Plugins::subtitleSearchAvailable() const
{
    return capabilityAvailable(QStringLiteral("subtitle-search"));
}

QList<Plugins::Plugin> Plugins::subtitleSearchPlugins() const
{
    return pluginsOfType(QStringLiteral("subtitle-search"));
}

const Plugins::Plugin *Plugins::subtitleSearchPlugin(const QString &id) const
{
    for (const Plugin &p : m_plugins)
        if (p.enabled && addonAllowed(p) && p.type == QStringLiteral("subtitle-search") && p.id == id)
            return &p;
    return nullptr;
}

void Plugins::runSubtitleSearch(const Plugin &plugin, const QJsonObject &request, int timeoutMs,
                                std::function<void(const QJsonObject &, const QString &)> done)
{
    if (!addonAllowed(plugin)) {
        done({}, ProService::lockedMessage());
        return;
    }
    const Plugin *current = subtitleSearchPlugin(plugin.id);
    if (!current) {
        done({}, tr("That subtitle search add-on is not installed or is switched off."));
        return;
    }
    const QString id = current->id;
    runPlugin(*current, request, timeoutMs,
              [this, id, done = std::move(done)](const QJsonObject &json, const QString &error) {
                  // A download answer (or quota refusal) carries the
                  // remaining-downloads counter (#165); keep the last
                  // known one for Settings, success or failure alike.
                  noteSubtitleQuota(id, json);
                  done(json, error);
              });
}

QVariantMap Plugins::validatedSubtitleQuota(const QJsonObject &answer, const QString &pluginId)
{
    const QJsonObject quota = answer.value(QStringLiteral("quota")).toObject();
    if (quota.isEmpty() || !quota.contains(QStringLiteral("remaining")))
        return {};
    const qint64 remaining =
        std::clamp<qint64>(qint64(quota.value(QStringLiteral("remaining")).toDouble(-1)), 0, 1000000);
    const qint64 used = std::clamp<qint64>(qint64(quota.value(QStringLiteral("used")).toDouble(0)), 0, 1000000);
    return {{QStringLiteral("pluginId"), pluginId},
            {QStringLiteral("remaining"), remaining},
            {QStringLiteral("used"), used},
            {QStringLiteral("resetTimeUtc"), quota.value(QStringLiteral("resetTimeUtc")).toString().trimmed().left(40)},
            {QStringLiteral("known"), true}};
}

void Plugins::noteSubtitleQuota(const QString &pluginId, const QJsonObject &answer)
{
    const QVariantMap quota = validatedSubtitleQuota(answer, pluginId);
    if (quota.isEmpty())
        return;
    m_subtitleQuotas.insert(pluginId, quota);
    // Persisted per plugin (#227); the old singular keys are kept as
    // the last-reported mirror for older builds.
    QSettings settings;
    settings.setValue(QStringLiteral("subtitleQuotas/%1/remaining").arg(pluginId),
                      quota.value(QStringLiteral("remaining")));
    settings.setValue(QStringLiteral("subtitleQuotas/%1/used").arg(pluginId), quota.value(QStringLiteral("used")));
    settings.setValue(QStringLiteral("subtitleQuotas/%1/resetTimeUtc").arg(pluginId),
                      quota.value(QStringLiteral("resetTimeUtc")));
    settings.setValue(QStringLiteral("subtitleQuota/pluginId"), pluginId);
    settings.setValue(QStringLiteral("subtitleQuota/remaining"), quota.value(QStringLiteral("remaining")));
    settings.setValue(QStringLiteral("subtitleQuota/used"), quota.value(QStringLiteral("used")));
    settings.setValue(QStringLiteral("subtitleQuota/resetTimeUtc"), quota.value(QStringLiteral("resetTimeUtc")));
    emit subtitleQuotaChanged();
}

void Plugins::loadSubtitleQuota()
{
    QSettings settings;
    settings.beginGroup(QStringLiteral("subtitleQuotas"));
    for (const QString &id : settings.childGroups()) {
        if (!settings.contains(id + QStringLiteral("/remaining")))
            continue;
        m_subtitleQuotas.insert(
            id, QVariantMap{
                    {QStringLiteral("pluginId"), id},
                    {QStringLiteral("remaining"), settings.value(id + QStringLiteral("/remaining")).toLongLong()},
                    {QStringLiteral("used"), settings.value(id + QStringLiteral("/used")).toLongLong()},
                    {QStringLiteral("resetTimeUtc"), settings.value(id + QStringLiteral("/resetTimeUtc")).toString()},
                    {QStringLiteral("known"), true}});
    }
    settings.endGroup();
    if (settings.contains(QStringLiteral("subtitleQuota/remaining"))) {
        const QString id = settings.value(QStringLiteral("subtitleQuota/pluginId")).toString();
        if (!id.isEmpty() && !m_subtitleQuotas.contains(id))
            m_subtitleQuotas.insert(
                id,
                QVariantMap{{QStringLiteral("pluginId"), id},
                            {QStringLiteral("remaining"),
                             settings.value(QStringLiteral("subtitleQuota/remaining")).toLongLong()},
                            {QStringLiteral("used"), settings.value(QStringLiteral("subtitleQuota/used")).toLongLong()},
                            {QStringLiteral("resetTimeUtc"),
                             settings.value(QStringLiteral("subtitleQuota/resetTimeUtc")).toString()},
                            {QStringLiteral("known"), true}});
    }
}

QVariantMap Plugins::subtitleQuota() const
{
    const QList<Plugin> providers = subtitleSearchPlugins();
    if (!providers.isEmpty() && m_subtitleQuotas.contains(providers.first().id))
        return m_subtitleQuotas.value(providers.first().id);
    return m_subtitleQuotas.isEmpty() ? QVariantMap{} : m_subtitleQuotas.first();
}

QVariantMap Plugins::subtitleQuotas() const
{
    QVariantMap out;
    for (auto it = m_subtitleQuotas.constBegin(); it != m_subtitleQuotas.constEnd(); ++it)
        out.insert(it.key(), it.value());
    return out;
}

QVariantMap Plugins::subtitleTestStates() const
{
    QVariantMap out;
    for (auto it = m_subtitleTestStates.constBegin(); it != m_subtitleTestStates.constEnd(); ++it)
        out.insert(it.key(), it.value());
    return out;
}

bool Plugins::subtitleTestBusy() const
{
    for (const QVariantMap &state : m_subtitleTestStates)
        if (state.value(QStringLiteral("busy")).toBool())
            return true;
    return false;
}

QString Plugins::subtitleTestStatus() const
{
    const QList<Plugin> providers = subtitleSearchPlugins();
    if (!providers.isEmpty())
        return m_subtitleTestStates.value(providers.first().id).value(QStringLiteral("status")).toString();
    return {};
}

void Plugins::testSubtitleSearch(const QString &id)
{
    // Per-plugin test state (#227): testing one provider never blocks
    // or mislabels another. Only providers declaring testConnection
    // (or old manifests, by type default) get the test.
    if (m_subtitleTestStates.value(id).value(QStringLiteral("busy")).toBool())
        return;
    const Plugin *plugin = subtitleSearchPlugin(id);
    if (!plugin || !hasCapability(*plugin, QStringLiteral("testConnection"))) {
        m_subtitleTestStates.insert(
            id, liveState(proActive() ? tr("That subtitle search add-on is not installed or is switched off.")
                                      : ProService::lockedMessage(),
                          LiveStatus::Kind::Problem));
        emit subtitleQuotaChanged();
        return;
    }
    m_subtitleTestStates.insert(
        id, liveState(tr("Testing the connection to %1…").arg(plugin->name), LiveStatus::Kind::Working));
    emit subtitleQuotaChanged();
    runSubtitleSearch(*plugin, {{QStringLiteral("action"), QStringLiteral("test")}}, kSubtitleSearchTimeoutMs,
                      [this, id, name = plugin->name](const QJsonObject &json, const QString &error) {
                          const QString message = json.value(QStringLiteral("message")).toString().trimmed();
                          const bool ok = error.isEmpty() && json.value(QStringLiteral("ok")).toBool();
                          const QString status =
                              !error.isEmpty() ? error.left(400)
                              : ok ? (message.isEmpty() ? tr("Connected to %1.").arg(name) : message.left(400))
                                   : (message.isEmpty() ? tr("Could not connect to %1.").arg(name) : message.left(400));
                          m_subtitleTestStates.insert(
                              id, liveState(status, ok ? LiveStatus::Kind::Done : LiveStatus::Kind::Problem));
                          emit subtitleQuotaChanged();
                      });
}

bool Plugins::dictionaryAvailable() const
{
    return capabilityAvailable(QStringLiteral("dictionary"));
}
bool Plugins::tutorAvailable() const
{
    return capabilityAvailable(QStringLiteral("ai-tutor"));
}
bool Plugins::podcastAvailable() const
{
    return capabilityAvailable(QStringLiteral("podcast"));
}

bool Plugins::hasCapability(const Plugin &plugin, const QString &capability)
{
    return plugin.capabilities.contains(capability);
}

QString Plugins::categoryOf(const QString &type, const QString &kind, const QString &declared)
{
    const QString clean = declared.trimmed().toLower().left(40);
    if (!clean.isEmpty())
        return clean;
    return defaultCategory(type, kind);
}

QString Plugins::settingsSectionFor(const QString &type, const QString &category) const
{
    const QString t = type.trimmed().toLower();
    // A known type wins over the category (voice add-ons sit under
    // "ai" today). An unknown type falls back to its category.
    const QString byType = t.isEmpty() ? QStringLiteral("other") : settingsSectionKey(t);
    if (byType != QLatin1String("other"))
        return byType;
    const QString cat = category.trimmed().toLower();
    if (cat == QLatin1String("video"))
        return QStringLiteral("watching");
    if (cat == QLatin1String("subtitle"))
        return QStringLiteral("subtitles");
    if (cat == QLatin1String("translation"))
        return QStringLiteral("languages");
    if (cat == QLatin1String("dictionary") || cat == QLatin1String("ai"))
        return QStringLiteral("words");
    if (cat == QLatin1String("games"))
        return QStringLiteral("practice");
    if (cat == QLatin1String("themes"))
        return QStringLiteral("look");
    if (cat == QLatin1String("backup"))
        return QStringLiteral("backup");
    return QStringLiteral("other");
}

QString Plugins::addonCatalogGroup(const QString &type, const QString &category) const
{
    const QString t = type.trimmed().toLower();
    if (t == QLatin1String("source") || t == QLatin1String("podcast"))
        return tr("Videos & podcasts");
    if (t == QLatin1String("speech") || t == QLatin1String("subtitle-search") ||
        t.startsWith(QStringLiteral("subtitle")))
        return tr("Subtitles");
    if (t == QLatin1String("translate"))
        return tr("Translation");
    if (t == QLatin1String("dictionary") || t == QLatin1String("dictionary-pack") || t == QLatin1String("voice") ||
        t == QLatin1String("context"))
        return tr("Words & voices");
    if (t == QLatin1String("word-game") || t == QLatin1String("ai-tutor"))
        return tr("Practice");
    if (t == QLatin1String("theme"))
        return tr("Look");
    if (t == QLatin1String("backup"))
        return tr("Backup");
    const QString cat = category.trimmed().toLower();
    if (cat == QLatin1String("video"))
        return tr("Videos & podcasts");
    if (cat == QLatin1String("subtitle"))
        return tr("Subtitles");
    if (cat == QLatin1String("translation"))
        return tr("Translation");
    if (cat == QLatin1String("dictionary") || cat == QLatin1String("ai"))
        return tr("Words & voices");
    if (cat == QLatin1String("games"))
        return tr("Practice");
    if (cat == QLatin1String("themes"))
        return tr("Look");
    if (cat == QLatin1String("backup"))
        return tr("Backup");
    if (cat.length() > 0)
        return cat.at(0).toUpper() + cat.mid(1);
    return tr("Other");
}

bool Plugins::unsignedMayRun(bool production, bool devOverride)
{
    // Signed Pro delivery is the only production route (#234). A
    // manual folder copy runs in dev builds, or with the explicit dev
    // override there; production ignores the override entirely.
    Q_UNUSED(devOverride);
    return !production;
}

QList<Plugins::Plugin> Plugins::orderedProviders(QList<Plugin> providers, const QString &preferredId)
{
    // Stable: preferred first, then manifest priority, then install
    // order. No preference + no priorities = today's automatic choice.
    std::stable_sort(providers.begin(), providers.end(), [&preferredId](const Plugin &a, const Plugin &b) {
        const bool aPref = !preferredId.isEmpty() && a.id == preferredId;
        const bool bPref = !preferredId.isEmpty() && b.id == preferredId;
        if (aPref != bPref)
            return aPref;
        return a.priority < b.priority;
    });
    return providers;
}

QString Plugins::preferredProvider(const QString &capability) const
{
    return AppSettings::instance()->preferredProvider(capability);
}

void Plugins::setPreferredProvider(const QString &capability, const QString &pluginId)
{
    AppSettings::instance()->setPreferredProvider(capability, pluginId);
    // Keep the older single-purpose choices in step.
    if (capability == QStringLiteral("speech"))
        AppSettings::instance()->setAsrPluginId(pluginId);
    if (capability == QStringLiteral("backup"))
        AppSettings::instance()->setBackupPluginId(pluginId);
    if (capability == QStringLiteral("theme"))
        AppSettings::instance()->setActiveThemeId(pluginId);
    if (capability == QStringLiteral("voice") && !pluginId.isEmpty())
        AppSettings::instance()->setSpeechProvider(pluginId);
    emit changed();
}

QList<Plugins::Plugin> Plugins::providersFor(const QString &capability) const
{
    QList<Plugin> out;
    const QString cap = capability.trimmed();
    const QString type = cap.section(u':', 0, 0);
    const QString scope = cap.section(u':', 1);
    for (const Plugin &plugin : m_plugins) {
        if (!plugin.enabled || plugin.policyBlocked || !addonAllowed(plugin) || plugin.type != type)
            continue;
        if (type == QStringLiteral("source") && !scope.isEmpty()) {
            bool claims = false;
            for (const QString &pattern : plugin.hosts)
                claims = claims || hostMatches(pattern, scope);
            if (!claims)
                continue;
        } else if (type == QStringLiteral("word-game") && !scope.isEmpty()) {
            if (plugin.gameKind != scope)
                continue;
        } else if ((type == QStringLiteral("translate") || type == QStringLiteral("dictionary")) &&
                   scope.contains(u'>')) {
            const QString from = scope.section(u'>', 0, 0);
            const QString to = scope.section(u'>', 1);
            if (languageScore(plugin.languages, from) < 0 || languageScore(plugin.languages, to) < 0)
                continue;
        }
        out << plugin;
    }
    QString preferred = preferredProvider(cap);
    if (preferred.isEmpty() && cap != type)
        preferred = preferredProvider(type);
    return orderedProviders(out, preferred);
}

QList<Plugins::Plugin> Plugins::pluginsOfType(const QString &type) const
{
    return providersFor(type);
}

bool Plugins::capabilityAvailable(const QString &capability) const
{
    if (capability == QStringLiteral("speech"))
        return speechAvailable();
    return !providersFor(capability).isEmpty();
}

QVariantMap Plugins::capabilities() const
{
    QVariantMap out;
    for (const Plugin &plugin : m_plugins) {
        if (!plugin.enabled || plugin.policyBlocked || !addonAllowed(plugin))
            continue;
        out.insert(plugin.type, true);
        for (const QString &cap : plugin.capabilities)
            out.insert(cap, true);
    }
    if (speechAvailable())
        out.insert(QStringLiteral("speech"), true);
    return out;
}

QVariantList Plugins::providerGroups() const
{
    // One picker group per capability with installed providers (#227).
    // Labels are plain; provider names are always the manifest name.
    struct GroupDef {
        const char *capability;
        const char *label;
    };
    static const GroupDef defs[] = {
        {"speech", "Make subtitles"},
        {"voice", "Voice"},
        {"translate", "Translation"},
        {"context", "Word help"},
        {"ai-tutor", "AI tutor"},
        {"dictionary", "Online dictionary"},
        {"subtitle-search", "Find subtitles"},
        {"podcast", "Podcasts"},
        {"backup", "Backup"},
        {"theme", "Theme"},
    };
    QVariantList out;
    const auto groupFor = [this, &out](const QString &capability, const QString &label,
                                       const QList<Plugin> &providers) {
        if (providers.isEmpty())
            return;
        QVariantList rows;
        for (const Plugin &plugin : providers) {
            if (plugin.hidden)
                continue; // hidden add-ons have no picker row (#255)
            rows << QVariantMap{{QStringLiteral("id"), plugin.id},
                                {QStringLiteral("name"), plugin.name},
                                {QStringLiteral("type"), plugin.type},
                                {QStringLiteral("category"), plugin.category}};
        }
        if (rows.isEmpty())
            return;
        out << QVariantMap{{QStringLiteral("capability"), capability},
                           {QStringLiteral("label"), label},
                           {QStringLiteral("preferredId"), preferredProvider(capability)},
                           {QStringLiteral("providers"), rows}};
    };
    for (const GroupDef &def : defs) {
        const QString cap = QString::fromLatin1(def.capability);
        if (cap == QStringLiteral("speech")) {
            QVariantList rows;
            for (const SpeechPluginInfo &info : speechPlugins())
                rows << QVariantMap{{QStringLiteral("id"), info.id},
                                    {QStringLiteral("name"), info.name},
                                    {QStringLiteral("type"), QStringLiteral("speech")},
                                    {QStringLiteral("category"), QStringLiteral("subtitle")}};
            if (!rows.isEmpty())
                out << QVariantMap{{QStringLiteral("capability"), cap},
                                   {QStringLiteral("label"), tr(def.label)},
                                   {QStringLiteral("preferredId"), preferredProvider(cap)},
                                   {QStringLiteral("providers"), rows}};
            continue;
        }
        groupFor(cap, tr(def.label), providersFor(cap));
    }
    // Video sources per host, and games per kind: the scopes where
    // two providers can actually collide (#230, #231).
    QStringList hosts;
    for (const Plugin &plugin : providersFor(QStringLiteral("source")))
        for (const QString &host : plugin.hosts)
            if (!hosts.contains(host))
                hosts << host;
    for (const QString &host : hosts)
        groupFor(QStringLiteral("source:") + host, tr("Video source for %1").arg(host),
                 providersFor(QStringLiteral("source:") + host));
    QStringList kinds;
    for (const Plugin &plugin : providersFor(QStringLiteral("word-game")))
        if (!kinds.contains(plugin.gameKind))
            kinds << plugin.gameKind;
    for (const QString &kind : kinds)
        groupFor(QStringLiteral("word-game:") + kind, tr("Game: %1").arg(kind),
                 providersFor(QStringLiteral("word-game:") + kind));
    // Any other installed type gets its group too, so a new type is
    // pickable without a core edit (#232).
    QStringList known;
    for (const GroupDef &def : defs)
        known << QString::fromLatin1(def.capability);
    known << QStringLiteral("source") << QStringLiteral("word-game");
    QStringList extraTypes;
    for (const Plugin &plugin : m_plugins)
        if (plugin.enabled && !plugin.policyBlocked && addonAllowed(plugin) && !known.contains(plugin.type) &&
            !extraTypes.contains(plugin.type))
            extraTypes << plugin.type;
    for (const QString &type : extraTypes)
        groupFor(type, type, providersFor(type));
    return out;
}

QJsonArray Plugins::validatedModelCatalogue(const QJsonValue &value)
{
    // Add-on-declared catalogue (#228/#234): core renders, downloads
    // (HTTPS only) and verifies; a malformed item is dropped alone.
    // Manifest v2 wraps the list as {"models": [...]} and calls the
    // size "size" (#253).
    const QJsonArray rows =
        value.isObject() ? value.toObject().value(QStringLiteral("models")).toArray() : value.toArray();
    QJsonArray out;
    QStringList seen;
    static const QRegularExpression idPattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$"));
    for (const QJsonValue &item : rows) {
        if (out.size() >= 200)
            break;
        const QJsonObject row = item.toObject();
        const QJsonValue size =
            row.value(row.contains(QStringLiteral("sizeBytes")) ? QStringLiteral("sizeBytes") : QStringLiteral("size"));
        const QString id = row.value(QStringLiteral("id")).toString().trimmed();
        const QString label = row.value(QStringLiteral("label")).toString().trimmed().left(120);
        const QString url = row.value(QStringLiteral("url")).toString().trimmed();
        const QString sha = row.value(QStringLiteral("sha256")).toString().trimmed().toLower();
        const QString fileRaw = row.value(QStringLiteral("file")).toString().trimmed();
        const QString file = fileRaw.contains(u'/') || fileRaw.contains(u'\\') ? QString() : fileRaw;
        static const QRegularExpression shaPattern(QStringLiteral("^[0-9a-f]{64}$"));
        if (!idPattern.match(id).hasMatch() || seen.contains(id) || label.isEmpty() || file.isEmpty() ||
            !url.startsWith(QStringLiteral("https://")) || !shaPattern.match(sha).hasMatch())
            continue;
        seen << id;
        out << QJsonObject{{QStringLiteral("id"), id},
                           {QStringLiteral("label"), label},
                           {QStringLiteral("sizeBytes"),
                            qBound<qint64>(0, size.toVariant().toLongLong(), qint64(8) * 1024 * 1024 * 1024)},
                           {QStringLiteral("url"), url.left(2048)},
                           {QStringLiteral("sha256"), sha},
                           {QStringLiteral("file"), file},
                           {QStringLiteral("languages"),
                            QJsonArray::fromStringList(jsonStrings(row.value(QStringLiteral("languages")).toArray()))},
                           {QStringLiteral("maxVersion"), row.value(QStringLiteral("maxVersion")).toInt(0)}};
    }
    return out;
}

const Plugins::Plugin *Plugins::pluginOfType(const QString &type, const QString &id) const
{
    for (const Plugin &p : m_plugins)
        if (p.enabled && !p.policyBlocked && addonAllowed(p) && p.type == type && p.id == id)
            return &p;
    return nullptr;
}

void Plugins::runTyped(const Plugin &plugin, const QJsonObject &request, int timeoutMs,
                       std::function<void(const QJsonObject &, const QString &)> done)
{
    if (!addonAllowed(plugin)) {
        done({}, ProService::lockedMessage());
        return;
    }
    const Plugin *current = pluginOfType(plugin.type, plugin.id);
    if (!current) {
        done({}, tr("That add-on is not installed or is switched off."));
        return;
    }
    runPlugin(*current, request, timeoutMs, std::move(done));
}

bool Plugins::safeStreamUrl(const QString &url)
{
    if (url.size() > 8192 || url.contains(QChar(u'\n')) || url.contains(QChar(u'\r')))
        return false;
    const QUrl parsed(url);
    return parsed.isValid() && (parsed.scheme() == u"http" || parsed.scheme() == u"https") &&
           !parsed.host().isEmpty() && parsed.userInfo().isEmpty();
}

QStringList Plugins::safeStreamHeaders(const QJsonObject &headers)
{
    static const QStringList allowed = {QStringLiteral("User-Agent"),      QStringLiteral("Referer"),
                                        QStringLiteral("Origin"),          QStringLiteral("Accept"),
                                        QStringLiteral("Accept-Language"), QStringLiteral("Cookie")};
    QStringList out;
    for (auto it = headers.constBegin(); it != headers.constEnd() && out.size() < 8; ++it) {
        QString name;
        for (const QString &candidate : allowed)
            if (candidate.compare(it.key(), Qt::CaseInsensitive) == 0)
                name = candidate;
        const QString value = it.value().toString();
        if (name.isEmpty() || value.size() > 4096 || value.contains(QChar(u'\n')) || value.contains(QChar(u'\r')))
            continue;
        const QString header = QStringLiteral("%1: %2").arg(name, value);
        if (!out.contains(header))
            out << header;
    }
    return out;
}

void Plugins::runBackup(const Plugin &plugin, const QJsonObject &request,
                        std::function<void(const QJsonObject &, const QString &)> done)
{
    if (!addonAllowed(plugin)) {
        done({}, ProService::lockedMessage());
        return;
    }
    // Re-look-up by id so an updated add-on is used without restarting,
    // and a removed/disabled one fails plainly instead of running stale.
    const Plugin *current = backupPlugin(plugin.id);
    if (!current) {
        done({}, tr("That backup add-on is not installed or is switched off."));
        return;
    }
    runPlugin(*current, request, kBackupTimeoutMs, std::move(done));
}

bool Plugins::hostMatches(const QString &pattern, const QString &host)
{
    const QString p = pattern.trimmed().toLower();
    const QString h = host.trimmed().toLower();
    if (p.startsWith(QStringLiteral("*.")))
        return h.endsWith(p.mid(1)) && h != p.mid(2);
    return p == h;
}

QJsonArray Plugins::validatedSettingsSchema(const QJsonValue &value)
{
    // Settings schema v2 (#233). A manifest is untrusted input: keep
    // only well-formed fields, cap counts/lengths, drop anything core
    // does not know how to render. v1 fields (text/password/textarea/
    // choice/switch) are unchanged; v2 adds number/slider/file/folder/
    // url, required, min/max/step, pattern, maxLength, dynamic options
    // (optionsAction) and conditional visibility (visibleWhen).
    static const QStringList types = {QStringLiteral("text"),   QStringLiteral("password"), QStringLiteral("textarea"),
                                      QStringLiteral("choice"), QStringLiteral("switch"),   QStringLiteral("number"),
                                      QStringLiteral("slider"), QStringLiteral("file"),     QStringLiteral("folder"),
                                      QStringLiteral("url")};
    static const QRegularExpression keyPattern(QStringLiteral("^[A-Za-z][A-Za-z0-9_-]{0,63}$"));
    QJsonArray out;
    QStringList seen;
    for (const QJsonValue &item : value.toArray()) {
        if (out.size() >= 20)
            break;
        const QJsonObject field = item.toObject();
        const QString key = field.value(QStringLiteral("key")).toString();
        const QString label = field.value(QStringLiteral("label")).toString().trimmed().left(80);
        const QString type = field.value(QStringLiteral("type")).toString();
        if (!keyPattern.match(key).hasMatch() || seen.contains(key) || label.isEmpty() || !types.contains(type))
            continue;
        QJsonObject clean{
            {QStringLiteral("key"), key},
            {QStringLiteral("label"), label},
            {QStringLiteral("type"), type},
            {QStringLiteral("help"), field.value(QStringLiteral("help")).toString().left(300)},
            {QStringLiteral("placeholder"), field.value(QStringLiteral("placeholder")).toString().left(120)},
            {QStringLiteral("required"), field.value(QStringLiteral("required")).toBool()}};
        if (type == QStringLiteral("choice")) {
            QJsonArray options;
            for (const QJsonValue &option : field.value(QStringLiteral("options")).toArray()) {
                if (options.size() >= 50)
                    break;
                const QJsonObject o = option.toObject();
                const QString v = o.value(QStringLiteral("value")).toString().left(120);
                const QString l = o.value(QStringLiteral("label")).toString().trimmed().left(80);
                if (!v.isEmpty() && !l.isEmpty())
                    options << QJsonObject{{QStringLiteral("value"), v}, {QStringLiteral("label"), l}};
            }
            const bool dynamic = field.value(QStringLiteral("optionsAction")).toBool(false);
            if (options.isEmpty() && !dynamic)
                continue;
            clean.insert(QStringLiteral("options"), options);
            clean.insert(QStringLiteral("optionsAction"), dynamic);
        }
        if (type == QStringLiteral("number") || type == QStringLiteral("slider")) {
            double minimum = field.value(QStringLiteral("min")).toDouble(0);
            double maximum = field.value(QStringLiteral("max")).toDouble(100);
            if (maximum < minimum)
                std::swap(minimum, maximum);
            clean.insert(QStringLiteral("min"), minimum);
            clean.insert(QStringLiteral("max"), maximum);
            clean.insert(QStringLiteral("step"),
                         qBound(0.0001, field.value(QStringLiteral("step")).toDouble(1), 1000000.0));
        }
        const QString pattern = field.value(QStringLiteral("pattern")).toString().left(200);
        if (!pattern.isEmpty() && QRegularExpression(pattern).isValid())
            clean.insert(QStringLiteral("pattern"), pattern);
        const int maxLength = field.value(QStringLiteral("maxLength")).toInt(0);
        if (maxLength > 0)
            clean.insert(QStringLiteral("maxLength"), qBound(1, maxLength, 8000));
        const QJsonObject visibleWhen = field.value(QStringLiteral("visibleWhen")).toObject();
        const QString whenKey = visibleWhen.value(QStringLiteral("key")).toString();
        if (keyPattern.match(whenKey).hasMatch() && whenKey != key)
            clean.insert(QStringLiteral("visibleWhen"),
                         QJsonObject{{QStringLiteral("key"), whenKey},
                                     {QStringLiteral("equals"),
                                      visibleWhen.value(QStringLiteral("equals")).toVariant().toString().left(200)}});
        const QJsonValue fallback = field.value(QStringLiteral("default"));
        if (type == QStringLiteral("switch"))
            clean.insert(QStringLiteral("default"), fallback.toBool(false));
        else if (type == QStringLiteral("number") || type == QStringLiteral("slider"))
            clean.insert(QStringLiteral("default"),
                         qBound(clean.value(QStringLiteral("min")).toDouble(), fallback.toDouble(0),
                                clean.value(QStringLiteral("max")).toDouble()));
        else
            clean.insert(QStringLiteral("default"), fallback.toString().left(4000));
        // A choice default that is not one of the options is not kept:
        // the first option (or the dynamic list) decides instead.
        if (type == QStringLiteral("choice") && !clean.value(QStringLiteral("options")).toArray().isEmpty()) {
            bool known = false;
            for (const QJsonValue &option : clean.value(QStringLiteral("options")).toArray())
                known = known || option.toObject().value(QStringLiteral("value")).toString() ==
                                     clean.value(QStringLiteral("default")).toString();
            if (!known)
                clean.insert(
                    QStringLiteral("default"),
                    clean.value(QStringLiteral("options")).toArray().first().toObject().value(QStringLiteral("value")));
        }
        seen << key;
        out << clean;
    }
    return out;
}

QVariant Plugins::validatedSettingValue(const QJsonObject &field, const QVariant &value)
{
    const QString type = field.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("switch"))
        return value.toBool();
    if (type == QStringLiteral("number") || type == QStringLiteral("slider")) {
        bool ok = false;
        const double number = value.toDouble(&ok);
        if (!ok)
            return {};
        return qBound(field.value(QStringLiteral("min")).toDouble(0), number,
                      field.value(QStringLiteral("max")).toDouble(100));
    }
    QString text = value.toString();
    const int maxLength = field.value(QStringLiteral("maxLength")).toInt(8000);
    text = text.left(qBound(1, maxLength, 8000));
    if (field.value(QStringLiteral("required")).toBool() && text.trimmed().isEmpty())
        return {};
    const QString pattern = field.value(QStringLiteral("pattern")).toString();
    if (!pattern.isEmpty() && !text.isEmpty() &&
        !QRegularExpression(QStringLiteral("^(?:") + pattern + QStringLiteral(")$")).match(text).hasMatch())
        return {};
    if (type == QStringLiteral("url") && !text.trimmed().isEmpty()) {
        const QUrl url(text.trimmed());
        if (!url.isValid() || (url.scheme() != u"http" && url.scheme() != u"https") || url.host().isEmpty())
            return {};
        return url.toString();
    }
    if (type == QStringLiteral("choice")) {
        const QJsonArray options = field.value(QStringLiteral("options")).toArray();
        if (!options.isEmpty()) {
            for (const QJsonValue &option : options)
                if (option.toObject().value(QStringLiteral("value")).toString() == text)
                    return text;
            return {};
        }
    }
    return text;
}

QString Plugins::secretStorageText() const
{
    return SecretStore::instance()->statusText();
}

QJsonObject Plugins::pluginSettings(const Plugin &plugin) const
{
    // Internal values for the add-on request. QML never sees password
    // values: plugins() masks them (#233).
    QSettings settings;
    QJsonObject values;
    for (const QJsonValue &item : plugin.settingsSchema) {
        const QJsonObject field = item.toObject();
        const QString key = field.value(QStringLiteral("key")).toString();
        const QString type = field.value(QStringLiteral("type")).toString();
        if (type == QStringLiteral("password")) {
            const QString secret =
                SecretStore::instance()->read(QStringLiteral("plugin/%1/%2").arg(plugin.id, key),
                                              QStringLiteral("pluginSettings/%1/%2").arg(plugin.id, key));
            values.insert(key, secret.isEmpty() ? field.value(QStringLiteral("default")).toString() : secret);
            continue;
        }
        const QVariant stored = settings.value(QStringLiteral("pluginSettings/%1/%2").arg(plugin.id, key));
        const QVariant fallback = field.value(QStringLiteral("default")).toVariant();
        const QVariant checked = validatedSettingValue(field, stored.isValid() ? stored : fallback);
        values.insert(key, QJsonValue::fromVariant(checked.isValid() ? checked : fallback));
    }
    return values;
}

void Plugins::setPluginSetting(const QString &id, const QString &key, const QVariant &value)
{
    for (const Plugin &plugin : m_plugins) {
        if (plugin.id != id || !addonAllowed(plugin))
            continue;
        for (const QJsonValue &item : plugin.settingsSchema) {
            const QJsonObject field = item.toObject();
            if (field.value(QStringLiteral("key")).toString() != key)
                continue;
            const QVariant checked = validatedSettingValue(field, value);
            if (!checked.isValid())
                return; // plain refusal: the old value stays
            QSettings settings;
            const QString storageKey = QStringLiteral("pluginSettings/%1/%2").arg(id, key);
            const QString type = field.value(QStringLiteral("type")).toString();
            if (type == QStringLiteral("password")) {
                // An empty submit from the masked field means "keep
                // the saved secret", never "erase it" (#233).
                if (checked.toString().isEmpty())
                    return;
                SecretStore::instance()->write(QStringLiteral("plugin/%1/%2").arg(id, key), storageKey,
                                               checked.toString());
            } else {
                settings.setValue(storageKey, checked);
                settings.sync();
            }
            if (plugin.type == QStringLiteral("theme"))
                applyActiveThemeFont();
            emit changed();
            return;
        }
    }
}

void Plugins::refreshSettingOptions(const QString &id, const QString &key)
{
    const Plugin *found = nullptr;
    for (const Plugin &plugin : m_plugins)
        if (plugin.id == id && plugin.enabled && !plugin.policyBlocked)
            found = &plugin;
    if (!found || !addonAllowed(*found))
        return;
    bool dynamic = false;
    for (const QJsonValue &item : found->settingsSchema) {
        const QJsonObject field = item.toObject();
        dynamic = dynamic || (field.value(QStringLiteral("key")).toString() == key &&
                              field.value(QStringLiteral("optionsAction")).toBool(false));
    }
    if (!dynamic)
        return;
    const Plugin plugin = *found;
    runPlugin(plugin, QJsonObject{{QStringLiteral("action"), QStringLiteral("options")}, {QStringLiteral("key"), key}},
              kDictionaryTimeoutMs, [this, id, key](const QJsonObject &json, const QString &error) {
                  if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool())
                      return;
                  QJsonArray options;
                  for (const QJsonValue &option : json.value(QStringLiteral("options")).toArray()) {
                      if (options.size() >= 50)
                          break;
                      const QJsonObject o = option.toObject();
                      const QString v = o.value(QStringLiteral("value")).toString().left(120);
                      const QString l = o.value(QStringLiteral("label")).toString().trimmed().left(80);
                      if (!v.isEmpty() && !l.isEmpty())
                          options << QJsonObject{{QStringLiteral("value"), v}, {QStringLiteral("label"), l}};
                  }
                  m_dynamicOptions.insert(id + u'/' + key, options);
                  emit changed();
              });
}

QString Plugins::catalogueItemPath(const QString &pluginId, const QJsonObject &item)
{
    return AppPaths::dataDir() + QStringLiteral("/plugin-data/") + pluginId + QStringLiteral("/models/") +
           QFileInfo(item.value(QStringLiteral("file")).toString()).fileName();
}

bool Plugins::catalogueItemInstalled(const QString &pluginId, const QString &itemId) const
{
    for (const Plugin &plugin : m_plugins) {
        if (plugin.id != pluginId)
            continue;
        for (const QJsonValue &item : plugin.modelCatalogue)
            if (item.toObject().value(QStringLiteral("id")).toString() == itemId)
                return QFileInfo::exists(catalogueItemPath(pluginId, item.toObject()));
    }
    return false;
}

void Plugins::downloadCatalogueItem(const QString &pluginId, const QString &itemId)
{
    if (m_busy)
        return;
    QJsonObject wanted;
    for (const Plugin &plugin : m_plugins) {
        if (plugin.id != pluginId || !plugin.enabled || plugin.policyBlocked || !addonAllowed(plugin))
            continue;
        for (const QJsonValue &item : plugin.modelCatalogue)
            if (item.toObject().value(QStringLiteral("id")).toString() == itemId)
                wanted = item.toObject();
    }
    if (wanted.isEmpty())
        return;
    const QString label = wanted.value(QStringLiteral("label")).toString();
    setStatus(tr("Downloading %1…").arg(label), LiveStatus::Kind::Working);
    QNetworkRequest request{QUrl(wanted.value(QStringLiteral("url")).toString())};
    request.setTransferTimeout(600000);
    const QString partial = partialDownloadPath();
    const qint64 cap =
        qMax<qint64>(wanted.value(QStringLiteral("sizeBytes")).toVariant().toLongLong() * 2, 64 * 1024 * 1024);
    StreamDownload::Download::start(
        Network::shared(), request, partial, cap, this,
        [this, pluginId, wanted, label, partial](const StreamDownload::Result &result) {
            const QString sha = wanted.value(QStringLiteral("sha256")).toString();
            if (!result.ok || result.sha256.compare(sha, Qt::CaseInsensitive) != 0) {
                QFile::remove(partial);
                setStatus(tr("Could not download %1. Check your connection and try again.").arg(label),
                          LiveStatus::Kind::Problem);
                return;
            }
            const QString dest = catalogueItemPath(pluginId, wanted);
            QDir().mkpath(QFileInfo(dest).absolutePath());
            QFile::remove(dest);
            if (!QFile::rename(partial, dest)) {
                QFile::remove(partial);
                setStatus(tr("Could not save %1 on this computer.").arg(label), LiveStatus::Kind::Problem);
                return;
            }
            setStatus(tr("%1 is ready.").arg(label));
            emit changed();
        },
        progressReporter(wanted.value(QStringLiteral("sizeBytes")).toVariant().toLongLong()));
}

void Plugins::removeCatalogueItem(const QString &pluginId, const QString &itemId)
{
    for (const Plugin &plugin : m_plugins) {
        if (plugin.id != pluginId)
            continue;
        for (const QJsonValue &item : plugin.modelCatalogue)
            if (item.toObject().value(QStringLiteral("id")).toString() == itemId)
                if (QFile::remove(catalogueItemPath(pluginId, item.toObject())))
                    setStatus(tr("%1 was removed.").arg(item.toObject().value(QStringLiteral("label")).toString()));
    }
    emit changed();
}

void Plugins::refresh()
{
    const QStringList disabled = QSettings().value(QStringLiteral("plugins/disabled")).toStringList();
    // Install policy migration (#234): folders installed before the
    // signed marker existed are grandfathered once, so existing Pro
    // users are never locked out of add-ons they installed through the
    // signed download. After that one pass, a new manual folder copy
    // is unsigned and does not run in production builds.
    QSettings policySettings;
    const bool policyMigrated = policySettings.value(QStringLiteral("plugins/policyMigrated"), false).toBool();
    m_plugins.clear();
    const QDir root(pluginsDir());
    for (const QFileInfo &dir : root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile manifest(dir.filePath() + QStringLiteral("/plugin.json"));
        if (!manifest.open(QIODevice::ReadOnly) || manifest.size() > 256 * 1024)
            continue;
        const QJsonObject json = QJsonDocument::fromJson(manifest.readAll()).object();
        Plugin plugin;
        plugin.id = json.value(QStringLiteral("id")).toString();
        plugin.name = json.value(QStringLiteral("name")).toString();
        plugin.version = json.value(QStringLiteral("version")).toString();
        plugin.author = json.value(QStringLiteral("author")).toString();
        plugin.hosts = jsonStrings(json.value(QStringLiteral("hosts")).toArray());
        plugin.languages = jsonStrings(json.value(QStringLiteral("languages")).toArray());
        plugin.permissions = jsonStrings(json.value(QStringLiteral("permissions")).toArray());
        plugin.type = json.value(QStringLiteral("type")).toString().trimmed().toLower();
        // Explicit source type (#230): legacy source manifests have no
        // type and claim hosts; normalize once here.
        if (plugin.type.isEmpty() && !plugin.hosts.isEmpty())
            plugin.type = QStringLiteral("source");
        if (plugin.type == QStringLiteral("dictionary-pack"))
            plugin.type = QStringLiteral("dictionary");
        plugin.entryType = json.value(QStringLiteral("entry")).toObject().value(QStringLiteral("type")).toString();
        plugin.entryFile = json.value(QStringLiteral("entry")).toObject().value(QStringLiteral("file")).toString();
        plugin.updateUrl = json.value(QStringLiteral("updateUrl")).toString();
        plugin.dir = dir.filePath();
        plugin.enabled = !disabled.contains(plugin.id);
        plugin.settingsSchema = validatedSettingsSchema(json.value(QStringLiteral("settings")));
        // Generic auth capability (#232): "auth" names the provider
        // core can hand a short-lived token for (google today); a
        // manifest may also declare capabilities.authProvider.
        const QJsonObject capsObject = json.value(QStringLiteral("capabilities")).toObject();
        plugin.auth = json.value(QStringLiteral("auth")).toString().trimmed().toLower().left(40);
        if (plugin.auth.isEmpty())
            plugin.auth = capsObject.value(QStringLiteral("authProvider")).toString().trimmed().toLower().left(40);
        plugin.fileExport = json.value(QStringLiteral("fileExport")).toBool() ||
                            capsObject.value(QStringLiteral("fileExport")).toBool();
        plugin.batchTranslate = json.value(QStringLiteral("batchTranslate")).toBool() ||
                                capsObject.value(QStringLiteral("batchTranslate")).toBool();
        // Capabilities: array or object of booleans/strings. Declared
        // capabilities replace type allowlists (#232); undeclared old
        // manifests get type defaults for one release.
        QStringList declaredCaps = jsonStrings(json.value(QStringLiteral("capabilities")).toArray());
        for (auto it = capsObject.constBegin(); it != capsObject.constEnd(); ++it)
            if (it.value().toBool(false) || !it.value().toString().isEmpty())
                declaredCaps << it.key();
        declaredCaps = normalizedCapabilities(declaredCaps);
        plugin.capabilities = declaredCaps.isEmpty()
                                  ? defaultCapabilities(plugin.type, plugin.auth, plugin.batchTranslate)
                                  : declaredCaps;
        if (!plugin.auth.isEmpty() && !plugin.capabilities.contains(QStringLiteral("authProvider")))
            plugin.capabilities << QStringLiteral("authProvider");
        if (plugin.batchTranslate && !plugin.capabilities.contains(QStringLiteral("batchTranslate")))
            plugin.capabilities << QStringLiteral("batchTranslate");
        plugin.category = categoryOf(plugin.type, json.value(QStringLiteral("kind")).toString(),
                                     json.value(QStringLiteral("category")).toString());
        plugin.priority = qBound(-1000, json.value(QStringLiteral("priority")).toInt(0), 1000);
        plugin.retryClass = json.value(QStringLiteral("retryClass")).toString().trimmed().toLower().left(20);
        // Declared modes (#227): [{id,label}] or ["chat",...].
        for (const QJsonValue &mode : json.value(QStringLiteral("modes")).toArray()) {
            if (plugin.modes.size() >= 12)
                break;
            const QJsonObject o = mode.toObject();
            const QString id =
                (o.isEmpty() ? mode.toString() : o.value(QStringLiteral("id")).toString()).trimmed().toLower().left(40);
            QString label = o.value(QStringLiteral("label")).toString().trimmed().left(60);
            if (label.isEmpty())
                label = id;
            if (!id.isEmpty())
                plugin.modes << QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("label"), label}};
        }
        plugin.replaces = jsonStrings(json.value(QStringLiteral("replaces")).toArray());
        plugin.variantAliases = json.value(QStringLiteral("variantAliases")).toObject();
        plugin.retiredSettings = jsonStrings(json.value(QStringLiteral("retiredSettings")).toArray());
        plugin.modelCatalogue = validatedModelCatalogue(json.value(QStringLiteral("modelCatalogue")));
        if (plugin.type == QStringLiteral("speech")) {
            // Engine is a manifest word, not a core allowlist (#228):
            // session/chunk is the contract; whisper/tinyasr are the
            // two engines shipped today.
            plugin.speechEngine = json.value(QStringLiteral("speechEngine")).toString().trimmed().toLower().left(40);
            if (plugin.speechEngine.isEmpty())
                plugin.speechEngine =
                    plugin.id == QStringLiteral("tinyasr") ? QStringLiteral("tinyasr") : QStringLiteral("whisper");
            plugin.sessionMode = json.value(QStringLiteral("sessionMode")).toString().trimmed().toLower();
            if (plugin.sessionMode != QStringLiteral("session") && plugin.sessionMode != QStringLiteral("chunk"))
                plugin.sessionMode = plugin.speechEngine == QStringLiteral("tinyasr") ? QStringLiteral("session")
                                                                                      : QStringLiteral("chunk");
            if (!plugin.capabilities.contains(QStringLiteral("downloadableModels")))
                plugin.capabilities << QStringLiteral("downloadableModels");
        }
        const QJsonObject game = json.value(QStringLiteral("game")).toObject();
        plugin.gameKind = game.value(QStringLiteral("kind")).toString().trimmed().toLower().left(40);
        if (plugin.gameKind.isEmpty())
            plugin.gameKind = json.value(QStringLiteral("screenKind")).toString().trimmed().toLower().left(40);
        plugin.gameTab = game.value(QStringLiteral("tab")).toString().trimmed().left(40);
        plugin.gameDescription = game.value(QStringLiteral("description")).toString().trimmed().left(300);
        if (plugin.gameTab.isEmpty())
            plugin.gameTab = plugin.name.left(40);
        if (plugin.type == QStringLiteral("theme"))
            plugin.theme = validatedTheme(json.value(QStringLiteral("theme")), dir.filePath());
        // Only a source add-on must claim hosts. Every other type —
        // including a type core has never seen, with a declared
        // category/capabilities — needs none (#232).
        const bool needsHosts = plugin.type == QStringLiteral("source");
        // Screen kinds core can render; a game declaring another kind
        // still lists (its tab shows a plain message) instead of
        // vanishing, but match/recall/choices/input/statistics run.
        const bool entryOk = plugin.type == QStringLiteral("theme")
                                 ? plugin.entryType.isEmpty() && plugin.entryFile.isEmpty() &&
                                       !plugin.theme.isEmpty() && !themeDirHasDisallowedFile(dir.filePath())
                                 : safeEntryFile(plugin.entryFile);
        if (!safePluginId(plugin.id) || plugin.name.isEmpty() || plugin.type.isEmpty() ||
            (needsHosts && plugin.hosts.isEmpty()) || !entryOk ||
            json.value(QStringLiteral("apiVersion")).toInt() != kApiVersion)
            continue;
        // Signed-install marker written by installPackageFile after a
        // verified signed download (#234).
        plugin.signedInstall = QFileInfo::exists(dir.filePath() + QStringLiteral("/.langplayer-signed.json"));
        if (plugin.signedInstall) {
            QFile marker(dir.filePath() + QStringLiteral("/.langplayer-signed.json"));
            if (marker.open(QIODevice::ReadOnly)) {
                const QJsonObject flags =
                    QJsonDocument::fromJson(marker.readAll()).object().value(QStringLiteral("flags")).toObject();
                plugin.freeAddon = flags.value(QStringLiteral("free")).toBool();
                plugin.hidden = flags.value(QStringLiteral("hidden")).toBool(false);
                plugin.autoInstall = flags.value(QStringLiteral("autoInstall")).toBool();
            }
        }
        if (!plugin.signedInstall && !policyMigrated) {
            QFile marker(dir.filePath() + QStringLiteral("/.langplayer-signed.json"));
            if (marker.open(QIODevice::WriteOnly))
                marker.write("{\"legacy\":true}\n");
            plugin.signedInstall = true;
        }
        const bool devOverride = EnvGate::devEnv("LANGPLAYER_ALLOW_UNSIGNED_PLUGINS") == QStringLiteral("1");
        plugin.policyBlocked = !plugin.signedInstall && !unsignedMayRun(EnvGate::productionBuild(), devOverride);
        m_plugins << plugin;
    }
    if (!policyMigrated) {
        policySettings.setValue(QStringLiteral("plugins/policyMigrated"), true);
        policySettings.sync();
    }
    // Retired settings declared by the add-on itself (#235) replace
    // core id special cases: e.g. a subtitle-search add-on that no
    // longer asks for a key declares retiredSettings:["apiKey"] and
    // any stored own key is deleted so it can never be passed again.
    // Legacy one-off: the shipped OpenSubtitles manifest predates the
    // declaration, so its apiKey is retired when undeclared — scoped
    // by type+key, expiring with that manifest update.
    for (const Plugin &plugin : m_plugins) {
        QStringList retired = plugin.retiredSettings;
        if (plugin.type == QStringLiteral("subtitle-search") && !retired.contains(QStringLiteral("apiKey"))) {
            bool declares = false;
            for (const QJsonValue &item : plugin.settingsSchema)
                declares =
                    declares || item.toObject().value(QStringLiteral("key")).toString() == QStringLiteral("apiKey");
            if (!declares)
                retired << QStringLiteral("apiKey");
        }
        for (const QString &key : retired) {
            SecretStore::instance()->remove(QStringLiteral("plugin/%1/%2").arg(plugin.id, key),
                                            QStringLiteral("pluginSettings/%1/%2").arg(plugin.id, key));
            QSettings().remove(QStringLiteral("pluginSettings/%1/%2").arg(plugin.id, key));
        }
    }
    // Voice choice migration (#229): stored "voice" meant the one
    // voice add-on; name it by id once it is known.
    if (AppSettings::instance()->speechProvider() == QStringLiteral("voice")) {
        for (const Plugin &plugin : m_plugins)
            if (plugin.type == QStringLiteral("voice")) {
                AppSettings::instance()->setSpeechProvider(plugin.id);
                break;
            }
    }
    migrateGlassVariant();
    // A removed voice add-on must not leave its language list and sizes
    // behind for a later add-on with the same id.
    for (auto it = m_voiceCatalogues.begin(); it != m_voiceCatalogues.end();) {
        bool installed = false;
        for (const Plugin &plugin : m_plugins)
            installed = installed || plugin.id == it.key();
        it = installed ? std::next(it) : m_voiceCatalogues.erase(it);
    }
    if (!voiceAvailable() && !m_voiceBusy && !m_voiceLanguages.isEmpty()) {
        m_voiceLanguages.clear();
        m_voiceStatus.clear();
        emit voiceLanguagesChanged();
    }
    applyActiveThemeFont();
    emit changed();
}

QVariantList Plugins::plugins() const
{
    QVariantList out;
    for (const Plugin &p : m_plugins) {
        // Masked setting values for QML (#233): password values never
        // enter the QML model; only their presence does.
        QVariantMap values = pluginSettings(p).toVariantMap();
        QVariantMap secrets;
        QJsonArray schema = p.settingsSchema;
        for (int i = 0; i < schema.size(); ++i) {
            QJsonObject field = schema.at(i).toObject();
            const QString key = field.value(QStringLiteral("key")).toString();
            if (field.value(QStringLiteral("type")).toString() == QStringLiteral("password")) {
                secrets.insert(key, !values.value(key).toString().isEmpty());
                values.insert(key, QString());
            }
            if (field.value(QStringLiteral("optionsAction")).toBool(false)) {
                const QJsonArray dynamic = m_dynamicOptions.value(p.id + u'/' + key);
                if (!dynamic.isEmpty())
                    field.insert(QStringLiteral("options"), dynamic);
                schema.replace(i, field);
            }
        }
        QVariantList catalogue;
        for (const QJsonValue &item : p.modelCatalogue) {
            QVariantMap row = item.toObject().toVariantMap();
            row.insert(QStringLiteral("installed"), QFileInfo::exists(catalogueItemPath(p.id, item.toObject())));
            catalogue << row;
        }
        out << QVariantMap{
            {QStringLiteral("id"), p.id},
            {QStringLiteral("name"), p.name},
            {QStringLiteral("version"), p.version},
            {QStringLiteral("author"), p.author},
            {QStringLiteral("hosts"), p.hosts.join(QStringLiteral(", "))},
            {QStringLiteral("type"), p.type},
            {QStringLiteral("category"), p.category},
            {QStringLiteral("capabilities"), p.capabilities},
            {QStringLiteral("modes"), p.modes.toVariantList()},
            {QStringLiteral("languages"), p.languages.join(QStringLiteral(", "))},
            {QStringLiteral("permissions"), p.permissions.join(QStringLiteral(", "))},
            {QStringLiteral("enabled"), p.enabled && !p.policyBlocked},
            {QStringLiteral("policyBlocked"), p.policyBlocked},
            {QStringLiteral("signedInstall"), p.signedInstall},
            {QStringLiteral("settings"), schema.toVariantList()},
            {QStringLiteral("settingValues"), values},
            {QStringLiteral("settingSecrets"), secrets},
            {QStringLiteral("auth"), p.auth},
            {QStringLiteral("fileExport"), p.fileExport},
            {QStringLiteral("batchTranslate"), p.batchTranslate},
            {QStringLiteral("gameKind"), p.gameKind},
            {QStringLiteral("gameTab"), p.gameTab},
            {QStringLiteral("gameDescription"), p.gameDescription},
            {QStringLiteral("modelCatalogue"), catalogue},
            {QStringLiteral("themeVariants"), p.theme.value(QStringLiteral("variants")).toArray().toVariantList()},
            {QStringLiteral("themeFontFamily"),
             p.theme.value(QStringLiteral("font")).toObject().value(QStringLiteral("family")).toString()},
            {QStringLiteral("free"), p.freeAddon},
            {QStringLiteral("hidden"), p.hidden},
            {QStringLiteral("autoInstall"), p.autoInstall},
            {QStringLiteral("allowed"), addonAllowed(p)},
            {QStringLiteral("canUpdate"), true}};
    }
    return out;
}

const Plugins::Plugin *Plugins::match(const QUrl &url) const
{
    // Per-host preferred source first, then priority, then install
    // order (#230). Session tries the next provider on failure.
    const QString host = url.host();
    if (host.isEmpty())
        return nullptr;
    const QList<Plugin> providers = providersFor(QStringLiteral("source:") + host.toLower());
    if (providers.isEmpty())
        return nullptr;
    return pluginOfType(QStringLiteral("source"), providers.first().id);
}

bool Plugins::languageMatches(const QStringList &languages, const QString &lang)
{
    return languageScore(languages, lang) >= 0;
}

const Plugins::Plugin *Plugins::voicePluginFor(const QString &lang) const
{
    // The user's chosen voice add-on (by id) wins when it covers the
    // language; then the preferred voice provider; then the best
    // language match (exact locale > base > claim-all), install order
    // breaking ties — today's choice when nothing is preferred (#229).
    const QString chosen = AppSettings::instance()->speechProvider();
    const QList<Plugin> voices = providersFor(QStringLiteral("voice"));
    const Plugin *best = nullptr;
    int bestScore = -1;
    for (const Plugin &voice : voices) {
        const int score = languageScore(voice.languages, lang);
        if (score < 0)
            continue;
        if (voice.id == chosen)
            return pluginOfType(QStringLiteral("voice"), voice.id);
        if (score > bestScore) {
            bestScore = score;
            best = pluginOfType(QStringLiteral("voice"), voice.id);
        }
    }
    return best;
}

void Plugins::speak(const Plugin &plugin, const QString &text, const QString &lang,
                    std::function<void(bool, const QString &)> done)
{
    // Full locale is sent (#229); older add-ons read the base code
    // from it exactly as before.
    const QString locale = lang.trimmed().replace(u'_', u'-');
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("speak")},
                              {QStringLiteral("text"), text},
                              {QStringLiteral("lang"), locale.isEmpty() ? QStringLiteral("en") : locale}};
    runPlugin(plugin, request, kSpeakTimeoutMs, [done](const QJsonObject &json, const QString &error) {
        if (error.isEmpty() && json.value(QStringLiteral("ok")).toBool())
            done(true, {});
        else {
            // Structured error code first (#229); the plain message
            // rides along for display, never sniffed for meaning.
            QString message = error.isEmpty() ? json.value(QStringLiteral("message")).toString() : error;
            const QString code = json.value(QStringLiteral("errorCode")).toString().trimmed();
            if (!code.isEmpty())
                message = code + u'\n' + message;
            done(false, message);
        }
    });
}

const Plugins::Plugin *Plugins::voicePlugin() const
{
    const QList<Plugin> voices = providersFor(QStringLiteral("voice"));
    if (voices.isEmpty())
        return nullptr;
    const QString chosen = AppSettings::instance()->speechProvider();
    for (const Plugin &voice : voices)
        if (voice.id == chosen)
            return pluginOfType(QStringLiteral("voice"), voice.id);
    return pluginOfType(QStringLiteral("voice"), voices.first().id);
}

void Plugins::setVoiceState(bool busy, const QString &status)
{
    m_voiceBusy = busy;
    m_voiceStatus = status;
    emit voiceLanguagesChanged();
}

QVariantMap Plugins::liveState(const QString &text, LiveStatus::Kind kind)
{
    LiveStatus live;
    live.set(text, kind);
    QVariantMap state = live.toMap();
    state.insert(QStringLiteral("status"), text);
    return state;
}

void Plugins::setVoiceStateFor(const QString &pluginId, const QString &status, LiveStatus::Kind kind)
{
    const bool busy = kind == LiveStatus::Kind::Working;
    m_voiceStates.insert(pluginId, liveState(status, kind));
    emit voiceStatesChanged();
    // Singular mirrors follow the chosen/preferred voice add-on.
    const Plugin *voice = voicePlugin();
    if (voice && voice->id == pluginId) {
        m_voiceBusy = busy;
        m_voiceStatus = status;
        m_voiceLanguages = m_voiceCatalogues.value(pluginId);
    }
    emit voiceLanguagesChanged();
}

QVariantMap Plugins::voiceCatalogues() const
{
    QVariantMap out;
    for (auto it = m_voiceCatalogues.constBegin(); it != m_voiceCatalogues.constEnd(); ++it)
        out.insert(it.key(), it.value());
    return out;
}

QVariantMap Plugins::voiceStates() const
{
    QVariantMap out;
    for (auto it = m_voiceStates.constBegin(); it != m_voiceStates.constEnd(); ++it)
        out.insert(it.key(), it.value());
    return out;
}

QVariantList Plugins::voiceCatalogue(const QString &pluginId) const
{
    return m_voiceCatalogues.value(pluginId);
}

QVariantList Plugins::validatedVoiceLanguages(const QJsonObject &answer, const QString &pluginId,
                                              const QString &pluginName)
{
    static const QRegularExpression codePattern(QStringLiteral("^[A-Za-z]{2,3}(-[A-Za-z0-9]{2,8})*$"));
    QVariantList out;
    QStringList seen;
    for (const QJsonValue &item : answer.value(QStringLiteral("languages")).toArray()) {
        if (out.size() >= 200)
            break;
        const QJsonObject row = item.toObject();
        const QString code = row.value(QStringLiteral("code")).toString().trimmed();
        if (!codePattern.match(code).hasMatch() || seen.contains(code, Qt::CaseInsensitive))
            continue;
        seen << code;
        QString name = row.value(QStringLiteral("name")).toString().trimmed().left(80);
        if (name.isEmpty())
            name = code;
        const qint64 sizeBytes = qBound<qint64>(0, row.value(QStringLiteral("sizeBytes")).toVariant().toLongLong(),
                                                qint64(4) * 1024 * 1024 * 1024);
        out << QVariantMap{{QStringLiteral("pluginId"), pluginId},
                           {QStringLiteral("pluginName"), pluginName},
                           {QStringLiteral("code"), code},
                           {QStringLiteral("name"), name},
                           {QStringLiteral("sizeBytes"), sizeBytes},
                           {QStringLiteral("downloaded"), row.value(QStringLiteral("downloaded")).toBool(false)}};
    }
    return out;
}

void Plugins::refreshVoiceLanguages(const QString &pluginId)
{
    refreshVoiceLanguagesKeeping({}, LiveStatus::Kind::Done, pluginId);
}

void Plugins::refreshVoiceLanguagesKeeping(const QString &statusAfter, LiveStatus::Kind kindAfter,
                                           const QString &pluginId)
{
    // Per-plugin catalogue (#229): only add-ons declaring
    // downloadableVoices are asked; a speak-only voice add-on gets no
    // broken download UI.
    const Plugin *voice = pluginId.isEmpty() ? voicePlugin() : pluginOfType(QStringLiteral("voice"), pluginId);
    if (!voice || !hasCapability(*voice, QStringLiteral("downloadableVoices"))) {
        if (pluginId.isEmpty() && (!m_voiceLanguages.isEmpty() || !m_voiceStatus.isEmpty())) {
            m_voiceLanguages.clear();
            setVoiceState(false, {});
        }
        return;
    }
    if (m_voiceStates.value(voice->id).value(QStringLiteral("busy")).toBool())
        return;
    const Plugin plugin = *voice;
    setVoiceStateFor(plugin.id, statusAfter.isEmpty() ? tr("Checking the voices of %1…").arg(plugin.name) : statusAfter,
                     LiveStatus::Kind::Working);
    runPlugin(plugin, QJsonObject{{QStringLiteral("action"), QStringLiteral("status")}}, kVoiceStatusTimeoutMs,
              [this, plugin, statusAfter, kindAfter](const QJsonObject &json, const QString &error) {
                  const bool ok = error.isEmpty() && json.value(QStringLiteral("ok")).toBool();
                  if (ok)
                      m_voiceCatalogues.insert(plugin.id, validatedVoiceLanguages(json, plugin.id, plugin.name));
                  if (!statusAfter.isEmpty())
                      setVoiceStateFor(plugin.id, statusAfter, kindAfter);
                  else if (ok)
                      setVoiceStateFor(plugin.id, {}, LiveStatus::Kind::Done);
                  else
                      setVoiceStateFor(plugin.id, tr("Could not check the voices of %1. Try again.").arg(plugin.name),
                                       LiveStatus::Kind::Problem);
              });
}

qint64 Plugins::partialDownloadBytes(const QString &dir, const QDateTime &since)
{
    qint64 bytes = -1;
    QDirIterator it(dir, {QStringLiteral("*.part*")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo info = it.nextFileInfo();
        if (info.lastModified() >= since)
            bytes = qMax(bytes, info.size());
    }
    return bytes;
}

void Plugins::watchVoiceDownload(const Plugin &plugin, qint64 sizeBytes)
{
    // The add-on does the download and answers only when it is done, so
    // the percentage comes from its growing ".part" file (docs/PLUGINS.md).
    // No such file, or no known size: the message shows no number.
    if (sizeBytes <= 0)
        return;
    const int serial = m_voiceStates.value(plugin.id).value(QStringLiteral("serial")).toInt();
    const QString dir = QDir(plugin.dir).filePath(QStringLiteral("../../plugin-data/") + plugin.id);
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this,
            [this, timer, serial, dir, sizeBytes, id = plugin.id, since = QDateTime::currentDateTime()] {
                QVariantMap state = m_voiceStates.value(id);
                if (state.value(QStringLiteral("serial")).toInt() != serial) {
                    timer->deleteLater();
                    return;
                }
                LiveStatus live;
                live.kind = LiveStatus::Kind::Working;
                live.percent = state.value(QStringLiteral("percent")).toInt();
                if (!live.setProgress(partialDownloadBytes(dir, since), sizeBytes))
                    return;
                state.insert(QStringLiteral("percent"), live.percent);
                m_voiceStates.insert(id, state);
                emit voiceStatesChanged();
            });
    timer->start(500);
}

void Plugins::downloadVoice(const QString &lang, const QString &pluginId)
{
    changeVoice(lang, true, pluginId);
}

void Plugins::removeVoice(const QString &lang, const QString &pluginId)
{
    changeVoice(lang, false, pluginId);
}

void Plugins::changeVoice(const QString &lang, bool download, const QString &pluginId)
{
    const Plugin *voice = pluginId.isEmpty() ? voicePlugin() : pluginOfType(QStringLiteral("voice"), pluginId);
    if (!voice || m_voiceStates.value(voice->id).value(QStringLiteral("busy")).toBool())
        return;
    QString code;
    QString name;
    qint64 sizeBytes = 0;
    for (const QVariant &item : m_voiceCatalogues.value(voice->id)) {
        const QVariantMap row = item.toMap();
        if (row.value(QStringLiteral("code")).toString().compare(lang.trimmed(), Qt::CaseInsensitive) == 0) {
            code = row.value(QStringLiteral("code")).toString();
            name = row.value(QStringLiteral("name")).toString();
            sizeBytes = row.value(QStringLiteral("sizeBytes")).toLongLong();
            break;
        }
    }
    if (code.isEmpty())
        return;
    const Plugin plugin = *voice;
    setVoiceStateFor(plugin.id,
                     download ? tr("Downloading the %1 voice…").arg(name) : tr("Removing the %1 voice…").arg(name),
                     LiveStatus::Kind::Working);
    if (download)
        watchVoiceDownload(plugin, sizeBytes);
    const QJsonObject request{
        {QStringLiteral("action"), download ? QStringLiteral("download") : QStringLiteral("remove")},
        {QStringLiteral("lang"), code}};
    runPlugin(
        plugin, request, download ? kVoiceDownloadTimeoutMs : kVoiceRemoveTimeoutMs,
        [this, plugin, name, download](const QJsonObject &json, const QString &error) {
            const bool ok = error.isEmpty() && json.value(QStringLiteral("ok")).toBool();
            const QString message =
                ok ? (download ? tr("The %1 voice is ready.").arg(name) : tr("The %1 voice was removed.").arg(name))
                   : (download ? tr("Could not download the %1 voice. Check your connection and try again.").arg(name)
                               : tr("Could not remove the %1 voice. Try again.").arg(name));
            const auto kind = ok ? LiveStatus::Kind::Done : LiveStatus::Kind::Problem;
            m_voiceStates.insert(plugin.id, liveState(message, kind));
            refreshVoiceLanguagesKeeping(message, kind, plugin.id);
        });
}

void Plugins::migrateGlassVariant()
{
    // Manifest-declared variant aliases (#235): a theme that dropped a
    // variant declares variantAliases {"glass": {"pluginId": "...",
    // "variant": "..."}} (or replaces: [ids] on the successor), and
    // core moves the stored choice generically — no theme id or name
    // in core. The legacy Glass move (#162) stays as a fallback for
    // theme manifests that predate the declaration.
    AppSettings *settings = AppSettings::instance();
    const QString activeId = settings->activeThemeId();
    if (activeId.isEmpty())
        return;
    const Plugin *active = nullptr;
    for (const Plugin &p : m_plugins)
        if (p.enabled && p.type == QStringLiteral("theme") && p.id == activeId)
            active = &p;
    if (!active || active->theme.isEmpty())
        return;
    const QString chosen = QSettings()
                               .value(QStringLiteral("pluginSettings/%1/variant").arg(active->id),
                                      pluginSettings(*active).value(QStringLiteral("variant")).toString())
                               .toString();
    if (chosen.isEmpty())
        return;
    const QJsonArray variants = active->theme.value(QStringLiteral("variants")).toArray();
    if (variants.isEmpty())
        return;
    for (const QJsonValue &item : variants)
        if (item.toObject().value(QStringLiteral("id")).toString() == chosen)
            return; // Still offered; nothing to move.
    QString successorId;
    QString successorVariant;
    const QJsonObject alias = active->variantAliases.value(chosen).toObject();
    successorId = alias.value(QStringLiteral("pluginId")).toString();
    successorVariant = alias.value(QStringLiteral("variant")).toString();
    if (successorId.isEmpty()) {
        // A successor theme may declare replaces + the alias itself.
        for (const Plugin &p : m_plugins) {
            if (!p.enabled || p.type != QStringLiteral("theme") || !p.replaces.contains(activeId))
                continue;
            const QJsonObject own = p.variantAliases.value(chosen).toObject();
            successorId = p.id;
            successorVariant = own.value(QStringLiteral("variant")).toString();
            break;
        }
    }
    if (successorId.isEmpty() && chosen == QStringLiteral("glass")) {
        // Legacy #162 fallback, expiring when the shipped themes
        // declare variantAliases/replaces.
        const QString lowerId = activeId.toLower();
        if (lowerId.contains(QStringLiteral("tokyo")) || lowerId.contains(QStringLiteral("catppuccin"))) {
            for (const Plugin &p : m_plugins)
                if (p.enabled && p.type == QStringLiteral("theme") &&
                    p.id == QStringLiteral("org.langplayer.theme.glass"))
                    successorId = p.id;
        }
    }
    QSettings stored;
    stored.setValue(QStringLiteral("pluginSettings/%1/variant").arg(active->id),
                    variants.first().toObject().value(QStringLiteral("id")).toString());
    if (!successorId.isEmpty() && !successorVariant.isEmpty())
        stored.setValue(QStringLiteral("pluginSettings/%1/variant").arg(successorId), successorVariant);
    stored.sync();
    if (!successorId.isEmpty())
        settings->setActiveThemeId(successorId);
}

const Plugins::Plugin *Plugins::translatePluginFor(const QString &source, const QString &target) const
{
    // Preferred provider for this language pair (then for translation
    // in general) first; otherwise a provider naming both languages
    // beats a claim-all one, install order breaking ties — today's
    // automatic choice (#227).
    const QString pair = QStringLiteral("translate:") + source.trimmed().toLower() + u'>' + target.trimmed().toLower();
    const QList<Plugin> providers = providersFor(pair);
    const Plugin *best = nullptr;
    int bestScore = -1;
    for (const Plugin &plugin : providers) {
        const int score = languageScore(plugin.languages, source) + languageScore(plugin.languages, target);
        if (score > bestScore) {
            bestScore = score;
            best = pluginOfType(QStringLiteral("translate"), plugin.id);
            // providersFor already put the preferred provider first;
            // a preferred provider that covers the pair wins outright.
            if (plugin.id == preferredProvider(pair) || plugin.id == preferredProvider(QStringLiteral("translate")))
                return best;
        }
    }
    return best;
}

void Plugins::translate(const Plugin &plugin, const QString &text, const QString &source, const QString &target,
                        std::function<void(const QString &, const QString &)> done)
{
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("translate")},
                              {QStringLiteral("text"), text},
                              {QStringLiteral("source"), source},
                              {QStringLiteral("target"), target}};
    runPlugin(plugin, request, kTranslateTimeoutMs, [done](const QJsonObject &json, const QString &error) {
        // Only an explicit ok with real text counts as a translation;
        // anything else is a plain failure for the caller to report.
        const QString translated = json.value(QStringLiteral("text")).toString().trimmed();
        if (error.isEmpty() && json.value(QStringLiteral("ok")).toBool() && !translated.isEmpty())
            done(translated, {});
        else
            done({}, error.isEmpty() ? Plugins::tr("The translation add-on could not translate that.") : error);
    });
}

QStringList Plugins::validatedBatchTranslations(const QJsonObject &answer, qsizetype expectedCount)
{
    if (!answer.value(QStringLiteral("ok")).toBool() || expectedCount <= 0 || expectedCount > 10)
        return {};
    const QJsonArray texts = answer.value(QStringLiteral("texts")).toArray();
    if (texts.size() != expectedCount)
        return {};
    QStringList out;
    out.reserve(texts.size());
    for (const QJsonValue &value : texts) {
        const QString text = value.toString().trimmed();
        // A missing, empty or runaway entry breaks count/order trust:
        // reject the whole batch so core can fall back one by one.
        if (text.isEmpty() || text.size() > 4000)
            return {};
        out << text;
    }
    return out;
}

void Plugins::translateMany(const Plugin &plugin, const QStringList &texts, const QString &source,
                            const QString &target, std::function<void(const QStringList &, const QString &)> done)
{
    QJsonArray array;
    for (const QString &text : texts)
        array.append(text);
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("translateMany")},
                              {QStringLiteral("texts"), array},
                              {QStringLiteral("source"), source},
                              {QStringLiteral("target"), target}};
    runPlugin(plugin, request, kTranslateBatchTimeoutMs,
              [done, count = texts.size()](const QJsonObject &json, const QString &error) {
                  const QStringList translated =
                      error.isEmpty() ? validatedBatchTranslations(json, count) : QStringList{};
                  if (!translated.isEmpty())
                      done(translated, {});
                  else
                      done({}, error.isEmpty() ? Plugins::tr("The translation add-on could not translate that batch.")
                                               : error);
              });
}

const Plugins::Plugin *Plugins::contextPlugin() const
{
    const QList<Plugin> providers = providersFor(QStringLiteral("context"));
    return providers.isEmpty() ? nullptr : pluginOfType(QStringLiteral("context"), providers.first().id);
}

void Plugins::explain(const Plugin &plugin, const QJsonObject &request,
                      std::function<void(const QString &, const QString &)> done)
{
    runPlugin(plugin, request, kContextTimeoutMs, [done](const QJsonObject &json, const QString &error) {
        const QString text = json.value(QStringLiteral("text")).toString().trimmed();
        if (error.isEmpty() && json.value(QStringLiteral("ok")).toBool() && !text.isEmpty())
            done(text, {});
        else
            done({}, error.isEmpty() ? Plugins::tr("The word help add-on could not explain that.") : error);
    });
}

void Plugins::setStatus(const QString &text, LiveStatus::Kind kind)
{
    m_busy = kind == LiveStatus::Kind::Working;
    m_live.set(text, kind);
    emit statusChanged();
}

void Plugins::resolve(const Plugin &plugin, const QString &url, int qualityHeight,
                      std::function<void(const QJsonObject &, const QString &)> done)
{
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("resolve")},
                              {QStringLiteral("url"), url},
                              {QStringLiteral("qualityHeight"), qualityHeight}};
    runPlugin(plugin, request, kResolveTimeoutMs, std::move(done));
}

void Plugins::fetchSubtitle(const Plugin &plugin, const QString &url, const QString &language, bool autoGenerated,
                            std::function<void(const QString &, const QString &)> done, bool translated)
{
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("subtitle")},
                              {QStringLiteral("url"), url},
                              {QStringLiteral("language"), language},
                              {QStringLiteral("auto"), autoGenerated},
                              {QStringLiteral("translated"), translated}};
    runPlugin(plugin, request, 120000, [done](const QJsonObject &json, const QString &error) {
        const QString text = json.value(QStringLiteral("text")).toString();
        if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool() || text.isEmpty())
            done(QString(), error.isEmpty() ? QObject::tr("The add-on could not download those subtitles.") : error);
        else
            done(text, QString());
    });
}

void Plugins::runSetupAfterInstall(const Plugin &plugin, const QString &version)
{
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("setup")}};
    runPlugin(
        plugin, request, kSetupTimeoutMs,
        [this, name = plugin.name, version](const QJsonObject &json, const QString &error) {
            // Non-fatal either way, and plain words only: the plugin's
            // own message may name the tools it prepares, which the
            // user never needs to see. On failure the first resolve
            // retries setup exactly as before this hook existed. A
            // failed one-time Python download is ours, not the
            // plugin's, so that one is shown as-is.
            if (error.isEmpty() && json.value(QStringLiteral("ok")).toBool())
                setStatus(tr("Installed %1 %2.").arg(name, version));
            else if (m_pythonDownloadFailed)
                setStatus(tr("Installed %1 %2. %3").arg(name, version, error), LiveStatus::Kind::Problem);
            else
                setStatus(tr("Installed %1 %2. Setup will finish when you first use it.").arg(name, version));
        },
        true);
}

bool Plugins::installDownloadedPython(const QString &path, const QString &downloadedSha256, QString *error)
{
    if (!Archive::checksumMatches(downloadedSha256, pythonDownloadSha256(), true)) {
        *error = tr("Could not get add-ons ready. Check your internet and try again.");
        return false;
    }
    QList<Archive::ZipEntry> entries;
    const auto hasEntry = [&entries](const QString &name) {
        for (const Archive::ZipEntry &entry : entries)
            if (entry.name == name)
                return true;
        return false;
    };
    // The embeddable archive is flat; require its real pieces so a
    // truncated or wrong archive never leaves a half runtime behind.
    // (A test archive only has to provide python.exe.)
    const bool testArchive = !EnvGate::devEnv("LANGPLAYER_PYTHON_DOWNLOAD_URL").isEmpty();
    if (!Archive::listZipEntries(path, &entries, error) || !hasEntry(QStringLiteral("python.exe")) ||
        (!testArchive && (!hasEntry(QStringLiteral("python313.dll")) || !hasEntry(QStringLiteral("python313.zip")) ||
                          !hasEntry(QStringLiteral("LICENSE.txt"))))) {
        *error = tr("Could not get add-ons ready. Check your internet and try again.");
        return false;
    }
    // Staged beside the destination and swapped in only when complete,
    // extracted streamed like every other package (#185).
    if (!Archive::stageAndSwapZip(path, entries, {}, downloadedPythonDir(), QStringLiteral("python.exe"), error)) {
        *error = tr("Could not get add-ons ready. Check your internet and try again.");
        return false;
    }
    return true;
}

void Plugins::ensurePython(bool announce, std::function<void(const QString &, const QString &)> done)
{
    // Already installed wins: no download, ever, when a usable system
    // Python exists (Palash's condition for option B).
    const QString system = systemPython();
    if (!system.isEmpty()) {
        done(system, {});
        return;
    }
    const QString downloaded = downloadedPythonPath();
    if (!downloaded.isEmpty()) {
        done(downloaded, {});
        return;
    }
#if !defined(Q_OS_WIN)
    // The embeddable runtime is a Windows build. Other platforms keep
    // using the system Python they already ship with; a test override
    // may still exercise the download path there.
    if (EnvGate::devEnv("LANGPLAYER_PYTHON_DOWNLOAD_URL").isEmpty()) {
        done({}, {});
        return;
    }
#endif
    m_pythonWaiters << done;
    if (m_pythonDownloading)
        return;
    m_pythonDownloading = true;
    m_pythonDownloadFailed = false;
    if (announce)
        setStatus(tr("Getting add-ons ready (one time, about 11 MB)…"), LiveStatus::Kind::Working);
    QNetworkRequest request{QUrl(pythonDownloadUrl())};
    request.setTransferTimeout(120000);
    const QString partial = partialDownloadPath();
    StreamDownload::Download::start(
        Network::shared(), request, partial, kMaxPythonBytes, this,
        [this, partial](const StreamDownload::Result &result) {
            m_pythonDownloading = false;
            const QList<std::function<void(const QString &, const QString &)>> waiters = m_pythonWaiters;
            m_pythonWaiters.clear();
            QString error;
            const bool ok = result.ok && installDownloadedPython(partial, result.sha256, &error);
            m_pythonDownloadFailed = !ok;
            QFile::remove(partial);
            if (!ok) {
                if (error.isEmpty())
                    error = tr("Could not get add-ons ready. Check your internet and try again.");
                for (const auto &waiter : waiters)
                    waiter({}, error);
                return;
            }
            const QString exe = downloadedPythonPath();
            for (const auto &waiter : waiters)
                waiter(exe, exe.isEmpty() ? error : QString());
        });
}

void Plugins::runPlugin(const Plugin &plugin, const QJsonObject &requestIn, int timeoutMs,
                        std::function<void(const QJsonObject &, const QString &)> done, bool announcePythonDownload)
{
    // Every add-on run needs Pro, whatever the type — except a
    // free-flagged catalog add-on (#255), which also runs signed-in
    // Free. Setup after a free auto-install lands here too.
    if (!addonAllowed(plugin)) {
        done({}, ProService::lockedMessage());
        return;
    }
    if (plugin.policyBlocked) {
        done({}, tr("That add-on was not installed through LangPlayer, so it cannot run. "
                    "Install it from Settings → Add-ons."));
        return;
    }
    // Themes are data only and must never be run, whatever asks (#150).
    if (plugin.type == QStringLiteral("theme")) {
        done({}, tr("A theme add-on only changes colours and font; it cannot run."));
        return;
    }
    // Generic add-on settings ride along on every request (setup too),
    // unless the caller already set them.
    QJsonObject request = requestIn;
    if (!plugin.settingsSchema.isEmpty() && !request.contains(QStringLiteral("settings")))
        request.insert(QStringLiteral("settings"), pluginSettings(plugin));
    const QString entry = QDir::toNativeSeparators(QDir(plugin.dir).filePath(plugin.entryFile));
    if (plugin.entryType == u"python") {
        // Installing (setup) or first using a Python add-on is the one
        // moment Python may be downloaded, and only if none is
        // installed already. The plugin timeout starts after that, so
        // a slow one-time download does not eat the speak/translate
        // budget.
        ensurePython(announcePythonDownload, [this, plugin, request, timeoutMs, done, entry](const QString &python,
                                                                                             const QString &error) {
            if (python.isEmpty()) {
                done({},
                     error.isEmpty()
                         ? tr("The %1 add-on needs %2 installed on this computer.").arg(plugin.name, plugin.entryType)
                         : error);
                return;
            }
            runPluginWithProgram(plugin, request, timeoutMs, python, {entry}, done);
        });
        return;
    }
    QString program;
    QStringList args;
    if (plugin.entryType == u"node") {
        program = QStandardPaths::findExecutable(QStringLiteral("node"));
        args << entry;
    } else {
        program = entry;
    }
    if (program.isEmpty()) {
        done({}, tr("The %1 add-on needs %2 installed on this computer.").arg(plugin.name, plugin.entryType));
        return;
    }
    runPluginWithProgram(plugin, request, timeoutMs, program, args, done);
}

void Plugins::runPluginWithProgram(const Plugin &plugin, const QJsonObject &request, int timeoutMs,
                                   const QString &program, const QStringList &args,
                                   std::function<void(const QJsonObject &, const QString &)> done)
{
    auto *process = new QProcess(this);
    process->setProgram(program);
    process->setArguments(args);
    process->setWorkingDirectory(plugin.dir);
    // Do not hand plugins the app's environment secrets.
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (const QString &key : env.keys()) {
        const QString upper = key.toUpper();
        if (upper.contains(u"KEY") || upper.contains(u"TOKEN") || upper.contains(u"SECRET") ||
            upper.contains(u"PASSWORD"))
            env.remove(key);
    }
    process->setProcessEnvironment(env);
    // Own process group/session, so a timeout or output flood can
    // stop the add-on's children too (#184).
    AddonProcess::prepare(process);

    // Output is accumulated incrementally while the add-on runs and
    // capped there (#184): a buggy or hostile add-on emitting
    // gigabytes is killed at the cap instead of filling memory until
    // it exits. stderr keeps only its first chunk for the plain
    // failure detail; the rest is drained and discarded, with the
    // same hard cap as stdout.
    struct Output {
        QByteArray out;
        QByteArray err;
        qint64 errBytes = 0;
        bool finished = false;
    };
    auto output = std::make_shared<Output>();
    auto finish = [process, done, output](const QJsonObject &json, const QString &error) {
        if (output->finished)
            return;
        output->finished = true;
        if (process->state() == QProcess::NotRunning)
            process->deleteLater();
        else
            connect(process, &QProcess::finished, process, &QObject::deleteLater);
        done(json, error);
    };
    const auto stopRunaway = [process, finish, output, name = plugin.name] {
        if (output->finished)
            return;
        AddonProcess::killTree(process);
        finish({}, tr("The %1 add-on sent too much data, so it was stopped.").arg(name));
    };
    connect(process, &QProcess::readyReadStandardOutput, this, [process, output, stopRunaway] {
        const QByteArray chunk = process->readAllStandardOutput();
        if (output->out.size() + chunk.size() > kMaxOutputBytes) {
            stopRunaway();
            return;
        }
        output->out += chunk;
    });
    connect(process, &QProcess::readyReadStandardError, this, [process, output, stopRunaway] {
        const QByteArray chunk = process->readAllStandardError();
        output->errBytes += chunk.size();
        if (output->errBytes > kMaxStderrBytes) {
            stopRunaway();
            return;
        }
        if (output->err.size() < kKeptStderrBytes)
            output->err += chunk.left(kKeptStderrBytes - output->err.size());
    });
    QTimer::singleShot(timeoutMs, process, [process, finish, output, name = plugin.name] {
        if (output->finished)
            return;
        AddonProcess::killTree(process);
        finish({}, tr("The %1 add-on took too long.").arg(name));
    });
    connect(process, &QProcess::finished, this,
            [process, finish, output, stopRunaway, name = plugin.name](int, QProcess::ExitStatus) {
                // Anything that arrived with the final packet still
                // counts against the caps.
                const QByteArray rest = process->readAllStandardOutput();
                if (output->out.size() + rest.size() > kMaxOutputBytes) {
                    stopRunaway();
                    return;
                }
                output->out += rest;
                const QByteArray restErr = process->readAllStandardError();
                output->errBytes += restErr.size();
                if (output->errBytes > kMaxStderrBytes) {
                    stopRunaway();
                    return;
                }
                if (output->err.size() < kKeptStderrBytes)
                    output->err += restErr.left(kKeptStderrBytes - output->err.size());
                const QJsonObject json = QJsonDocument::fromJson(output->out).object();
                if (!json.isEmpty()) {
                    const QString error = json.value(QStringLiteral("message")).toString();
                    if (json.contains(QStringLiteral("error")))
                        // Keep the answer beside the error: a quota refusal
                        // carries its remaining-downloads counter there (#165).
                        // Callers check the error first, as before.
                        finish(json, error.isEmpty() ? tr("The %1 add-on could not do that.").arg(name) : error);
                    else
                        finish(json, {});
                    return;
                }
                const QString detail = QString::fromUtf8(output->err).trimmed().left(200);
                finish({}, detail.isEmpty() ? tr("The %1 add-on failed.").arg(name)
                                            : tr("The %1 add-on failed.").arg(name, detail));
            });
    connect(process, &QProcess::errorOccurred, this, [finish, name = plugin.name](QProcess::ProcessError) {
        finish({}, tr("The %1 add-on could not start.").arg(name));
    });

    process->start();
    process->write(QJsonDocument(request).toJson(QJsonDocument::Compact));
    process->closeWriteChannel();
}

bool Plugins::installPackageFile(const QString &path, const QString &downloadedSha256, const QString &expectedSha256,
                                 QString *error, bool requireChecksum, const QJsonObject &catalogFlags)
{
    if (QFileInfo(path).size() > kMaxPackageBytes) {
        *error = tr("The add-on download is too large.");
        return false;
    }
    QString actualSha256 = downloadedSha256;
    if (actualSha256.isEmpty() && !expectedSha256.trimmed().isEmpty())
        actualSha256 = Archive::sha256OfFile(path);
    if (!Archive::checksumMatches(actualSha256, expectedSha256, requireChecksum)) {
        *error = expectedSha256.trimmed().isEmpty()
                     ? tr("That add-on download could not be checked, so it was not installed.")
                     : tr("The add-on download was damaged. Please try again.");
        return false;
    }
    QList<Archive::ZipEntry> entries;
    if (!Archive::listZipEntries(path, &entries, error)) {
        // The archive reader's generic wording, in plugin terms.
        // Not a zip file at all: say so in add-on words. Checked by the
        // file itself, not by the reader's message.
        QFile zip(path);
        if (zip.open(QIODevice::ReadOnly) && !zip.read(4).startsWith("PK"))
            *error = tr("That file is not an add-on.");
        return false;
    }
    const auto findEntry = [&entries](const QString &name) -> const Archive::ZipEntry * {
        for (const Archive::ZipEntry &entry : entries)
            if (entry.name == name)
                return &entry;
        return nullptr;
    };
    // Manifest may sit at the root or inside one top folder.
    QString prefix;
    if (!findEntry(QStringLiteral("plugin.json"))) {
        for (const Archive::ZipEntry &entry : entries) {
            if (entry.name.endsWith(QStringLiteral("/plugin.json"))) {
                prefix = entry.name.left(entry.name.size() - QStringLiteral("plugin.json").size());
                break;
            }
        }
    }
    const Archive::ZipEntry *manifestEntry = findEntry(prefix + QStringLiteral("plugin.json"));
    const QByteArray manifestBytes = manifestEntry ? Archive::readZipEntry(path, *manifestEntry, error) : QByteArray{};
    const QJsonObject manifest = QJsonDocument::fromJson(manifestBytes).object();
    const QString id = manifest.value(QStringLiteral("id")).toString();
    const QString name = manifest.value(QStringLiteral("name")).toString();
    if (id.isEmpty() || name.isEmpty() || manifest.value(QStringLiteral("apiVersion")).toInt() != kApiVersion) {
        *error = tr("This add-on is not for this version of LangPlayer.");
        return false;
    }
    if (!safePluginId(id)) {
        *error = tr("This add-on has an unsafe name, so it was not installed.");
        return false;
    }
    if (manifest.value(QStringLiteral("type")).toString() == QStringLiteral("theme")) {
        // A theme is colours and a font only: no entry/code, no icon or
        // markup files, no permissions, capped counts and sizes (#150).
        // Anything else is refused whole, before a file is written.
        if (manifest.contains(QStringLiteral("entry")) ||
            !manifest.value(QStringLiteral("permissions")).toArray().isEmpty() || manifestBytes.size() > 256 * 1024) {
            *error = tr("That theme add-on is not colours and font only, so it was not installed.");
            return false;
        }
        qint64 totalBytes = 0;
        int fileCount = 0;
        for (const Archive::ZipEntry &entry : entries) {
            if (!entry.name.startsWith(prefix))
                continue;
            const QString relative = entry.name.mid(prefix.size());
            if (relative.isEmpty())
                continue;
            totalBytes += entry.plainSize;
            if (++fileCount > 32 || totalBytes > 16 * 1024 * 1024 || !themePackageFileAllowed(relative)) {
                *error = tr("That theme add-on is not colours and font only, so it was not installed.");
                return false;
            }
        }
        if (validatedTheme(manifest.value(QStringLiteral("theme")), {}).isEmpty()) {
            *error = tr("That theme's colours could not be read, so it was not installed.");
            return false;
        }
        const QJsonObject font =
            manifest.value(QStringLiteral("theme")).toObject().value(QStringLiteral("font")).toObject();
        if (!font.isEmpty()) {
            const QString fontFile = QDir::cleanPath(font.value(QStringLiteral("file")).toString().trimmed());
            const QString suffix = QFileInfo(fontFile).suffix().toLower();
            const Archive::ZipEntry *fontEntry = findEntry(prefix + fontFile);
            const qint64 fontSize = fontEntry ? fontEntry->plainSize : 0;
            if (!safeEntryFile(fontFile) || (suffix != QStringLiteral("ttf") && suffix != QStringLiteral("otf")) ||
                fontSize < 1024 || fontSize > 8 * 1024 * 1024) {
                *error = tr("That theme's font file is missing or unsafe, so it was not installed.");
                return false;
            }
        }
    } else if (!safeEntryFile(
                   manifest.value(QStringLiteral("entry")).toObject().value(QStringLiteral("file")).toString())) {
        *error = tr("This add-on has an unsafe start file, so it was not installed.");
        return false;
    }
    const QString dest = QDir(pluginsDir()).filePath(id);
    if (!Archive::stageAndSwapZip(
            path, entries, prefix, dest,
            manifest.value(QStringLiteral("entry")).toObject().value(QStringLiteral("file")).toString(), error))
        return false;
    // Signed-install marker (#234): only a checksum-required install
    // (the signed Pro download) earns it. A test/file install does not.
    if (requireChecksum) {
        QFile marker(QDir(dest).filePath(QStringLiteral(".langplayer-signed.json")));
        if (marker.open(QIODevice::WriteOnly))
            marker.write(QJsonDocument(QJsonObject{{QStringLiteral("id"), id},
                                                   {QStringLiteral("version"),
                                                    manifest.value(QStringLiteral("version")).toString()},
                                                   {QStringLiteral("flags"), catalogFlags}})
                             .toJson(QJsonDocument::Compact));
    }
    refresh();
    const QString version = manifest.value(QStringLiteral("version")).toString();
    // Source, voice, translate and context plugins get a setup run right away, whether this was
    // a first install (registry or file) or an update: installPackageFile is
    // the one path all three share. The speech add-on speaks a different
    // protocol and has no setup step, so it is done as soon as installed.
    for (const Plugin &installed : m_plugins) {
        if (installed.id != id)
            continue;
        // Setup is a declared capability (#232), not a type allowlist.
        if (hasCapability(installed, QStringLiteral("setup"))) {
            setStatus(tr("Setting up %1…").arg(name), LiveStatus::Kind::Working);
            runSetupAfterInstall(installed, version);
            return true;
        }
        break;
    }
    setStatus(tr("Installed %1 %2.").arg(name, version));
    return true;
}

bool Plugins::installFromFileForTesting(const QUrl &url)
{
    // Test fixture only: install-from-file was removed for users (Pro
    // add-ons come from the private signed download). This stays so the
    // contract tests can install fixture add-ons; it is not exposed to
    // QML. One install at a time, as before.
    if (m_busy)
        return false;
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxPackageBytes) {
        setStatus(file.isOpen() ? tr("The add-on download is too large.") : tr("Could not read that file."),
                  LiveStatus::Kind::Problem);
        return false;
    }
    QString error;
    const bool ok = installPackageFile(file.fileName(), {}, {}, &error);
    if (!ok)
        setStatus(error, LiveStatus::Kind::Problem);
    return ok;
}

void Plugins::removePlugin(const QString &id)
{
    if (m_busy)
        return;
    for (const Plugin &p : m_plugins) {
        if (p.id == id) {
            QDir(p.dir).removeRecursively();
            setStatus(tr("Removed %1.").arg(p.name));
            break;
        }
    }
    refresh();
}

void Plugins::setEnabled(const QString &id, bool enabled)
{
    // Switching off is always allowed; switching on needs Pro, or a
    // free-flagged add-on (#255).
    if (enabled && !proActive()) {
        bool freeAddon = false;
        for (const Plugin &p : m_plugins)
            freeAddon = freeAddon || (p.id == id && p.freeAddon);
        if (!freeAddon) {
            setStatus(ProService::lockedMessage());
            return;
        }
    }
    QSettings settings;
    QStringList disabled = settings.value(QStringLiteral("plugins/disabled")).toStringList();
    disabled.removeAll(id);
    if (!enabled)
        disabled << id;
    settings.setValue(QStringLiteral("plugins/disabled"), disabled);
    settings.sync();
    refresh();
}

void Plugins::checkUpdate(const QString &id)
{
    const Plugin *found = nullptr;
    for (const Plugin &p : m_plugins)
        if (p.id == id)
            found = &p;
    if (!found || m_busy)
        return;
    if (!addonAllowed(*found) && !found->autoInstall) {
        setStatus(ProService::lockedMessage());
        return;
    }
    const Plugin plugin = *found;
    setStatus(tr("Checking %1 for updates…").arg(plugin.name), LiveStatus::Kind::Working);
    // Updates come from the same private signed download as installs;
    // a manifest updateUrl is never fetched any more.
    ProService::instance()->requestPluginDownload(
        plugin.id, QStringLiteral("plugin"),
        [this, plugin](const ProService::Download &download, const QString &error) {
            if (!error.isEmpty()) {
                setStatus(error, LiveStatus::Kind::Problem);
                return;
            }
            if (!versionNewer(download.version, plugin.version)) {
                // Same version: still refresh the catalog flags in
                // the marker, so an add-on installed before flags
                // existed picks up free/hidden/autoInstall (#255).
                QFile marker(QDir(plugin.dir).filePath(QStringLiteral(".langplayer-signed.json")));
                if (marker.open(QIODevice::WriteOnly))
                    marker.write(QJsonDocument(QJsonObject{
                                     {QStringLiteral("id"), plugin.id},
                                     {QStringLiteral("version"), plugin.version},
                                     {QStringLiteral("flags"),
                                      flagsObject(download.freeAddon, download.hidden, download.autoInstall)}})
                                     .toJson(QJsonDocument::Compact));
                refresh();
                setStatus(tr("%1 is up to date (%2).").arg(plugin.name, plugin.version));
                return;
            }
            setStatus(tr("Downloading %1 %2…").arg(plugin.name, download.version), LiveStatus::Kind::Working);
            QNetworkRequest request{QUrl(download.url)};
            request.setTransferTimeout(120000);
            const QString partial = partialDownloadPath();
            StreamDownload::Download::start(
                Network::shared(), request, partial, kMaxPackageBytes, this,
                [this, plugin, download, partial](const StreamDownload::Result &result) {
                    QString installError;
                    const bool ok = result.ok && installPackageFile(partial, result.sha256, download.sha256,
                                                                    &installError, true,
                                                                    flagsObject(download.freeAddon, download.hidden,
                                                                                download.autoInstall));
                    QFile::remove(partial);
                    if (!result.ok)
                        setStatus(tr("Could not download the %1 update.").arg(plugin.name), LiveStatus::Kind::Problem);
                    else if (!ok)
                        setStatus(installError, LiveStatus::Kind::Problem);
                },
                progressReporter());
        });
}

QVariantList Plugins::registry() const
{
    QVariantList out;
    for (const QVariant &v : m_registry) {
        QVariantMap e = v.toMap();
        bool installed = false;
        for (const Plugin &pl : m_plugins)
            if (pl.id == e.value(QStringLiteral("id")).toString())
                installed = true;
        e.insert(QStringLiteral("installed"), installed);
        out.push_back(e);
    }
    return out;
}

// The add-on list is not built into the app. It comes from the registry
// repo for names/descriptions only (so the locked list can be shown
// before Pro); downloads themselves are private and signed (ProService).
// Only official LangPlayer add-ons are listed: community/example
// template entries were removed with the Pro model.
std::function<void(qint64, qint64)> Plugins::progressReporter(qint64 expected)
{
    return [this, expected](qint64 received, qint64 total) {
        if (m_live.setProgress(received, total > 0 ? total : expected))
            emit statusChanged();
    };
}

void Plugins::refreshRegistry()
{
    const QString registryUrl = EnvGate::devEnv(
        "LANGPLAYER_REGISTRY_URL",
        QStringLiteral("https://raw.githubusercontent.com/profile-palash/langplayer-plugins/main/registry.json"));
    // Its own message: an install may be running at the same time.
    m_registryLive.set(tr("Loading the add-on list…"), LiveStatus::Kind::Working);
    emit statusChanged();
    QNetworkRequest req{QUrl(registryUrl)};
    req.setTransferTimeout(30000);
    QNetworkReply *reply = Network::shared()->get(req);
    capMetadataReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QJsonArray entries =
            reply->error() == QNetworkReply::NoError
                ? QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("plugins")).toArray()
                : QJsonArray{};
        if (reply->error() != QNetworkReply::NoError || entries.isEmpty()) {
            m_registryLive.set(tr("Could not load the add-on list. Check your internet and tap Refresh."),
                               LiveStatus::Kind::Problem);
            emit statusChanged();
            return;
        }
        m_registry.clear();
        for (const QJsonValue &v : entries) {
            const QJsonObject e = v.toObject();
            if (e.value(QStringLiteral("id")).toString().isEmpty() || !e.value(QStringLiteral("official")).toBool())
                continue;
            // Registry taxonomy is data (#232): category/capabilities
            // pass through; kind "dictionary" is the old spelling of
            // "dictionary-pack" and both group/install the same.
            QString kind = e.value(QStringLiteral("kind")).toString(QStringLiteral("plugin"));
            const QString type = e.value(QStringLiteral("type")).toString();
            m_registry.push_back(QVariantMap{
                {QStringLiteral("key"), e.value(QStringLiteral("id")).toString()},
                {QStringLiteral("id"), e.value(QStringLiteral("id")).toString()},
                {QStringLiteral("name"), e.value(QStringLiteral("name")).toString()},
                {QStringLiteral("help"), e.value(QStringLiteral("help")).toString()},
                {QStringLiteral("author"), e.value(QStringLiteral("author")).toString()},
                {QStringLiteral("kind"), kind},
                {QStringLiteral("type"), type},
                {QStringLiteral("category"),
                 categoryOf(type, kind == QStringLiteral("dictionary") ? QStringLiteral("dictionary-pack") : kind,
                            e.value(QStringLiteral("category")).toString())},
                {QStringLiteral("capabilities"), jsonStrings(e.value(QStringLiteral("capabilities")).toArray())},
                {QStringLiteral("languages"),
                 jsonStrings(e.value(QStringLiteral("languages")).toArray()).join(QStringLiteral(", "))},
                {QStringLiteral("official"), e.value(QStringLiteral("official")).toBool()},
                {QStringLiteral("free"), e.value(QStringLiteral("free")).toBool()},
                {QStringLiteral("hidden"), e.value(QStringLiteral("hidden")).toBool(false)},
                {QStringLiteral("autoInstall"), e.value(QStringLiteral("autoInstall")).toBool()},
                {QStringLiteral("latestUrl"), QString()}, // downloads are private now; no public link is kept
                {QStringLiteral("minAppVersion"), e.value(QStringLiteral("minAppVersion")).toString()},
                {QStringLiteral("compatible"), e.value(QStringLiteral("minAppVersion")).toString().isEmpty() ||
                                                   !versionNewer(e.value(QStringLiteral("minAppVersion")).toString(),
                                                                 QCoreApplication::applicationVersion())}});
        }
        m_registryLoaded = true;
        m_registryLive.set({}, LiveStatus::Kind::Done);
        emit statusChanged();
        emit changed();
        if (ProService::instance()->signedIn())
            ensureAutoInstallAddons();
    });
}

void Plugins::ensureAutoInstallAddons()
{
    // After login (#255): install/update every autoInstall entry,
    // Free or Pro. One at a time; the server still decides free vs
    // Pro per entry, so a registry flag alone grants no download.
    if (m_autoInstallBusy || !m_registryLoaded || !ProService::instance()->signedIn())
        return;
    for (const QVariant &v : m_registry) {
        const QVariantMap entry = v.toMap();
        if (!entry.value(QStringLiteral("autoInstall")).toBool() ||
            !entry.value(QStringLiteral("compatible"), true).toBool() ||
            m_autoInstallTried.contains(entry.value(QStringLiteral("id")).toString()))
            continue;
        m_autoInstallTried << entry.value(QStringLiteral("id")).toString();
        installAutoEntry(entry);
        return;
    }
}

void Plugins::installAutoEntry(const QVariantMap &entry)
{
    const QString id = entry.value(QStringLiteral("id")).toString();
    const QString name = entry.value(QStringLiteral("name")).toString();
    QString kind = entry.value(QStringLiteral("kind"), QStringLiteral("plugin")).toString();
    if (kind == QStringLiteral("dictionary-pack"))
        kind = QStringLiteral("dictionary");
    const Plugin *installed = nullptr;
    for (const Plugin &p : m_plugins)
        if (p.id == id)
            installed = &p;
    const QString installedVersion = installed ? installed->version : QString();
    m_autoInstallBusy = true;
    ProService::instance()->requestPluginDownload(
        id, kind, [this, id, name, installedVersion](const ProService::Download &download, const QString &error) {
            const auto next = [this] {
                m_autoInstallBusy = false;
                ensureAutoInstallAddons();
            };
            if (!error.isEmpty() || !download.flagsVerified || !download.autoInstall) {
                // Registry words alone never auto-install (#255):
                // only a server-signed autoInstall flag does.
                next();
                return;
            }
            if (!installedVersion.isEmpty() && !versionNewer(download.version, installedVersion)) {
                // Already current: refresh marker flags (migration).
                for (const Plugin &p : m_plugins) {
                    if (p.id != id)
                        continue;
                    QFile marker(QDir(p.dir).filePath(QStringLiteral(".langplayer-signed.json")));
                    if (marker.open(QIODevice::WriteOnly))
                        marker.write(QJsonDocument(QJsonObject{
                                         {QStringLiteral("id"), id},
                                         {QStringLiteral("version"), p.version},
                                         {QStringLiteral("flags"), flagsObject(download.freeAddon, download.hidden,
                                                                               download.autoInstall)}})
                                         .toJson(QJsonDocument::Compact));
                }
                refresh();
                next();
                return;
            }
            QNetworkRequest request{QUrl(download.url)};
            request.setTransferTimeout(120000);
            const QString partial = partialDownloadPath();
            StreamDownload::Download::start(
                Network::shared(), request, partial, kMaxPackageBytes, this,
                [this, name, download, partial, next](const StreamDownload::Result &result) {
                    QString installError;
                    const bool ok = result.ok && installPackageFile(partial, result.sha256, download.sha256,
                                                                    &installError, true,
                                                                    flagsObject(download.freeAddon, download.hidden,
                                                                                download.autoInstall));
                    QFile::remove(partial);
                    if (!ok)
                        setStatus(tr("Could not download %1. It will try again next time you sign in.").arg(name),
                                  LiveStatus::Kind::Problem);
                    next();
                },
                progressReporter());
        });
}

void Plugins::installFromRegistry(const QString &key)
{
    if (m_busy)
        return;
    QString kind;
    QString name;
    bool freeEntry = false;
    for (const QVariant &v : m_registry) {
        const QVariantMap entry = v.toMap();
        if (entry.value(QStringLiteral("key")).toString() != key)
            continue;
        if (!entry.value(QStringLiteral("compatible"), true).toBool()) {
            setStatus(tr("Update LangPlayer first to use this add-on."), LiveStatus::Kind::Problem);
            return;
        }
        kind = entry.value(QStringLiteral("kind"), QStringLiteral("plugin")).toString();
        if (kind == QStringLiteral("dictionary-pack"))
            kind = QStringLiteral("dictionary"); // server spelling, unchanged
        name = entry.value(QStringLiteral("name")).toString();
        freeEntry = entry.value(QStringLiteral("free")).toBool() && kind != QStringLiteral("dictionary");
    }
    if (!proActive() && !freeEntry) {
        setStatus(ProService::lockedMessage());
        return;
    }
    if (kind.isEmpty()) {
        setStatus(tr("That add-on is not in the list any more. Tap Refresh."), LiveStatus::Kind::Problem);
        return;
    }
    setStatus(tr("Downloading %1…").arg(name), LiveStatus::Kind::Working);
    ProService::instance()->requestPluginDownload(
        key, kind, [this, name](const ProService::Download &download, const QString &error) {
            if (!error.isEmpty()) {
                setStatus(error, LiveStatus::Kind::Problem);
                return;
            }
            QNetworkRequest request{QUrl(download.url)};
            request.setTransferTimeout(120000);
            const QString partial = partialDownloadPath();
            StreamDownload::Download::start(
                Network::shared(), request, partial, kMaxPackageBytes, this,
                [this, name, download, partial](const StreamDownload::Result &result) {
                    QString installError;
                    const bool ok = result.ok && installPackageFile(partial, result.sha256, download.sha256,
                                                                    &installError, true,
                                                                    flagsObject(download.freeAddon, download.hidden,
                                                                                download.autoInstall));
                    QFile::remove(partial);
                    if (!result.ok)
                        setStatus(tr("Could not download %1. Try again.").arg(name), LiveStatus::Kind::Problem);
                    else if (!ok)
                        setStatus(installError, LiveStatus::Kind::Problem);
                },
                progressReporter());
        });
}
