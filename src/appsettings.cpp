#include "appsettings.h"

#include "languages.h"

#include <QCoreApplication>
#include <QLocale>
#include <QQmlEngine>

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

QString AppSettings::openSubtitlesApiKey() const
{
    return m_settings.value("subtitles/openSubtitlesApiKey").toString();
}
void AppSettings::setOpenSubtitlesApiKey(const QString &v)
{
    store("subtitles/openSubtitlesApiKey", v, &AppSettings::openSubtitlesApiKeyChanged);
}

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

QStringList AppSettings::recent() const { return m_settings.value("recent").toStringList(); }
// clang-format on

void AppSettings::addRecent(const QString &location)
{
    QStringList list = recent();
    list.removeAll(location);
    list.prepend(location);
    while (list.size() > 10)
        list.removeLast();
    m_settings.setValue("recent", list);
    emit recentChanged();
}

void AppSettings::clearRecent()
{
    m_settings.remove("recent");
    emit recentChanged();
}

QVariantList AppSettings::languages() const
{
    return Languages::model();
}
