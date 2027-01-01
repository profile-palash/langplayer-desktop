#include "plugins.h"

#include "addonprocess.h"
#include "apppaths.h"
#include "appsettings.h"
#include "archive.h"
#include "network.h"
#include "proservice.h"
#include "secretstore.h"
#include "streamdownload.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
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
    if (relative == QStringLiteral("plugin.json"))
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
    const QString override = qEnvironmentVariable("LANGPLAYER_PLUGIN_DIR");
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
    const QString override = qEnvironmentVariable("LANGPLAYER_PYTHON_DOWNLOAD_URL");
    if (!override.isEmpty())
        return override;
    return QStringLiteral("https://www.python.org/ftp/python/%1/python-%1-embed-amd64.zip").arg(pythonVersion());
}

QString Plugins::pythonDownloadSha256()
{
    const QString override = qEnvironmentVariable("LANGPLAYER_PYTHON_DOWNLOAD_SHA256");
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
    const QString override = qEnvironmentVariable("LANGPLAYER_SYSTEM_PYTHON");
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
    const QString override = qEnvironmentVariable("LANGPLAYER_PYTHON_DIR");
    return override.isEmpty() ? AppPaths::dataDir() + QStringLiteral("/python/") + pythonVersion() : override;
}

QString Plugins::downloadedPythonPath()
{
    const QString exe = QDir(downloadedPythonDir()).filePath(QStringLiteral("python.exe"));
    return QFileInfo::exists(exe) ? exe : QString();
}

QString Plugins::speechPluginPath()
{
    const QString override = qEnvironmentVariable("LANGPLAYER_WHISPER_PLUGIN");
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
    if (!proActive())
        return false;
    return std::any_of(m_plugins.cbegin(), m_plugins.cend(),
                       [](const Plugin &p) { return p.enabled && p.type == QStringLiteral("translate"); });
}

bool Plugins::contextAvailable() const
{
    return contextPlugin() != nullptr;
}

bool Plugins::voiceAvailable() const
{
    if (!proActive())
        return false;
    return std::any_of(m_plugins.cbegin(), m_plugins.cend(),
                       [](const Plugin &p) { return p.enabled && p.type == QStringLiteral("voice"); });
}

QList<Plugins::SpeechPluginInfo> Plugins::speechPlugins() const
{
    QList<SpeechPluginInfo> out;
    if (!proActive())
        return out;
    bool hasWhisperManifest = false;
    for (const Plugin &p : m_plugins) {
        if (p.type != QStringLiteral("speech"))
            continue;
        if (p.speechEngine == QStringLiteral("whisper"))
            hasWhisperManifest = true;
        if (!p.enabled)
            continue;
        QString path = QDir(p.dir).filePath(p.entryFile);
#ifdef Q_OS_WIN
        if (!QFileInfo::exists(path) && QFileInfo::exists(path + QStringLiteral(".exe")))
            path += QStringLiteral(".exe");
#endif
        const QString override = qEnvironmentVariable(p.speechEngine == QStringLiteral("tinyasr")
                                                          ? "LANGPLAYER_TINYASR_PLUGIN"
                                                          : "LANGPLAYER_WHISPER_PLUGIN");
        if (!override.isEmpty() && QFileInfo::exists(override))
            path = override;
        if (QFileInfo::exists(path))
            out << SpeechPluginInfo{p.id, p.name, p.speechEngine, path};
    }
    // Dev/test overrides with no manifest installed yet.
    const QString tinyOverride = qEnvironmentVariable("LANGPLAYER_TINYASR_PLUGIN");
    if (!tinyOverride.isEmpty() && QFileInfo::exists(tinyOverride)
        && std::none_of(out.cbegin(), out.cend(),
                        [](const SpeechPluginInfo &i) { return i.engine == QStringLiteral("tinyasr"); }))
        out << SpeechPluginInfo{QStringLiteral("tinyasr"), QStringLiteral("Make subtitles (TinyASR)"),
                                QStringLiteral("tinyasr"), tinyOverride};
    // A Whisper binary placed beside the app (no manifest to disable)
    // still counts, as before (#226 keeps that path working).
    if (!hasWhisperManifest) {
        const QString legacy = speechPluginPath();
        if (!legacy.isEmpty()
            && std::none_of(out.cbegin(), out.cend(),
                            [](const SpeechPluginInfo &i) { return i.engine == QStringLiteral("whisper"); }))
            out << SpeechPluginInfo{QStringLiteral("whisper"), QStringLiteral("Speech add-on (Whisper)"),
                                    QStringLiteral("whisper"), legacy};
    }
    return out;
}

bool Plugins::speechAvailable() const
{
    return !speechPlugins().isEmpty();
}

bool Plugins::backupAvailable() const
{
    if (!proActive())
        return false;
    return std::any_of(m_plugins.cbegin(), m_plugins.cend(),
                       [](const Plugin &p) { return p.enabled && p.type == QStringLiteral("backup"); });
}

QList<Plugins::Plugin> Plugins::backupPlugins() const
{
    QList<Plugin> out;
    if (!proActive())
        return out;
    for (const Plugin &p : m_plugins)
        if (p.enabled && p.type == QStringLiteral("backup"))
            out << p;
    return out;
}

const Plugins::Plugin *Plugins::backupPlugin(const QString &id) const
{
    if (!proActive())
        return nullptr;
    for (const Plugin &p : m_plugins)
        if (p.enabled && p.type == QStringLiteral("backup") && p.id == id)
            return &p;
    return nullptr;
}

bool Plugins::gameAvailable() const
{
    if (!proActive())
        return false;
    return std::any_of(m_plugins.cbegin(), m_plugins.cend(),
                       [](const Plugin &p) { return p.enabled && p.type == QStringLiteral("word-game"); });
}

bool Plugins::themeAvailable() const
{
    if (!proActive())
        return false;
    return std::any_of(m_plugins.cbegin(), m_plugins.cend(),
                       [](const Plugin &p) { return p.enabled && p.type == QStringLiteral("theme"); });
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
    if (!proActive())
        return {};
    const QString wanted = AppSettings::instance()->activeThemeId();
    if (wanted.isEmpty())
        return {};
    for (const Plugin &plugin : m_plugins) {
        if (!plugin.enabled || plugin.type != QStringLiteral("theme") || plugin.id != wanted || plugin.theme.isEmpty())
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
    const QString wanted = proActive() ? AppSettings::instance()->activeThemeId() : QString();
    QString key;
    QString fontPath;
    QString manifestFamily;
    for (const Plugin &plugin : m_plugins) {
        if (!plugin.enabled || plugin.type != QStringLiteral("theme") || plugin.id != wanted)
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
    QList<Plugin> out;
    if (!proActive())
        return out;
    for (const Plugin &p : m_plugins)
        if (p.enabled && p.type == QStringLiteral("word-game"))
            out << p;
    return out;
}

const Plugins::Plugin *Plugins::gamePlugin(const QString &id) const
{
    if (!proActive())
        return nullptr;
    for (const Plugin &p : m_plugins)
        if (p.enabled && p.type == QStringLiteral("word-game") && p.id == id)
            return &p;
    return nullptr;
}

void Plugins::runGame(const Plugin &plugin, const QJsonObject &request,
                      std::function<void(const QJsonObject &, const QString &)> done)
{
    if (!proActive()) {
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
    if (!proActive())
        return false;
    return std::any_of(m_plugins.cbegin(), m_plugins.cend(),
                       [](const Plugin &p) { return p.enabled && p.type == QStringLiteral("subtitle-search"); });
}

QList<Plugins::Plugin> Plugins::subtitleSearchPlugins() const
{
    QList<Plugin> out;
    if (!proActive())
        return out;
    for (const Plugin &p : m_plugins)
        if (p.enabled && p.type == QStringLiteral("subtitle-search"))
            out << p;
    return out;
}

const Plugins::Plugin *Plugins::subtitleSearchPlugin(const QString &id) const
{
    if (!proActive())
        return nullptr;
    for (const Plugin &p : m_plugins)
        if (p.enabled && p.type == QStringLiteral("subtitle-search") && p.id == id)
            return &p;
    return nullptr;
}

void Plugins::runSubtitleSearch(const Plugin &plugin, const QJsonObject &request, int timeoutMs,
                                std::function<void(const QJsonObject &, const QString &)> done)
{
    if (!proActive()) {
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
    m_subtitleQuota = quota;
    QSettings settings;
    settings.setValue(QStringLiteral("subtitleQuota/pluginId"), pluginId);
    settings.setValue(QStringLiteral("subtitleQuota/remaining"), quota.value(QStringLiteral("remaining")));
    settings.setValue(QStringLiteral("subtitleQuota/used"), quota.value(QStringLiteral("used")));
    settings.setValue(QStringLiteral("subtitleQuota/resetTimeUtc"), quota.value(QStringLiteral("resetTimeUtc")));
    emit subtitleQuotaChanged();
}

void Plugins::loadSubtitleQuota()
{
    QSettings settings;
    if (!settings.contains(QStringLiteral("subtitleQuota/remaining")))
        return;
    m_subtitleQuota = {
        {QStringLiteral("pluginId"), settings.value(QStringLiteral("subtitleQuota/pluginId")).toString()},
        {QStringLiteral("remaining"), settings.value(QStringLiteral("subtitleQuota/remaining")).toLongLong()},
        {QStringLiteral("used"), settings.value(QStringLiteral("subtitleQuota/used")).toLongLong()},
        {QStringLiteral("resetTimeUtc"), settings.value(QStringLiteral("subtitleQuota/resetTimeUtc")).toString()},
        {QStringLiteral("known"), true}};
}

void Plugins::testSubtitleSearch(const QString &id)
{
    if (m_subtitleTestBusy)
        return;
    const Plugin *plugin = subtitleSearchPlugin(id);
    if (!plugin) {
        m_subtitleTestStatus = proActive() ? tr("That subtitle search add-on is not installed or is switched off.")
                                           : ProService::lockedMessage();
        emit subtitleQuotaChanged();
        return;
    }
    m_subtitleTestBusy = true;
    m_subtitleTestStatus = tr("Testing connection…");
    emit subtitleQuotaChanged();
    runSubtitleSearch(*plugin, {{QStringLiteral("action"), QStringLiteral("test")}}, kSubtitleSearchTimeoutMs,
                      [this](const QJsonObject &json, const QString &error) {
                          m_subtitleTestBusy = false;
                          const QString message = json.value(QStringLiteral("message")).toString().trimmed();
                          m_subtitleTestStatus =
                              !error.isEmpty() ? error.left(400)
                              : json.value(QStringLiteral("ok")).toBool()
                                  ? (message.isEmpty() ? tr("Connected.") : message.left(400))
                                  : (message.isEmpty() ? tr("Connection test failed.") : message.left(400));
                          emit subtitleQuotaChanged();
                      });
}

bool Plugins::dictionaryAvailable() const
{
    return !pluginsOfType(QStringLiteral("dictionary")).isEmpty();
}
bool Plugins::tutorAvailable() const
{
    return !pluginsOfType(QStringLiteral("ai-tutor")).isEmpty();
}
bool Plugins::podcastAvailable() const
{
    return !pluginsOfType(QStringLiteral("podcast")).isEmpty();
}

QList<Plugins::Plugin> Plugins::pluginsOfType(const QString &type) const
{
    QList<Plugin> out;
    if (!proActive())
        return out;
    for (const Plugin &p : m_plugins)
        if (p.enabled && p.type == type)
            out << p;
    return out;
}

const Plugins::Plugin *Plugins::pluginOfType(const QString &type, const QString &id) const
{
    if (!proActive())
        return nullptr;
    for (const Plugin &p : m_plugins)
        if (p.enabled && p.type == type && p.id == id)
            return &p;
    return nullptr;
}

void Plugins::runTyped(const Plugin &plugin, const QJsonObject &request, int timeoutMs,
                       std::function<void(const QJsonObject &, const QString &)> done)
{
    if (!proActive()) {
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
    if (!proActive()) {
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
    // A manifest is untrusted input: keep only well-formed fields, cap
    // counts/lengths, and drop anything core does not know how to render.
    static const QStringList types = {QStringLiteral("text"), QStringLiteral("password"), QStringLiteral("textarea"),
                                      QStringLiteral("choice"), QStringLiteral("switch")};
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
            {QStringLiteral("placeholder"), field.value(QStringLiteral("placeholder")).toString().left(120)}};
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
            if (options.isEmpty())
                continue;
            clean.insert(QStringLiteral("options"), options);
        }
        const QJsonValue fallback = field.value(QStringLiteral("default"));
        if (type == QStringLiteral("switch"))
            clean.insert(QStringLiteral("default"), fallback.toBool(false));
        else
            clean.insert(QStringLiteral("default"), fallback.toString().left(4000));
        seen << key;
        out << clean;
    }
    return out;
}

QString Plugins::secretStorageText() const
{
    return SecretStore::instance()->statusText();
}

QJsonObject Plugins::pluginSettings(const Plugin &plugin) const
{
    QSettings settings;
    QJsonObject values;
    for (const QJsonValue &item : plugin.settingsSchema) {
        const QJsonObject field = item.toObject();
        const QString key = field.value(QStringLiteral("key")).toString();
        const QString type = field.value(QStringLiteral("type")).toString();
        if (type == QStringLiteral("password")) {
            // Keychain when available, plain fallback otherwise; an
            // old plain copy migrates on first read (#188).
            const QString secret =
                SecretStore::instance()->read(QStringLiteral("plugin/%1/%2").arg(plugin.id, key),
                                              QStringLiteral("pluginSettings/%1/%2").arg(plugin.id, key));
            values.insert(key, secret.isEmpty() ? field.value(QStringLiteral("default")).toString() : secret);
            continue;
        }
        const QVariant stored = settings.value(QStringLiteral("pluginSettings/%1/%2").arg(plugin.id, key));
        if (type == QStringLiteral("switch"))
            values.insert(key,
                          stored.isValid() ? stored.toBool() : field.value(QStringLiteral("default")).toBool(false));
        else
            values.insert(key,
                          stored.isValid() ? stored.toString() : field.value(QStringLiteral("default")).toString());
    }
    return values;
}

void Plugins::setPluginSetting(const QString &id, const QString &key, const QVariant &value)
{
    if (!proActive())
        return;
    for (const Plugin &plugin : m_plugins) {
        if (plugin.id != id)
            continue;
        for (const QJsonValue &item : plugin.settingsSchema) {
            const QJsonObject field = item.toObject();
            if (field.value(QStringLiteral("key")).toString() != key)
                continue;
            QSettings settings;
            const QString storageKey = QStringLiteral("pluginSettings/%1/%2").arg(id, key);
            const QString type = field.value(QStringLiteral("type")).toString();
            if (type == QStringLiteral("password")) {
                SecretStore::instance()->write(QStringLiteral("plugin/%1/%2").arg(id, key), storageKey,
                                               value.toString().left(8000));
            } else if (type == QStringLiteral("switch")) {
                settings.setValue(storageKey, value.toBool());
                settings.sync();
            } else {
                settings.setValue(storageKey, value.toString().left(8000));
                settings.sync();
            }
            // A theme variant switch applies at once, no restart (#150).
            if (plugin.type == QStringLiteral("theme"))
                applyActiveThemeFont();
            emit changed();
            return;
        }
    }
}

void Plugins::refresh()
{
    const QStringList disabled = QSettings().value(QStringLiteral("plugins/disabled")).toStringList();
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
        plugin.type = json.value(QStringLiteral("type")).toString();
        plugin.entryType = json.value(QStringLiteral("entry")).toObject().value(QStringLiteral("type")).toString();
        plugin.entryFile = json.value(QStringLiteral("entry")).toObject().value(QStringLiteral("file")).toString();
        plugin.updateUrl = json.value(QStringLiteral("updateUrl")).toString();
        plugin.dir = dir.filePath();
        plugin.enabled = !disabled.contains(plugin.id);
        plugin.settingsSchema = validatedSettingsSchema(json.value(QStringLiteral("settings")));
        plugin.auth = json.value(QStringLiteral("auth")).toString().left(40);
        plugin.fileExport = json.value(QStringLiteral("fileExport")).toBool();
        plugin.batchTranslate =
            plugin.type == QStringLiteral("translate") && json.value(QStringLiteral("batchTranslate")).toBool();
        if (plugin.type == QStringLiteral("speech")) {
            const QString engine = json.value(QStringLiteral("speechEngine")).toString().trimmed().toLower();
            plugin.speechEngine = (engine == QStringLiteral("tinyasr") || plugin.id == QStringLiteral("tinyasr"))
                                      ? QStringLiteral("tinyasr")
                                      : QStringLiteral("whisper");
        }
        const QJsonObject game = json.value(QStringLiteral("game")).toObject();
        plugin.gameKind = game.value(QStringLiteral("kind")).toString().trimmed().left(40);
        plugin.gameTab = game.value(QStringLiteral("tab")).toString().trimmed().left(40);
        plugin.gameDescription = game.value(QStringLiteral("description")).toString().trimmed().left(300);
        if (plugin.gameTab.isEmpty())
            plugin.gameTab = plugin.name.left(40);
        if (plugin.type == QStringLiteral("theme"))
            plugin.theme = validatedTheme(json.value(QStringLiteral("theme")), dir.filePath());
        // Source plugins claim hosts; speech, voice and translate add-ons
        // claim none.
        const bool noHosts = plugin.type == QStringLiteral("speech") || plugin.type == QStringLiteral("voice") ||
                             plugin.type == QStringLiteral("translate") || plugin.type == QStringLiteral("context") ||
                             plugin.type == QStringLiteral("backup") || plugin.type == QStringLiteral("word-game") ||
                             plugin.type == QStringLiteral("theme") ||
                             plugin.type == QStringLiteral("subtitle-search") ||
                             plugin.type == QStringLiteral("dictionary") || plugin.type == QStringLiteral("ai-tutor") ||
                             plugin.type == QStringLiteral("podcast");
        static const QStringList gameKinds = {QStringLiteral("match"), QStringLiteral("recall"),
                                              QStringLiteral("choices"), QStringLiteral("input"),
                                              QStringLiteral("statistics")};
        if (plugin.type == QStringLiteral("word-game") && !gameKinds.contains(plugin.gameKind))
            continue;
        // A theme is data only: no entry file, a readable theme object,
        // and no code or icon files in its folder (#150). Every other
        // add-on keeps the usual entry-file check.
        const bool entryOk = plugin.type == QStringLiteral("theme")
                                 ? plugin.entryType.isEmpty() && plugin.entryFile.isEmpty() &&
                                       !plugin.theme.isEmpty() && !themeDirHasDisallowedFile(dir.filePath())
                                 : safeEntryFile(plugin.entryFile);
        if (!safePluginId(plugin.id) || plugin.name.isEmpty() || (!noHosts && plugin.hosts.isEmpty()) || !entryOk ||
            json.value(QStringLiteral("apiVersion")).toInt() != kApiVersion)
            continue;
        m_plugins << plugin;
    }
    // OpenSubtitles no longer asks the user for a key: the included
    // LangPlayer key is always used. Delete any own key stored by an
    // older add-on version so it can never be passed again; plugin
    // settings are only sent for fields the manifest still declares.
    for (const Plugin &plugin : m_plugins) {
        if (plugin.id != QStringLiteral("org.langplayer.subtitles.opensubtitles"))
            continue;
        bool declaresApiKey = false;
        for (const QJsonValue &item : plugin.settingsSchema)
            declaresApiKey =
                declaresApiKey || item.toObject().value(QStringLiteral("key")).toString() == QStringLiteral("apiKey");
        if (!declaresApiKey) {
            SecretStore::instance()->remove(QStringLiteral("plugin/%1/apiKey").arg(plugin.id),
                                            QStringLiteral("pluginSettings/%1/apiKey").arg(plugin.id));
        }
    }
    // Install, update, remove, enable, and disable all land here, so the
    // active theme (and its font) follows without restarting. The Glass
    // migration (#162) runs first, so a theme update that dropped its
    // Glass variant lands on the Glass theme (or the first variant) in
    // the same refresh.
    migrateGlassVariant();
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
        out << QVariantMap{
            {QStringLiteral("id"), p.id},
            {QStringLiteral("name"), p.name},
            {QStringLiteral("version"), p.version},
            {QStringLiteral("author"), p.author},
            {QStringLiteral("hosts"), p.hosts.join(QStringLiteral(", "))},
            {QStringLiteral("type"), p.type},
            {QStringLiteral("languages"), p.languages.join(QStringLiteral(", "))},
            {QStringLiteral("permissions"), p.permissions.join(QStringLiteral(", "))},
            {QStringLiteral("enabled"), p.enabled},
            {QStringLiteral("settings"), p.settingsSchema.toVariantList()},
            {QStringLiteral("settingValues"), pluginSettings(p).toVariantMap()},
            {QStringLiteral("auth"), p.auth},
            {QStringLiteral("fileExport"), p.fileExport},
            {QStringLiteral("batchTranslate"), p.batchTranslate},
            {QStringLiteral("gameKind"), p.gameKind},
            {QStringLiteral("gameTab"), p.gameTab},
            {QStringLiteral("gameDescription"), p.gameDescription},
            {QStringLiteral("themeVariants"), p.theme.value(QStringLiteral("variants")).toArray().toVariantList()},
            {QStringLiteral("themeFontFamily"),
             p.theme.value(QStringLiteral("font")).toObject().value(QStringLiteral("family")).toString()},
            {QStringLiteral("canUpdate"), true}};
    }
    return out;
}

const Plugins::Plugin *Plugins::match(const QUrl &url) const
{
    if (!proActive())
        return nullptr;
    const QString host = url.host();
    if (host.isEmpty())
        return nullptr;
    for (const Plugin &p : m_plugins) {
        if (!p.enabled)
            continue;
        for (const QString &pattern : p.hosts)
            if (hostMatches(pattern, host))
                return &p;
    }
    return nullptr;
}

bool Plugins::languageMatches(const QStringList &languages, const QString &lang)
{
    const QString base = lang.section(u'-', 0, 0).section(u'_', 0, 0).trimmed().toLower();
    if (languages.isEmpty())
        return true;
    for (const QString &code : languages) {
        const QString trimmed = code.trimmed();
        if (trimmed == u"*")
            return true;
        if (trimmed.section(u'-', 0, 0).section(u'_', 0, 0).toLower() == base && !base.isEmpty())
            return true;
    }
    return false;
}

const Plugins::Plugin *Plugins::voicePluginFor(const QString &lang) const
{
    if (!proActive())
        return nullptr;
    const Plugin *anyLanguage = nullptr;
    for (const Plugin &p : m_plugins) {
        if (!p.enabled || p.type != QStringLiteral("voice"))
            continue;
        if (!p.languages.isEmpty() && languageMatches(p.languages, lang))
            return &p;
        if (p.languages.isEmpty() && !anyLanguage)
            anyLanguage = &p;
    }
    return anyLanguage;
}

void Plugins::speak(const Plugin &plugin, const QString &text, const QString &lang,
                    std::function<void(bool, const QString &)> done)
{
    const QString base = lang.section(u'-', 0, 0).section(u'_', 0, 0).toLower();
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("speak")},
                              {QStringLiteral("text"), text},
                              {QStringLiteral("lang"), base.isEmpty() ? QStringLiteral("en") : base}};
    runPlugin(plugin, request, kSpeakTimeoutMs, [done](const QJsonObject &json, const QString &error) {
        // Only an explicit ok counts as spoken. The plugin's own plain
        // message (for example that this language voice is not
        // downloaded yet) rides along so the caller can tell the user
        // where to fix it; speaking itself never downloads anything.
        if (error.isEmpty() && json.value(QStringLiteral("ok")).toBool())
            done(true, {});
        else
            done(false, error.isEmpty() ? json.value(QStringLiteral("message")).toString() : error);
    });
}

const Plugins::Plugin *Plugins::voicePlugin() const
{
    if (!proActive())
        return nullptr;
    for (const Plugin &p : m_plugins)
        if (p.enabled && p.type == QStringLiteral("voice"))
            return &p;
    return nullptr;
}

void Plugins::setVoiceState(bool busy, const QString &status)
{
    m_voiceBusy = busy;
    m_voiceStatus = status;
    emit voiceLanguagesChanged();
}

QVariantList Plugins::validatedVoiceLanguages(const QJsonObject &answer, const QString &pluginId,
                                              const QString &pluginName)
{
    // The add-on's answer is untrusted input: keep only plain language
    // codes with a short name, a sane size and a real downloaded flag,
    // capped and deduped, so Settings rows can never be spoofed into
    // something else (#161).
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

void Plugins::refreshVoiceLanguages()
{
    refreshVoiceLanguagesKeeping({});
}

void Plugins::refreshVoiceLanguagesKeeping(const QString &statusAfter)
{
    if (m_voiceBusy)
        return;
    const Plugin *voice = voicePlugin();
    if (!voice) {
        if (!m_voiceLanguages.isEmpty() || !m_voiceStatus.isEmpty()) {
            m_voiceLanguages.clear();
            setVoiceState(false, {});
        }
        return;
    }
    const Plugin plugin = *voice;
    setVoiceState(true, statusAfter.isEmpty() ? tr("Checking downloaded voices…") : statusAfter);
    runPlugin(plugin, QJsonObject{{QStringLiteral("action"), QStringLiteral("status")}}, kVoiceStatusTimeoutMs,
              [this, plugin, statusAfter](const QJsonObject &json, const QString &error) {
                  if (error.isEmpty() && json.value(QStringLiteral("ok")).toBool()) {
                      m_voiceLanguages = validatedVoiceLanguages(json, plugin.id, plugin.name);
                      setVoiceState(false, statusAfter);
                  } else {
                      // Keep the last known rows; only the message changes.
                      setVoiceState(false, statusAfter.isEmpty()
                                               ? tr("Could not check the downloaded voices. Try again.")
                                               : statusAfter);
                  }
              });
}

void Plugins::downloadVoice(const QString &lang)
{
    changeVoice(lang, true);
}

void Plugins::removeVoice(const QString &lang)
{
    changeVoice(lang, false);
}

void Plugins::changeVoice(const QString &lang, bool download)
{
    if (m_voiceBusy)
        return;
    const Plugin *voice = voicePlugin();
    if (!voice)
        return;
    // Only a language the add-on itself listed can be asked for, so a
    // stray code never reaches the add-on as a download request.
    QString code;
    QString name;
    for (const QVariant &item : m_voiceLanguages) {
        const QVariantMap row = item.toMap();
        if (row.value(QStringLiteral("code")).toString().compare(lang.trimmed(), Qt::CaseInsensitive) == 0) {
            code = row.value(QStringLiteral("code")).toString();
            name = row.value(QStringLiteral("name")).toString();
            break;
        }
    }
    if (code.isEmpty())
        return;
    const Plugin plugin = *voice;
    setVoiceState(true, download ? tr("Downloading the %1 voice…").arg(name) : tr("Removing the %1 voice…").arg(name));
    const QJsonObject request{
        {QStringLiteral("action"), download ? QStringLiteral("download") : QStringLiteral("remove")},
        {QStringLiteral("lang"), code}};
    runPlugin(
        plugin, request, download ? kVoiceDownloadTimeoutMs : kVoiceRemoveTimeoutMs,
        [this, name, download](const QJsonObject &json, const QString &error) {
            const bool ok = error.isEmpty() && json.value(QStringLiteral("ok")).toBool();
            const QString message =
                ok ? (download ? tr("The %1 voice is ready.").arg(name) : tr("The %1 voice was removed.").arg(name))
                   : (download ? tr("Could not download the %1 voice. Check your connection and try again.").arg(name)
                               : tr("Could not remove the %1 voice. Try again.").arg(name));
            // Refresh the real state either way, keeping the
            // plain result message on screen.
            m_voiceBusy = false;
            refreshVoiceLanguagesKeeping(message);
        });
}

void Plugins::migrateGlassVariant()
{
    AppSettings *settings = AppSettings::instance();
    const QString activeId = settings->activeThemeId();
    const QString lowerId = activeId.toLower();
    // Only the two themes that used to carry a Glass variant migrate;
    // any other theme's variants are its own business (#162).
    if (!lowerId.contains(QStringLiteral("tokyo")) && !lowerId.contains(QStringLiteral("catppuccin")))
        return;
    const Plugin *active = nullptr;
    const Plugin *glass = nullptr;
    for (const Plugin &p : m_plugins) {
        if (!p.enabled || p.type != QStringLiteral("theme"))
            continue;
        if (p.id == activeId)
            active = &p;
        if (p.id == QStringLiteral("org.langplayer.theme.glass"))
            glass = &p;
    }
    if (!active || active->theme.isEmpty())
        return;
    // Read the stored choice directly: the updated theme may no longer
    // declare a variant setting, in which case pluginSettings() would
    // not report the old "glass" value at all.
    const QString chosen = QSettings()
                               .value(QStringLiteral("pluginSettings/%1/variant").arg(active->id),
                                      pluginSettings(*active).value(QStringLiteral("variant")).toString())
                               .toString();
    if (chosen != QStringLiteral("glass"))
        return;
    const QJsonArray variants = active->theme.value(QStringLiteral("variants")).toArray();
    if (variants.isEmpty())
        return;
    for (const QJsonValue &item : variants)
        if (item.toObject().value(QStringLiteral("id")).toString() == QStringLiteral("glass"))
            return; // This version still has its Glass variant; nothing to move.
    // The Glass variant is gone from this theme. Reset its stored
    // variant to the first one either way, so choosing this theme again
    // later shows that variant instead of migrating a second time.
    // Written directly: the updated theme may no longer declare a
    // variant setting at all, and setPluginSetting would then no-op.
    QSettings stored;
    stored.setValue(QStringLiteral("pluginSettings/%1/variant").arg(active->id),
                    variants.first().toObject().value(QStringLiteral("id")).toString());
    stored.sync();
    if (glass)
        settings->setActiveThemeId(glass->id);
}

const Plugins::Plugin *Plugins::translatePluginFor(const QString &source, const QString &target) const
{
    if (!proActive())
        return nullptr;
    const Plugin *anyLanguage = nullptr;
    for (const Plugin &p : m_plugins) {
        if (!p.enabled || p.type != QStringLiteral("translate"))
            continue;
        const bool claimsAll = p.languages.isEmpty() || p.languages.contains(QStringLiteral("*"));
        if (!claimsAll && languageMatches(p.languages, source) && languageMatches(p.languages, target))
            return &p;
        if (claimsAll && !anyLanguage)
            anyLanguage = &p;
    }
    return anyLanguage;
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
    if (!proActive())
        return nullptr;
    for (const Plugin &p : m_plugins)
        if (p.enabled && p.type == QStringLiteral("context"))
            return &p;
    return nullptr;
}

void Plugins::explain(const Plugin &plugin, const QJsonObject &request,
                      std::function<void(const QString &, const QString &)> done)
{
    runPlugin(plugin, request, kContextTimeoutMs, [done](const QJsonObject &json, const QString &error) {
        const QString text = json.value(QStringLiteral("text")).toString().trimmed();
        if (error.isEmpty() && json.value(QStringLiteral("ok")).toBool() && !text.isEmpty())
            done(text, {});
        else
            done({}, error.isEmpty() ? Plugins::tr("The Context AI add-on could not explain that.") : error);
    });
}

void Plugins::setStatus(const QString &text, bool busy)
{
    m_status = text;
    m_busy = busy;
    emit statusChanged();
    // Finished messages clear themselves; a busy status stays until done.
    if (!busy && !text.isEmpty()) {
        QTimer::singleShot(6000, this, [this, text] {
            if (!m_busy && m_status == text) {
                m_status.clear();
                emit statusChanged();
            }
        });
    }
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
            else if (error.startsWith(tr("Could not download Python")))
                setStatus(tr("Installed %1 %2. %3").arg(name, version, error));
            else
                setStatus(tr("Installed %1 %2. Setup will finish when you first use it.").arg(name, version));
        },
        true);
}

bool Plugins::installDownloadedPython(const QString &path, const QString &downloadedSha256, QString *error)
{
    if (!Archive::checksumMatches(downloadedSha256, pythonDownloadSha256(), true)) {
        *error = tr("Could not download Python for add-ons. Check your internet and try again.");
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
    const bool testArchive = !qEnvironmentVariable("LANGPLAYER_PYTHON_DOWNLOAD_URL").isEmpty();
    if (!Archive::listZipEntries(path, &entries, error) || !hasEntry(QStringLiteral("python.exe")) ||
        (!testArchive && (!hasEntry(QStringLiteral("python313.dll")) || !hasEntry(QStringLiteral("python313.zip")) ||
                          !hasEntry(QStringLiteral("LICENSE.txt"))))) {
        *error = tr("Could not download Python for add-ons. Check your internet and try again.");
        return false;
    }
    // Staged beside the destination and swapped in only when complete,
    // extracted streamed like every other package (#185).
    if (!Archive::stageAndSwapZip(path, entries, {}, downloadedPythonDir(), QStringLiteral("python.exe"), error)) {
        *error = tr("Could not download Python for add-ons. Check your internet and try again.");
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
    if (qEnvironmentVariable("LANGPLAYER_PYTHON_DOWNLOAD_URL").isEmpty()) {
        done({}, {});
        return;
    }
#endif
    m_pythonWaiters << done;
    if (m_pythonDownloading)
        return;
    m_pythonDownloading = true;
    if (announce)
        setStatus(tr("Downloading Python for add-ons (one time, about 11 MB)…"), true);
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
            QFile::remove(partial);
            if (!ok) {
                if (error.isEmpty())
                    error = tr("Could not download Python for add-ons. Check your internet and try again.");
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
    // Every add-on run needs Pro, whatever the type: source, voice,
    // translation, Context, backup, games, subtitle search, dictionary,
    // tutor, podcast and post-install setup all land here.
    if (!proActive()) {
        done({}, ProService::lockedMessage());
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
                         ? tr("The %1 plugin needs %2 installed on this computer.").arg(plugin.name, plugin.entryType)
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
        done({}, tr("The %1 plugin needs %2 installed on this computer.").arg(plugin.name, plugin.entryType));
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
        finish({}, tr("The %1 plugin sent too much data, so it was stopped.").arg(name));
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
        finish({}, tr("The %1 plugin took too long.").arg(name));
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
                        finish(json, error.isEmpty() ? tr("The %1 plugin could not do that.").arg(name) : error);
                    else
                        finish(json, {});
                    return;
                }
                const QString detail = QString::fromUtf8(output->err).trimmed().left(200);
                finish({}, detail.isEmpty() ? tr("The %1 plugin failed.").arg(name)
                                            : tr("The %1 plugin failed: %2").arg(name, detail));
            });
    connect(process, &QProcess::errorOccurred, this, [finish, name = plugin.name](QProcess::ProcessError) {
        finish({}, tr("The %1 plugin could not start.").arg(name));
    });

    process->start();
    process->write(QJsonDocument(request).toJson(QJsonDocument::Compact));
    process->closeWriteChannel();
}

bool Plugins::installPackageFile(const QString &path, const QString &downloadedSha256, const QString &expectedSha256,
                                 QString *error, bool requireChecksum)
{
    if (QFileInfo(path).size() > kMaxPackageBytes) {
        *error = tr("Plugin package is too large.");
        return false;
    }
    QString actualSha256 = downloadedSha256;
    if (actualSha256.isEmpty() && !expectedSha256.trimmed().isEmpty())
        actualSha256 = Archive::sha256OfFile(path);
    if (!Archive::checksumMatches(actualSha256, expectedSha256, requireChecksum)) {
        *error = expectedSha256.trimmed().isEmpty()
                     ? tr("That add-on download has no checksum, so it was not installed.")
                     : tr("Plugin download did not match its checksum; not installed.");
        return false;
    }
    QList<Archive::ZipEntry> entries;
    if (!Archive::listZipEntries(path, &entries, error)) {
        // The archive reader's generic wording, in plugin terms.
        if (*error == QStringLiteral("That file is not a package."))
            *error = QStringLiteral("That file is not a plugin package.");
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
        *error = tr("This plugin is not for this version of LangPlayer.");
        return false;
    }
    if (!safePluginId(id)) {
        *error = tr("Plugin has an unsafe id.");
        return false;
    }
    if (manifest.value(QStringLiteral("type")).toString() == QStringLiteral("theme")) {
        // A theme is colours and a font only: no entry/code, no icon or
        // markup files, no permissions, capped counts and sizes (#150).
        // Anything else is refused whole, before a file is written.
        if (manifest.contains(QStringLiteral("entry")) ||
            !manifest.value(QStringLiteral("permissions")).toArray().isEmpty() || manifestBytes.size() > 256 * 1024) {
            *error = tr("That theme package is not colours and font only, so it was not installed.");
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
                *error = tr("That theme package is not colours and font only, so it was not installed.");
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
        *error = tr("Plugin has an unsafe entry file.");
        return false;
    }
    const QString dest = QDir(pluginsDir()).filePath(id);
    if (!Archive::stageAndSwapZip(
            path, entries, prefix, dest,
            manifest.value(QStringLiteral("entry")).toObject().value(QStringLiteral("file")).toString(), error))
        return false;
    refresh();
    const QString version = manifest.value(QStringLiteral("version")).toString();
    // Source, voice, translate and context plugins get a setup run right away, whether this was
    // a first install (registry or file) or an update: installPackageFile is
    // the one path all three share. The speech add-on speaks a different
    // protocol and has no setup step, so it is done as soon as installed.
    for (const Plugin &installed : m_plugins) {
        if (installed.id != id)
            continue;
        if (installed.type != QStringLiteral("speech") &&
            (!installed.hosts.isEmpty() || installed.type == QStringLiteral("voice") ||
             installed.type == QStringLiteral("translate") || installed.type == QStringLiteral("context") ||
             installed.type == QStringLiteral("backup") || installed.type == QStringLiteral("word-game") ||
             installed.type == QStringLiteral("subtitle-search"))) {
            setStatus(tr("Setting up %1…").arg(name), true);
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
        setStatus(file.isOpen() ? tr("Plugin package is too large.") : tr("Could not read that file."));
        return false;
    }
    QString error;
    const bool ok = installPackageFile(file.fileName(), {}, {}, &error);
    if (!ok)
        setStatus(error);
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
    // Switching off is always allowed; switching on needs Pro.
    if (enabled && !proActive()) {
        setStatus(ProService::lockedMessage());
        return;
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
    if (!proActive()) {
        setStatus(ProService::lockedMessage());
        return;
    }
    const Plugin plugin = *found;
    setStatus(tr("Checking %1 for updates…").arg(plugin.name), true);
    // Updates come from the same private signed download as installs;
    // a manifest updateUrl is never fetched any more.
    ProService::instance()->requestPluginDownload(
        plugin.id, QStringLiteral("plugin"),
        [this, plugin](const ProService::Download &download, const QString &error) {
            if (!error.isEmpty()) {
                setStatus(error);
                return;
            }
            if (!versionNewer(download.version, plugin.version)) {
                setStatus(tr("%1 is up to date (%2).").arg(plugin.name, plugin.version));
                return;
            }
            setStatus(tr("Downloading %1 %2…").arg(plugin.name, download.version), true);
            QNetworkRequest request{QUrl(download.url)};
            request.setTransferTimeout(120000);
            const QString partial = partialDownloadPath();
            StreamDownload::Download::start(Network::shared(), request, partial, kMaxPackageBytes, this,
                                            [this, plugin, download, partial](const StreamDownload::Result &result) {
                                                QString installError;
                                                const bool ok = result.ok && installPackageFile(partial, result.sha256,
                                                                                                download.sha256,
                                                                                                &installError, true);
                                                QFile::remove(partial);
                                                if (!result.ok)
                                                    setStatus(tr("Could not download the %1 update.").arg(plugin.name));
                                                else if (!ok)
                                                    setStatus(installError);
                                            });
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
void Plugins::refreshRegistry()
{
    const QString registryUrl = qEnvironmentVariable(
        "LANGPLAYER_REGISTRY_URL",
        QStringLiteral("https://raw.githubusercontent.com/profile-palash/langplayer-plugins/main/registry.json"));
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
            // Never clobber an install/setup status that is still running.
            if (!m_registryLoaded && !m_busy)
                setStatus(tr("Could not load the add-on list. Check your internet and tap Refresh."));
            return;
        }
        m_registry.clear();
        for (const QJsonValue &v : entries) {
            const QJsonObject e = v.toObject();
            if (e.value(QStringLiteral("id")).toString().isEmpty() || !e.value(QStringLiteral("official")).toBool())
                continue;
            m_registry.push_back(QVariantMap{
                {QStringLiteral("key"), e.value(QStringLiteral("id")).toString()},
                {QStringLiteral("id"), e.value(QStringLiteral("id")).toString()},
                {QStringLiteral("name"), e.value(QStringLiteral("name")).toString()},
                {QStringLiteral("help"), e.value(QStringLiteral("help")).toString()},
                {QStringLiteral("author"), e.value(QStringLiteral("author")).toString()},
                {QStringLiteral("kind"), e.value(QStringLiteral("kind")).toString(QStringLiteral("plugin"))},
                // A voice or translate add-on is kind "plugin" with type
                // "voice"/"translate" (and its languages); pass both
                // through for grouping.
                {QStringLiteral("type"), e.value(QStringLiteral("type")).toString()},
                {QStringLiteral("languages"),
                 jsonStrings(e.value(QStringLiteral("languages")).toArray()).join(QStringLiteral(", "))},
                {QStringLiteral("official"), e.value(QStringLiteral("official")).toBool()},
                {QStringLiteral("latestUrl"), QString()}, // downloads are private now; no public link is kept
                {QStringLiteral("minAppVersion"), e.value(QStringLiteral("minAppVersion")).toString()},
                {QStringLiteral("compatible"), e.value(QStringLiteral("minAppVersion")).toString().isEmpty() ||
                                                   !versionNewer(e.value(QStringLiteral("minAppVersion")).toString(),
                                                                 QCoreApplication::applicationVersion())}});
        }
        m_registryLoaded = true;
        emit changed();
    });
}

void Plugins::installFromRegistry(const QString &key)
{
    if (m_busy)
        return;
    if (!proActive()) {
        setStatus(ProService::lockedMessage());
        return;
    }
    QString kind;
    QString name;
    for (const QVariant &v : m_registry) {
        const QVariantMap entry = v.toMap();
        if (entry.value(QStringLiteral("key")).toString() != key)
            continue;
        if (!entry.value(QStringLiteral("compatible"), true).toBool()) {
            setStatus(tr("Update LangPlayer first to use this add-on."));
            return;
        }
        kind = entry.value(QStringLiteral("kind"), QStringLiteral("plugin")).toString();
        name = entry.value(QStringLiteral("name")).toString();
    }
    if (kind.isEmpty()) {
        setStatus(tr("That add-on is not in the list any more. Tap Refresh."));
        return;
    }
    setStatus(tr("Downloading %1…").arg(name), true);
    ProService::instance()->requestPluginDownload(
        key, kind, [this, name](const ProService::Download &download, const QString &error) {
            if (!error.isEmpty()) {
                setStatus(error);
                return;
            }
            QNetworkRequest request{QUrl(download.url)};
            request.setTransferTimeout(120000);
            const QString partial = partialDownloadPath();
            StreamDownload::Download::start(Network::shared(), request, partial, kMaxPackageBytes, this,
                                            [this, name, download, partial](const StreamDownload::Result &result) {
                                                QString installError;
                                                const bool ok = result.ok && installPackageFile(partial, result.sha256,
                                                                                                download.sha256,
                                                                                                &installError, true);
                                                QFile::remove(partial);
                                                if (!result.ok)
                                                    setStatus(tr("Download failed. Try again."));
                                                else if (!ok)
                                                    setStatus(installError);
                                                Q_UNUSED(name);
                                            });
        });
}
