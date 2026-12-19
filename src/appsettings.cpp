#include "appsettings.h"

#include "contextprompt.h"
#include "languages.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QLocale>
#include <QQmlEngine>
#include <QUrl>

namespace {
AppSettings *g_instance = nullptr;

QString defaultNativeLanguage()
{
    const QString system = QLocale::system().name().section(u'_', 0, 0);
    const int i = Languages::indexOf(system);
    return i >= 0 ? Languages::all()[i].code : QStringLiteral("en");
}
} // namespace

AppSettings::AppSettings(QObject *parent)
    : QObject(parent)
{}

AppSettings *AppSettings::instance()
{
    if (!g_instance)
        g_instance = new AppSettings(qApp);
    return g_instance;
}

AppSettings *AppSettings::create(QQmlEngine *, QJSEngine *)
{
    AppSettings *s = instance();
    QQmlEngine::setObjectOwnership(s, QQmlEngine::CppOwnership);
    return s;
}

template <typename T>
void AppSettings::store(const char *key, const T &value, void (AppSettings::*signal)())
{
    const QString k = QString::fromLatin1(key);
    if (m_settings.contains(k) && m_settings.value(k).value<T>() == value)
        return;
    m_settings.setValue(k, value);
    emit(this->*signal)();
}

// clang-format off
QString AppSettings::studyLang() const { return m_settings.value("studyLang", "en").toString(); }
void AppSettings::setStudyLang(const QString &v) { store("studyLang", v, &AppSettings::studyLangChanged); }

QString AppSettings::nativeLang() const { return m_settings.value("nativeLang", defaultNativeLanguage()).toString(); }
void AppSettings::setNativeLang(const QString &v) { store("nativeLang", v, &AppSettings::nativeLangChanged); }

QString AppSettings::layout() const { return m_settings.value("layout", "study").toString(); }
void AppSettings::setLayout(const QString &v) { store("layout", v, &AppSettings::layoutChanged); }

double AppSettings::volume() const { return m_settings.value("volume", 100.0).toDouble(); }
void AppSettings::setVolume(double v) { store("volume", v, &AppSettings::volumeChanged); }

QString AppSettings::translationProvider() const { return m_settings.value("translation/provider", "gtx").toString(); }
void AppSettings::setTranslationProvider(const QString &v)
{
    store("translation/provider", v, &AppSettings::translationProviderChanged);
}

QString AppSettings::apiKey() const { return m_settings.value("translation/apiKey").toString(); }
void AppSettings::setApiKey(const QString &v) { store("translation/apiKey", v, &AppSettings::apiKeyChanged); }

QString AppSettings::openaiBaseUrl() const
{
    return m_settings.value("translation/openaiBaseUrl", "https://api.openai.com/v1").toString();
}
void AppSettings::setOpenaiBaseUrl(const QString &v)
{
    store("translation/openaiBaseUrl", v, &AppSettings::openaiBaseUrlChanged);
}

QString AppSettings::openaiModel() const { return m_settings.value("translation/openaiModel", "gpt-4o-mini").toString(); }
void AppSettings::setOpenaiModel(const QString &v) { store("translation/openaiModel", v, &AppSettings::openaiModelChanged); }

double AppSettings::subtitleScale() const { return m_settings.value("subtitles/scale", 1.0).toDouble(); }
void AppSettings::setSubtitleScale(double v) { store("subtitles/scale", v, &AppSettings::subtitleScaleChanged); }

bool AppSettings::autoPlayWordAudio() const { return m_settings.value("dictionary/autoPlayAudio", true).toBool(); }
void AppSettings::setAutoPlayWordAudio(bool v) { store("dictionary/autoPlayAudio", v, &AppSettings::autoPlayWordAudioChanged); }

QString AppSettings::hwdec() const { return m_settings.value("playback/hwdec", "auto-safe").toString(); }
void AppSettings::setHwdec(const QString &v) { store("playback/hwdec", v, &AppSettings::hwdecChanged); }

bool AppSettings::streamEngine() const { return m_settings.value("playback/streamEngine", true).toBool(); }
void AppSettings::setStreamEngine(bool v) { store("playback/streamEngine", v, &AppSettings::streamEngineChanged); }

bool AppSettings::prefetchTranscript() const { return m_settings.value("subtitles/prefetch", true).toBool(); }
void AppSettings::setPrefetchTranscript(bool v) { store("subtitles/prefetch", v, &AppSettings::prefetchTranscriptChanged); }

int AppSettings::cacheForwardMiB() const { return m_settings.value("playback/cacheForwardMiB", 64).toInt(); }
void AppSettings::setCacheForwardMiB(int v) { store("playback/cacheForwardMiB", v, &AppSettings::cacheForwardMiBChanged); }

int AppSettings::cacheBackMiB() const { return m_settings.value("playback/cacheBackMiB", 32).toInt(); }
void AppSettings::setCacheBackMiB(int v) { store("playback/cacheBackMiB", v, &AppSettings::cacheBackMiBChanged); }

QString AppSettings::asrModel() const { return m_settings.value("asr/model", "base").toString(); }
void AppSettings::setAsrModel(const QString &v) { store("asr/model", v, &AppSettings::asrModelChanged); }

QString AppSettings::contextProvider() const
{
    // Context AI is a client only. An older "llama" value falls back to Gemini.
    const QString stored = m_settings.value(QStringLiteral("contextAi/provider"), QStringLiteral("gemini")).toString();
    return stored == u"openai" ? stored : QStringLiteral("gemini");
}
void AppSettings::setContextProvider(const QString &v)
{
    store("contextAi/provider", v, &AppSettings::contextProviderChanged);
}

QString AppSettings::contextPrompt() const
{
    const QString stored = m_settings.value("contextAi/prompt").toString();
    return stored.isEmpty() ? ContextPrompt::defaultTemplate() : stored;
}
void AppSettings::setContextPrompt(const QString &v)
{
    store("contextAi/prompt", v, &AppSettings::contextPromptChanged);
}
void AppSettings::resetContextPrompt()
{
    setContextPrompt(ContextPrompt::defaultTemplate());
}

QString AppSettings::googleClientId() const { return m_settings.value("google/clientId").toString(); }
void AppSettings::setGoogleClientId(const QString &v)
{
    store("google/clientId", v, &AppSettings::googleClientIdChanged);
}

QString AppSettings::googleClientSecret() const { return m_settings.value("google/clientSecret").toString(); }
void AppSettings::setGoogleClientSecret(const QString &v)
{
    store("google/clientSecret", v, &AppSettings::googleClientSecretChanged);
}

QString AppSettings::googleEmail() const { return m_settings.value("google/email").toString(); }
void AppSettings::setGoogleEmail(const QString &v) { store("google/email", v, &AppSettings::googleEmailChanged); }

QString AppSettings::googleRefreshToken() const { return m_settings.value("google/refreshToken").toString(); }
void AppSettings::setGoogleRefreshToken(const QString &v)
{
    store("google/refreshToken", v, &AppSettings::googleRefreshTokenChanged);
}

QString AppSettings::backupSchedule() const { return m_settings.value("backup/schedule", "off").toString(); }
void AppSettings::setBackupSchedule(const QString &v)
{
    store("backup/schedule", v, &AppSettings::backupScheduleChanged);
}

QString AppSettings::lastBackupAt() const { return m_settings.value("backup/lastAt").toString(); }
void AppSettings::setLastBackupAt(const QString &v) { store("backup/lastAt", v, &AppSettings::lastBackupAtChanged); }

qint64 AppSettings::lastBackupBytes() const { return m_settings.value("backup/lastBytes", 0).toLongLong(); }
void AppSettings::setLastBackupBytes(qint64 v) { store("backup/lastBytes", v, &AppSettings::lastBackupBytesChanged); }

QString AppSettings::lastBackupFileId() const { return m_settings.value("backup/lastFileId").toString(); }
void AppSettings::setLastBackupFileId(const QString &v)
{
    store("backup/lastFileId", v, &AppSettings::lastBackupFileIdChanged);
}

QStringList AppSettings::recent() const
{
    return m_settings.value("recent").toStringList().mid(0, 5);
}
// clang-format on

void AppSettings::addRecent(const QString &location)
{
    QStringList list = m_settings.value("recent").toStringList();
    list.removeAll(location);
    list.prepend(location);
    while (list.size() > 5)
        list.removeLast();
    m_settings.setValue("recent", list);
    emit recentChanged();
}

void AppSettings::clearRecent()
{
    m_settings.remove("recent");
    emit recentChanged();
}

QString AppSettings::recentLabel(const QString &location) const
{
    const QUrl url = QUrl::fromUserInput(location);
    if (url.isLocalFile()) {
        const QString name = QFileInfo(url.toLocalFile()).fileName();
        return name.isEmpty() ? location : name;
    }
    if (url.isValid() && !url.scheme().isEmpty()) {
        const QString name = url.fileName(QUrl::FullyDecoded);
        return name.isEmpty() ? url.host() : name;
    }
    const QString name = QFileInfo(location).fileName();
    return name.isEmpty() ? location : name;
}

QVariantList AppSettings::languages() const
{
    return Languages::model();
}

QJsonObject AppSettings::exportJson() const
{
    QJsonObject object;
    const QStringList keys = m_settings.allKeys();
    for (const QString &key : keys)
        object.insert(key, QJsonValue::fromVariant(m_settings.value(key)));
    if (!object.contains(QStringLiteral("contextAi/prompt")))
        object.insert(QStringLiteral("contextAi/prompt"), contextPrompt());
    return object;
}

void AppSettings::importJson(const QJsonObject &object)
{
    for (auto it = object.begin(); it != object.end(); ++it)
        m_settings.setValue(it.key(), it.value().toVariant());
    emit studyLangChanged();
    emit nativeLangChanged();
    emit layoutChanged();
    emit volumeChanged();
    emit translationProviderChanged();
    emit apiKeyChanged();
    emit openaiBaseUrlChanged();
    emit openaiModelChanged();
    emit subtitleScaleChanged();
    emit autoPlayWordAudioChanged();
    emit hwdecChanged();
    emit streamEngineChanged();
    emit prefetchTranscriptChanged();
    emit cacheForwardMiBChanged();
    emit cacheBackMiBChanged();
    emit asrModelChanged();
    emit contextProviderChanged();
    emit contextPromptChanged();
    emit googleClientIdChanged();
    emit googleClientSecretChanged();
    emit googleEmailChanged();
    emit googleRefreshTokenChanged();
    emit backupScheduleChanged();
    emit lastBackupAtChanged();
    emit lastBackupBytesChanged();
    emit lastBackupFileIdChanged();
    emit recentChanged();
}
