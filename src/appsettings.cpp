#include "appsettings.h"

#include "apppaths.h"
#include "contextprompt.h"
#include "languages.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QQmlEngine>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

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
{
    migrate();
}

// Moves settings written by older versions to the current layout, once.
void AppSettings::migrate()
{
    // Google sign-in uses the built-in client ID. Older versions let the user type a client ID
    // and secret; drop both so no secret stays in the settings file.
    m_settings.remove(QStringLiteral("google/clientId"));
    m_settings.remove(QStringLiteral("google/clientSecret"));

    // Speaking a word uses Qt text-to-speech only. Drop the old speech-source settings
    // (including any API keys stored for them) so they are ignored and do not linger.
    m_settings.remove(QStringLiteral("speech"));

    // AI API keys used to be one shared key under Translation. Give it to the AI APIs that
    // used it: the translation provider if that needed a key, otherwise Context AI's provider.
    if (!m_settings.value(QStringLiteral("ai/migrated"), false).toBool()) {
        const QString oldKey = m_settings.value(QStringLiteral("translation/apiKey")).toString().trimmed();
        const QString translation =
            m_settings.value(QStringLiteral("translation/provider"), QStringLiteral("gtx")).toString();
        const QString context =
            m_settings.value(QStringLiteral("contextAi/provider"), QStringLiteral("gemini")).toString();
        const auto keyed = [](const QString &p) { return p == u"deepl" || p == u"gemini" || p == u"openai"; };
        if (!oldKey.isEmpty()) {
            QStringList targets;
            // Context AI always read the shared key.
            targets << (context == u"openai" ? context : QStringLiteral("gemini"));
            if (keyed(translation) && !targets.contains(translation))
                targets << translation;
            for (const QString &t : targets) {
                const QString slot = QStringLiteral("ai/%1ApiKey").arg(t);
                if (m_settings.value(slot).toString().isEmpty())
                    m_settings.setValue(slot, oldKey);
            }
        }
        if (m_settings.contains(QStringLiteral("translation/openaiBaseUrl")) &&
            !m_settings.contains(QStringLiteral("ai/openaiBaseUrl")))
            m_settings.setValue(QStringLiteral("ai/openaiBaseUrl"),
                                m_settings.value(QStringLiteral("translation/openaiBaseUrl")));
        if (m_settings.contains(QStringLiteral("translation/openaiModel")) &&
            !m_settings.contains(QStringLiteral("ai/openaiModel")))
            m_settings.setValue(QStringLiteral("ai/openaiModel"),
                                m_settings.value(QStringLiteral("translation/openaiModel")));
        m_settings.remove(QStringLiteral("translation/apiKey"));
        m_settings.remove(QStringLiteral("translation/openaiBaseUrl"));
        m_settings.remove(QStringLiteral("translation/openaiModel"));
        m_settings.setValue(QStringLiteral("ai/migrated"), true);
    }
    migrateAiList();
}

void AppSettings::migrateAiList()
{
    if (m_settings.value(QStringLiteral("ai/listMigrated"), false).toBool())
        return;
    QJsonArray list;
    QHash<QString, QString> idByType;
    const auto add = [&](const QString &type, const QString &name, const QString &key, const QString &base,
                         const QString &model) {
        const QString id = type;
        QJsonObject entry{{"id", id},      {"name", name},    {"type", type},
                          {"apiKey", key}, {"baseUrl", base}, {"model", model}};
        list.append(entry);
        idByType.insert(type, id);
    };
    const QString deepl = m_settings.value(QStringLiteral("ai/deeplApiKey")).toString();
    const QString gemini = m_settings.value(QStringLiteral("ai/geminiApiKey")).toString();
    const QString openai = m_settings.value(QStringLiteral("ai/openaiApiKey")).toString();
    const bool hasOpenai = !openai.isEmpty() || m_settings.contains(QStringLiteral("ai/openaiBaseUrl"));
    if (!deepl.isEmpty())
        add(QStringLiteral("deepl"), QStringLiteral("DeepL"), deepl, {}, {});
    if (!gemini.isEmpty())
        add(QStringLiteral("gemini"), QStringLiteral("Gemini"), gemini, {}, QStringLiteral("gemini-2.5-flash"));
    if (hasOpenai)
        add(QStringLiteral("openai"), QStringLiteral("OpenAI-compatible"), openai,
            m_settings.value(QStringLiteral("ai/openaiBaseUrl"), QStringLiteral("https://api.openai.com/v1"))
                .toString(),
            m_settings.value(QStringLiteral("ai/openaiModel"), QStringLiteral("gpt-4o-mini")).toString());
    m_settings.setValue(QStringLiteral("ai/list"),
                        QString::fromUtf8(QJsonDocument(list).toJson(QJsonDocument::Compact)));

    const QString translation =
        m_settings.value(QStringLiteral("translation/provider"), QStringLiteral("gtx")).toString();
    if (translation != u"gtx" && translation != u"mymemory") {
        if (idByType.contains(translation))
            m_settings.setValue(QStringLiteral("translation/provider"),
                                QStringLiteral("api:") + idByType.value(translation));
        else
            m_settings.setValue(QStringLiteral("translation/provider"), QStringLiteral("gtx"));
    }
    QString context = m_settings.value(QStringLiteral("contextAi/provider"), QStringLiteral("gemini")).toString();
    if (context != u"openai")
        context = QStringLiteral("gemini");
    if (idByType.contains(context))
        m_settings.setValue(QStringLiteral("contextAi/provider"), QStringLiteral("api:") + idByType.value(context));
    else if (!list.isEmpty())
        m_settings.setValue(QStringLiteral("contextAi/provider"),
                            QStringLiteral("api:") + list.first().toObject().value("id").toString());
    m_settings.setValue(QStringLiteral("ai/listMigrated"), true);
}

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
    if (signal == &AppSettings::aiApisChanged)
        ++m_aiApisRevision;
    emit(this->*signal)();
}

// clang-format off
QString AppSettings::studyLang() const { return m_settings.value("studyLang", "en").toString(); }
void AppSettings::setStudyLang(const QString &v) { store("studyLang", v, &AppSettings::studyLangChanged); }

QString AppSettings::nativeLang() const { return m_settings.value("nativeLang", defaultNativeLanguage()).toString(); }
void AppSettings::setNativeLang(const QString &v) { store("nativeLang", v, &AppSettings::nativeLangChanged); }

QString AppSettings::layout() const { return m_settings.value("layout", "study").toString(); }
void AppSettings::setLayout(const QString &v) { store("layout", v, &AppSettings::layoutChanged); }

QString AppSettings::videoFit() const { return m_settings.value("videoFit", "fit").toString(); }
void AppSettings::setVideoFit(const QString &v) { store("videoFit", v, &AppSettings::videoFitChanged); }

double AppSettings::volume() const { return m_settings.value("volume", 100.0).toDouble(); }
void AppSettings::setVolume(double v) { store("volume", v, &AppSettings::volumeChanged); }

QString AppSettings::translationProvider() const { return m_settings.value("translation/provider", "gtx").toString(); }
void AppSettings::setTranslationProvider(const QString &v)
{
    store("translation/provider", v, &AppSettings::translationProviderChanged);
}

QString AppSettings::deeplApiKey() const { return m_settings.value("ai/deeplApiKey").toString(); }
void AppSettings::setDeeplApiKey(const QString &v) { store("ai/deeplApiKey", v.trimmed(), &AppSettings::aiApisChanged); }

QString AppSettings::geminiApiKey() const { return m_settings.value("ai/geminiApiKey").toString(); }
void AppSettings::setGeminiApiKey(const QString &v) { store("ai/geminiApiKey", v.trimmed(), &AppSettings::aiApisChanged); }

QString AppSettings::openaiApiKey() const { return m_settings.value("ai/openaiApiKey").toString(); }
void AppSettings::setOpenaiApiKey(const QString &v) { store("ai/openaiApiKey", v.trimmed(), &AppSettings::aiApisChanged); }

QString AppSettings::openaiBaseUrl() const
{
    return m_settings.value("ai/openaiBaseUrl", "https://api.openai.com/v1").toString();
}
void AppSettings::setOpenaiBaseUrl(const QString &v)
{
    store("ai/openaiBaseUrl", v.trimmed(), &AppSettings::aiApisChanged);
}

QString AppSettings::openaiModel() const { return m_settings.value("ai/openaiModel", "gpt-4o-mini").toString(); }
void AppSettings::setOpenaiModel(const QString &v) { store("ai/openaiModel", v.trimmed(), &AppSettings::aiApisChanged); }

QString AppSettings::aiApiKey(const QString &provider) const
{
    if (provider == u"deepl")
        return deeplApiKey().trimmed();
    if (provider == u"gemini")
        return geminiApiKey().trimmed();
    if (provider == u"openai")
        return openaiApiKey().trimmed();
    return {};
}

bool AppSettings::aiApiConfigured(const QString &provider) const
{
    if (provider == u"openai")
        // Some local servers (Ollama, LM Studio) accept any key, so a base URL is enough.
        return !openaiBaseUrl().trimmed().isEmpty() && (!openaiApiKey().trimmed().isEmpty() || !openaiModel().isEmpty());
    if (provider == u"deepl" || provider == u"gemini")
        return !aiApiKey(provider).isEmpty();
    return false;
}

double AppSettings::subtitleScale() const { return m_settings.value("subtitles/scale", 1.0).toDouble(); }
void AppSettings::setSubtitleScale(double v) { store("subtitles/scale", v, &AppSettings::subtitleScaleChanged); }

double AppSettings::gameFontScale() const
{
    return qBound(0.8, m_settings.value("practice/gameFontScale", 1.0).toDouble(), 1.4);
}
void AppSettings::setGameFontScale(double v)
{
    store("practice/gameFontScale", qBound(0.8, v, 1.4), &AppSettings::gameFontScaleChanged);
}

bool AppSettings::autoPlayWordAudio() const { return m_settings.value("dictionary/autoPlayAudio", true).toBool(); }
void AppSettings::setAutoPlayWordAudio(bool v) { store("dictionary/autoPlayAudio", v, &AppSettings::autoPlayWordAudioChanged); }

int AppSettings::autoRepeatCount() const
{
    const int v = m_settings.value("subtitles/autoRepeatCount", 10).toInt();
    return (v == 0 || v == 3 || v == 5 || v == 10 || v == 20) ? v : 10;
}
void AppSettings::setAutoRepeatCount(int v)
{
    if (!(v == 0 || v == 3 || v == 5 || v == 10 || v == 20))
        v = 10;
    store("subtitles/autoRepeatCount", v, &AppSettings::autoRepeatCountChanged);
}

bool AppSettings::offlineDictionary() const { return m_settings.value("dictionary/offlineOnly", false).toBool(); }
void AppSettings::setOfflineDictionary(bool v)
{
    store("dictionary/offlineOnly", v, &AppSettings::offlineDictionaryChanged);
}

bool AppSettings::touchpadGestures() const { return m_settings.value("playback/touchpadGestures", true).toBool(); }
void AppSettings::setTouchpadGestures(bool v)
{
    store("playback/touchpadGestures", v, &AppSettings::touchpadGesturesChanged);
}

QString AppSettings::themeMode() const { return m_settings.value("appearance/theme", "system").toString(); }
void AppSettings::setThemeMode(const QString &v) { store("appearance/theme", v, &AppSettings::themeModeChanged); }
// clang-format on

QString AppSettings::hwdec() const
{
    return m_settings.value("playback/hwdec", "auto-safe").toString();
}
void AppSettings::setHwdec(const QString &v)
{
    store("playback/hwdec", v, &AppSettings::hwdecChanged);
}

int AppSettings::defaultQualityHeight() const
{
    return m_settings.value("playback/defaultQualityHeight", 720).toInt();
}
void AppSettings::setDefaultQualityHeight(int v)
{
    store("playback/defaultQualityHeight", qMax(0, v), &AppSettings::defaultQualityHeightChanged);
}

bool AppSettings::streamEngine() const
{
    return m_settings.value("playback/streamEngine", true).toBool();
}
void AppSettings::setStreamEngine(bool v)
{
    store("playback/streamEngine", v, &AppSettings::streamEngineChanged);
}

bool AppSettings::prefetchTranscript() const
{
    return m_settings.value("subtitles/prefetch", true).toBool();
}
void AppSettings::setPrefetchTranscript(bool v)
{
    store("subtitles/prefetch", v, &AppSettings::prefetchTranscriptChanged);
}

int AppSettings::cacheForwardMiB() const
{
    return m_settings.value("playback/cacheForwardMiB", 64).toInt();
}
void AppSettings::setCacheForwardMiB(int v)
{
    store("playback/cacheForwardMiB", v, &AppSettings::cacheForwardMiBChanged);
}

int AppSettings::cacheBackMiB() const
{
    return m_settings.value("playback/cacheBackMiB", 32).toInt();
}
void AppSettings::setCacheBackMiB(int v)
{
    store("playback/cacheBackMiB", v, &AppSettings::cacheBackMiBChanged);
}

QString AppSettings::asrModel() const
{
    return m_settings.value("asr/model", "base").toString();
}
void AppSettings::setAsrModel(const QString &v)
{
    store("asr/model", v, &AppSettings::asrModelChanged);
}

QString AppSettings::contextProvider() const
{
    // Context AI is a client only. An older "llama" value falls back to Gemini.
    // The chosen AI API is stored as "api:<id>". Only older values ("gemini", "openai", "llama")
    // that no longer name an entry fall back to Gemini.
    const QString stored = m_settings.value(QStringLiteral("contextAi/provider"), QStringLiteral("gemini")).toString();
    if (stored.startsWith(QStringLiteral("api:")))
        return stored;
    return stored == u"openai" ? stored : QStringLiteral("gemini");
}
void AppSettings::setContextProvider(const QString &v)
{
    store("contextAi/provider", v, &AppSettings::contextProviderChanged);
    emit contextModelChanged();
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

QString AppSettings::googleEmail() const
{
    return m_settings.value("google/email").toString();
}
void AppSettings::setGoogleEmail(const QString &v)
{
    store("google/email", v, &AppSettings::googleEmailChanged);
}

QString AppSettings::googleRefreshToken() const
{
    return m_settings.value("google/refreshToken").toString();
}
void AppSettings::setGoogleRefreshToken(const QString &v)
{
    store("google/refreshToken", v, &AppSettings::googleRefreshTokenChanged);
}

QString AppSettings::googleOwnClientId() const
{
    return m_settings.value("google/ownClientId").toString();
}
void AppSettings::setGoogleOwnClientId(const QString &v)
{
    store("google/ownClientId", v, &AppSettings::googleOwnClientChanged);
}

QString AppSettings::googleOwnClientSecret() const
{
    return m_settings.value("google/ownClientSecret").toString();
}
void AppSettings::setGoogleOwnClientSecret(const QString &v)
{
    store("google/ownClientSecret", v, &AppSettings::googleOwnClientChanged);
}

QString AppSettings::backupSchedule() const
{
    return m_settings.value("backup/schedule", "off").toString();
}
void AppSettings::setBackupSchedule(const QString &v)
{
    store("backup/schedule", v, &AppSettings::backupScheduleChanged);
}

QString AppSettings::lastBackupAt() const
{
    return m_settings.value("backup/lastAt").toString();
}
void AppSettings::setLastBackupAt(const QString &v)
{
    store("backup/lastAt", v, &AppSettings::lastBackupAtChanged);
}

qint64 AppSettings::lastBackupBytes() const
{
    return m_settings.value("backup/lastBytes", 0).toLongLong();
}
void AppSettings::setLastBackupBytes(qint64 v)
{
    store("backup/lastBytes", v, &AppSettings::lastBackupBytesChanged);
}

QString AppSettings::lastBackupFileId() const
{
    return m_settings.value("backup/lastFileId").toString();
}
void AppSettings::setLastBackupFileId(const QString &v)
{
    store("backup/lastFileId", v, &AppSettings::lastBackupFileIdChanged);
}

namespace {
// location -> text maps from the old settings-based history. Stored as a
// JSON string: a QVariantMap would become registry subkeys on Windows, and
// URL keys contain "/" and ":", which mangles them there. Only read now to
// migrate old history into SQLite.
QVariantMap stringMap(const QSettings &settings, const QString &key)
{
    const QJsonDocument doc = QJsonDocument::fromJson(settings.value(key).toString().toUtf8());
    return doc.isObject() ? doc.object().toVariantMap() : QVariantMap{};
}
} // namespace

// ── Watch history (SQLite, like the word list) ─────────────────────────────
// History used to live in QSettings as a string list plus two JSON maps.
// That was fragile (three keys to keep in sync, URL keys mangled by some
// settings backends) and entries could vanish. It now lives in the same
// SQLite database as the word list (its own table): one row per source
// link/path the user opened, with the
// display name (file name for local/web files, video title for source
// plugins such as YouTube) and the source label. Only the newest 200 rows
// are kept; older ones are deleted as new ones arrive.
namespace {
constexpr int kHistoryLimit = 200;

QSqlDatabase historyDb()
{
    static QSqlDatabase db;
    if (db.isOpen())
        return db;
    // Same database file as the word list, its own table.
    const QString path = AppPaths::wordsDatabasePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("langplayer-history"));
    db.setDatabaseName(path);
    if (!db.open()) {
        qWarning() << "Watch history database could not be opened:" << db.lastError().text();
        return db;
    }
    QSqlQuery q(db);
    q.exec(QStringLiteral("PRAGMA journal_mode = WAL"));
    q.exec(QStringLiteral("PRAGMA synchronous = NORMAL"));
    if (!q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS watch_history ("
                               "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                               "location TEXT NOT NULL UNIQUE,"
                               "name TEXT NOT NULL DEFAULT '',"
                               "source TEXT NOT NULL DEFAULT '',"
                               "played_at INTEGER NOT NULL DEFAULT 0)")))
        qWarning() << "Watch history table could not be created:" << q.lastError().text();
    // Per-video "use as translation" choices, keyed by the same source
    // link/path as watch history. Its own table so replaying a video (which
    // rewrites its history row) never loses the choice.
    if (!q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS video_translation ("
                               "location TEXT PRIMARY KEY,"
                               "choice TEXT NOT NULL DEFAULT '',"
                               "updated_at INTEGER NOT NULL DEFAULT 0)")))
        qWarning() << "Translation choice table could not be created:" << q.lastError().text();
    return db;
}

void trimHistory(QSqlDatabase &db)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM watch_history WHERE id NOT IN "
                             "(SELECT id FROM watch_history ORDER BY id DESC LIMIT ?)"));
    q.addBindValue(kHistoryLimit);
    q.exec();
}

// One-time move of the old QSettings history into SQLite, oldest first so
// the row order stays newest-last. The old keys are removed afterwards.
void migrateHistoryFromSettings(QSettings &settings)
{
    const QStringList list = settings.value(QStringLiteral("recent")).toStringList();
    if (list.isEmpty())
        return;
    QSqlDatabase db = historyDb();
    if (!db.isOpen())
        return;
    QSqlQuery count(db);
    if (count.exec(QStringLiteral("SELECT COUNT(*) FROM watch_history")) && count.next() &&
        count.value(0).toInt() > 0) {
        // SQLite already has history; the settings copy is stale.
    } else {
        const QVariantMap titles = stringMap(settings, QStringLiteral("recentTitles"));
        const QVariantMap sources = stringMap(settings, QStringLiteral("recentSources"));
        db.transaction();
        for (auto it = list.crbegin(); it != list.crend(); ++it) {
            QSqlQuery q(db);
            q.prepare(QStringLiteral("INSERT OR IGNORE INTO watch_history(location, name, source, played_at) "
                                     "VALUES(?, ?, ?, ?)"));
            q.addBindValue(*it);
            q.addBindValue(titles.value(*it).toString());
            q.addBindValue(sources.value(*it).toString());
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            q.exec();
        }
        trimHistory(db);
        db.commit();
    }
    settings.remove(QStringLiteral("recent"));
    settings.remove(QStringLiteral("recentTitles"));
    settings.remove(QStringLiteral("recentSources"));
    settings.sync();
}

// Display name recorded with an entry: the file name for local and direct
// web files. Source-plugin links (YouTube etc.) get their real title via
// setRecentTitle() once known; until then this is only a placeholder.
QString historyFileName(const QString &location)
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
} // namespace

QStringList AppSettings::recent() const
{
    migrateHistoryFromSettings(m_settings);
    QStringList out;
    QSqlDatabase db = historyDb();
    if (!db.isOpen())
        return out;
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT location FROM watch_history ORDER BY id DESC LIMIT ?"));
    q.addBindValue(kHistoryLimit);
    if (q.exec()) {
        while (q.next())
            out << q.value(0).toString();
    }
    return out;
}

void AppSettings::addRecent(const QString &location, const QString &title)
{
    const QString loc = location.trimmed();
    if (loc.isEmpty())
        return;
    migrateHistoryFromSettings(m_settings);
    QSqlDatabase db = historyDb();
    if (!db.isOpen())
        return;
    // Replaying moves the entry to the front; keep the name/source already
    // known for it unless a fresh title was given.
    QString name = title.trimmed();
    QString source = QStringLiteral(""); // null QString binds as SQL NULL
    {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("SELECT name, source FROM watch_history WHERE location = ?"));
        q.addBindValue(loc);
        if (q.exec() && q.next()) {
            if (name.isEmpty())
                name = q.value(0).toString();
            source = q.value(1).toString();
        }
    }
    if (name.isEmpty())
        name = historyFileName(loc);
    db.transaction();
    QSqlQuery del(db);
    del.prepare(QStringLiteral("DELETE FROM watch_history WHERE location = ?"));
    del.addBindValue(loc);
    del.exec();
    QSqlQuery ins(db);
    ins.prepare(QStringLiteral("INSERT INTO watch_history(location, name, source, played_at) "
                               "VALUES(?, ?, ?, ?)"));
    ins.addBindValue(loc);
    ins.addBindValue(name);
    ins.addBindValue(source);
    ins.addBindValue(QDateTime::currentMSecsSinceEpoch());
    if (!ins.exec())
        qWarning() << "Watch history could not be recorded:" << ins.lastError().text();
    trimHistory(db);
    db.commit();
    emit recentChanged();
}

void AppSettings::removeRecent(const QString &location)
{
    migrateHistoryFromSettings(m_settings);
    QSqlDatabase db = historyDb();
    if (!db.isOpen())
        return;
    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM watch_history WHERE location = ?"));
    q.addBindValue(location);
    if (q.exec() && q.numRowsAffected() > 0)
        emit recentChanged();
}

void AppSettings::setRecentTitle(const QString &location, const QString &title)
{
    const QString clean = title.trimmed();
    if (location.isEmpty() || clean.isEmpty())
        return;
    // Local and direct web files are shown by file name, never by a title
    // the player happened to report. Only links a source plugin claimed
    // (its name is stored as the source) are shown by their real title.
    const QString source = recentSource(location);
    if (source == tr("Local") || source == tr("Web"))
        return;
    migrateHistoryFromSettings(m_settings);
    QSqlDatabase db = historyDb();
    if (!db.isOpen())
        return;
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE watch_history SET name = ? WHERE location = ? AND name <> ?"));
    q.addBindValue(clean);
    q.addBindValue(location);
    q.addBindValue(clean);
    if (q.exec() && q.numRowsAffected() > 0)
        emit recentChanged();
}

void AppSettings::clearRecent()
{
    migrateHistoryFromSettings(m_settings);
    QSqlDatabase db = historyDb();
    if (db.isOpen()) {
        QSqlQuery q(db);
        q.exec(QStringLiteral("DELETE FROM watch_history"));
        q.exec(QStringLiteral("DELETE FROM video_translation"));
    }
    m_settings.remove(QStringLiteral("recent"));
    m_settings.remove(QStringLiteral("recentTitles"));
    m_settings.remove(QStringLiteral("recentSources"));
    m_settings.sync();
    emit recentChanged();
}

QString AppSettings::recentLabel(const QString &location) const
{
    migrateHistoryFromSettings(m_settings);
    QSqlDatabase db = historyDb();
    if (db.isOpen()) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("SELECT name FROM watch_history WHERE location = ?"));
        q.addBindValue(location);
        if (q.exec() && q.next()) {
            const QString name = q.value(0).toString().trimmed();
            if (!name.isEmpty())
                return name;
        }
    }
    return historyFileName(location);
}

void AppSettings::setRecentSource(const QString &location, const QString &source)
{
    const QString clean = source.trimmed();
    if (location.isEmpty() || clean.isEmpty())
        return;
    migrateHistoryFromSettings(m_settings);
    QSqlDatabase db = historyDb();
    if (!db.isOpen())
        return;
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE watch_history SET source = ? WHERE location = ? AND source <> ?"));
    q.addBindValue(clean);
    q.addBindValue(location);
    q.addBindValue(clean);
    if (q.exec() && q.numRowsAffected() > 0)
        emit recentChanged();
}

QString AppSettings::translationChoice(const QString &location) const
{
    if (location.isEmpty())
        return {};
    QSqlDatabase db = historyDb();
    if (!db.isOpen())
        return {};
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT choice FROM video_translation WHERE location = ?"));
    q.addBindValue(location);
    if (q.exec() && q.next())
        return q.value(0).toString();
    return {};
}

void AppSettings::setTranslationChoice(const QString &location, const QString &choice)
{
    if (location.isEmpty())
        return;
    QSqlDatabase db = historyDb();
    if (!db.isOpen())
        return;
    QSqlQuery q(db);
    if (choice.isEmpty()) {
        q.prepare(QStringLiteral("DELETE FROM video_translation WHERE location = ?"));
        q.addBindValue(location);
        q.exec();
        return;
    }
    q.prepare(QStringLiteral("INSERT INTO video_translation(location, choice, updated_at) VALUES(?, ?, ?) "
                             "ON CONFLICT(location) DO UPDATE SET choice = excluded.choice, "
                             "updated_at = excluded.updated_at"));
    q.addBindValue(location);
    q.addBindValue(choice);
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    if (!q.exec())
        qWarning() << "Translation choice could not be recorded:" << q.lastError().text();
    // Keep the newest choices only, like watch history.
    QSqlQuery trim(db);
    trim.exec(QStringLiteral("DELETE FROM video_translation WHERE location NOT IN "
                             "(SELECT location FROM video_translation ORDER BY updated_at DESC LIMIT 500)"));
}

QString AppSettings::recentSource(const QString &location) const
{
    migrateHistoryFromSettings(m_settings);
    QSqlDatabase db = historyDb();
    if (db.isOpen()) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("SELECT source FROM watch_history WHERE location = ?"));
        q.addBindValue(location);
        if (q.exec() && q.next()) {
            const QString stored = q.value(0).toString().trimmed();
            if (!stored.isEmpty())
                return stored;
        }
    }
    const QUrl url = QUrl::fromUserInput(location);
    if (url.isLocalFile() || url.scheme().isEmpty())
        return tr("Local");
    // A source plugin's own name is stored with the entry and returned above;
    // the app itself only labels links generically.
    return tr("Web");
}

QVariantList AppSettings::languages() const
{
    return Languages::model();
}

QJsonObject AppSettings::exportJson() const
{
    QJsonObject object;
    const QStringList keys = m_settings.allKeys();
    for (const QString &key : keys) {
        if (key.startsWith(QStringLiteral("speech/")))
            continue;
        // Bring-your-own Google credentials are secrets for this computer only;
        // they must never travel inside a backup file.
        if (key.startsWith(QStringLiteral("google/ownClient")))
            continue;
        object.insert(key, QJsonValue::fromVariant(m_settings.value(key)));
    }
    if (!object.contains(QStringLiteral("contextAi/prompt")))
        object.insert(QStringLiteral("contextAi/prompt"), contextPrompt());
    // Watch history lives in SQLite now, not in settings; carry it along.
    QJsonArray history;
    QSqlDatabase db = historyDb();
    if (db.isOpen()) {
        QSqlQuery q(db);
        if (q.exec(QStringLiteral("SELECT location, name, source, played_at FROM watch_history "
                                  "ORDER BY id ASC"))) {
            while (q.next()) {
                history.append(QJsonObject{{QStringLiteral("location"), q.value(0).toString()},
                                           {QStringLiteral("name"), q.value(1).toString()},
                                           {QStringLiteral("source"), q.value(2).toString()},
                                           {QStringLiteral("playedAt"), q.value(3).toLongLong()}});
            }
        }
    }
    object.insert(QStringLiteral("watchHistory"), history);
    return object;
}

void AppSettings::importJson(const QJsonObject &object)
{
    for (auto it = object.begin(); it != object.end(); ++it) {
        // Backups from older versions may carry speech-source settings and API keys; ignore them.
        if (it.key().startsWith(QStringLiteral("speech/")))
            continue;
        if (it.key().startsWith(QStringLiteral("google/ownClient")))
            continue;
        if (it.key() == QStringLiteral("watchHistory"))
            continue;
        m_settings.setValue(it.key(), it.value().toVariant());
    }
    if (object.contains(QStringLiteral("watchHistory"))) {
        QSqlDatabase db = historyDb();
        if (db.isOpen()) {
            db.transaction();
            QSqlQuery clear(db);
            clear.exec(QStringLiteral("DELETE FROM watch_history"));
            for (const QJsonValue &value : object.value(QStringLiteral("watchHistory")).toArray()) {
                const QJsonObject entry = value.toObject();
                const QString location = entry.value(QStringLiteral("location")).toString().trimmed();
                if (location.isEmpty())
                    continue;
                QSqlQuery q(db);
                q.prepare(QStringLiteral("INSERT OR REPLACE INTO watch_history"
                                         "(location, name, source, played_at) VALUES(?, ?, ?, ?)"));
                q.addBindValue(location);
                q.addBindValue(entry.value(QStringLiteral("name")).toString());
                q.addBindValue(entry.value(QStringLiteral("source")).toString());
                q.addBindValue(entry.value(QStringLiteral("playedAt")).toVariant().toLongLong());
                q.exec();
            }
            trimHistory(db);
            db.commit();
        }
    }
    // A backup from an older version still has the old key layout.
    if (object.contains(QStringLiteral("translation/apiKey")) ||
        object.contains(QStringLiteral("google/clientSecret")) || object.contains(QStringLiteral("google/clientId"))) {
        m_settings.setValue(QStringLiteral("ai/migrated"), false);
        migrate();
    }
    emit studyLangChanged();
    emit nativeLangChanged();
    emit layoutChanged();
    emit volumeChanged();
    emit translationProviderChanged();
    emit aiApisChanged();
    emit subtitleScaleChanged();
    emit gameFontScaleChanged();
    emit autoPlayWordAudioChanged();
    emit autoRepeatCountChanged();
    emit offlineDictionaryChanged();
    emit touchpadGesturesChanged();
    emit hwdecChanged();
    emit streamEngineChanged();
    emit prefetchTranscriptChanged();
    emit cacheForwardMiBChanged();
    emit cacheBackMiBChanged();
    emit asrModelChanged();
    emit contextProviderChanged();
    emit contextPromptChanged();
    emit googleEmailChanged();
    emit googleRefreshTokenChanged();
    emit backupScheduleChanged();
    emit lastBackupAtChanged();
    emit lastBackupBytesChanged();
    emit lastBackupFileIdChanged();
    emit recentChanged();
}

QJsonArray AppSettings::aiList() const
{
    return QJsonDocument::fromJson(m_settings.value(QStringLiteral("ai/list")).toString().toUtf8()).array();
}

void AppSettings::setAiList(const QJsonArray &list)
{
    m_settings.setValue(QStringLiteral("ai/list"),
                        QString::fromUtf8(QJsonDocument(list).toJson(QJsonDocument::Compact)));
    ++m_aiApisRevision;
    emit aiApisChanged();
}

QVariantList AppSettings::aiApis() const
{
    QVariantList out;
    for (const QJsonValue &v : aiList())
        out << v.toObject().toVariantMap();
    return out;
}

QVariantMap AppSettings::aiApi(const QString &id) const
{
    for (const QJsonValue &v : aiList()) {
        if (v.toObject().value(QStringLiteral("id")).toString() == id)
            return v.toObject().toVariantMap();
    }
    return {};
}

QString AppSettings::addAiApi(const QString &name, const QString &type)
{
    QJsonArray list = aiList();
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString base;
    QString model;
    if (type == u"openai") {
        base = QStringLiteral("https://api.openai.com/v1");
        model = QStringLiteral("gpt-4o-mini");
    } else if (type == u"gemini") {
        model = QStringLiteral("gemini-2.5-flash");
    } else if (type == u"anthropic") {
        model = QStringLiteral("claude-3-5-haiku-latest");
    }
    list.append(QJsonObject{{"id", id},
                            {"name", name.trimmed().isEmpty() ? type : name.trimmed()},
                            {"type", type},
                            {"apiKey", ""},
                            {"baseUrl", base},
                            {"model", model}});
    setAiList(list);
    return id;
}

void AppSettings::updateAiApi(const QString &id, const QString &field, const QString &value)
{
    if (field != u"name" && field != u"type" && field != u"apiKey" && field != u"baseUrl" && field != u"model")
        return;
    QJsonArray list = aiList();
    for (int i = 0; i < list.size(); ++i) {
        QJsonObject entry = list.at(i).toObject();
        if (entry.value(QStringLiteral("id")).toString() != id)
            continue;
        entry.insert(field, value.trimmed());
        list.replace(i, entry);
        setAiList(list);
        return;
    }
}

void AppSettings::removeAiApi(const QString &id)
{
    QJsonArray list = aiList();
    for (int i = 0; i < list.size(); ++i) {
        if (list.at(i).toObject().value(QStringLiteral("id")).toString() == id) {
            list.removeAt(i);
            setAiList(list);
            return;
        }
    }
}

QVariantMap AppSettings::translationApi() const
{
    const QString provider = translationProvider();
    if (!provider.startsWith(QStringLiteral("api:")))
        return {};
    return aiApi(provider.mid(4));
}

namespace {
QString contextApiId(const QSettings &settings)
{
    const QString provider = settings.value(QStringLiteral("contextAi/provider")).toString();
    return provider.startsWith(QStringLiteral("api:")) ? provider.mid(4) : QString();
}

QJsonObject contextModelMap(const QSettings &settings)
{
    return QJsonDocument::fromJson(settings.value(QStringLiteral("contextAi/models")).toString().toUtf8()).object();
}
} // namespace

QString AppSettings::contextModel() const
{
    const QString id = contextApiId(m_settings);
    if (id.isEmpty())
        return {};
    const QString override = contextModelMap(m_settings).value(id).toString().trimmed();
    return override.isEmpty() ? aiApi(id).value(QStringLiteral("model")).toString() : override;
}

void AppSettings::setContextModel(const QString &v)
{
    const QString id = contextApiId(m_settings);
    if (id.isEmpty())
        return;
    QJsonObject map = contextModelMap(m_settings);
    const QString model = v.trimmed();
    // The model saved on the API entry is the default, so choosing it stores no override.
    if (model.isEmpty() || model == aiApi(id).value(QStringLiteral("model")).toString())
        map.remove(id);
    else
        map.insert(id, model);
    m_settings.setValue(QStringLiteral("contextAi/models"),
                        QString::fromUtf8(QJsonDocument(map).toJson(QJsonDocument::Compact)));
    emit contextModelChanged();
}

void AppSettings::refreshContextModels()
{
    const int serial = ++m_contextModelsSerial;
    const QString id = contextApiId(m_settings);
    const QVariantMap api = id.isEmpty() ? QVariantMap{} : aiApi(id);
    if (m_contextModelsApiId != id) {
        m_contextModelsApiId = id;
        m_contextModelChoices.clear();
    }
    m_contextModelsError.clear();
    const QString type = api.value(QStringLiteral("type")).toString();
    const QString key = api.value(QStringLiteral("apiKey")).toString();
    if (api.isEmpty() || (type != u"openai" && type != u"gemini" && type != u"anthropic")) {
        m_contextModelsBusy = false;
        emit contextModelsChanged();
        return;
    }
    if (key.isEmpty() && type != u"openai") {
        m_contextModelsBusy = false;
        m_contextModelsError = tr("Add an API key for this AI API to load its model list, or type a model name.");
        emit contextModelsChanged();
        return;
    }
    QNetworkRequest req;
    if (type == u"gemini") {
        req.setUrl(QUrl(QStringLiteral("https://generativelanguage.googleapis.com/v1beta/models?pageSize=1000")));
        req.setRawHeader("x-goog-api-key", key.toUtf8());
    } else if (type == u"anthropic") {
        req.setUrl(QUrl(QStringLiteral("https://api.anthropic.com/v1/models?limit=1000")));
        req.setRawHeader("x-api-key", key.toUtf8());
        req.setRawHeader("anthropic-version", "2023-06-01");
    } else {
        QString base = api.value(QStringLiteral("baseUrl")).toString().trimmed();
        if (base.isEmpty())
            base = QStringLiteral("https://api.openai.com/v1");
        while (base.endsWith(u'/'))
            base.chop(1);
        req.setUrl(QUrl(base + QStringLiteral("/models")));
        if (!key.isEmpty())
            req.setRawHeader("Authorization", "Bearer " + key.toUtf8());
    }
    req.setTransferTimeout(15000);
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    m_contextModelsBusy = true;
    emit contextModelsChanged();
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, serial, id, type] {
        reply->deleteLater();
        if (serial != m_contextModelsSerial)
            return;
        m_contextModelsBusy = false;
        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        if (reply->error() != QNetworkReply::NoError) {
            const QString message =
                root.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString();
            m_contextModelsError = tr("Couldn't load the model list (%1). You can type a model name.")
                                       .arg(message.isEmpty() ? reply->errorString() : message);
            emit contextModelsChanged();
            return;
        }
        QStringList models;
        const QJsonArray list =
            root.value(type == u"gemini" ? QStringLiteral("models") : QStringLiteral("data")).toArray();
        for (const QJsonValue &v : list) {
            const QJsonObject o = v.toObject();
            if (type == u"gemini") {
                bool generates = false;
                for (const QJsonValue &mth : o.value(QStringLiteral("supportedGenerationMethods")).toArray())
                    generates = generates || mth.toString() == u"generateContent";
                if (!generates)
                    continue;
                QString name = o.value(QStringLiteral("name")).toString();
                if (name.startsWith(QStringLiteral("models/")))
                    name = name.mid(7);
                models << name;
            } else {
                models << o.value(QStringLiteral("id")).toString();
            }
        }
        models.removeAll(QString());
        models.removeDuplicates();
        models.sort(Qt::CaseInsensitive);
        m_contextModelsApiId = id;
        m_contextModelChoices = models;
        if (models.isEmpty())
            m_contextModelsError = tr("This AI API returned no models. You can type a model name.");
        emit contextModelsChanged();
    });
}

QVariantMap AppSettings::contextApi() const
{
    const QString provider = m_settings.value(QStringLiteral("contextAi/provider")).toString();
    if (provider.startsWith(QStringLiteral("api:"))) {
        QVariantMap api = aiApi(provider.mid(4));
        if (!api.isEmpty()) {
            const QString override = contextModelMap(m_settings).value(provider.mid(4)).toString().trimmed();
            if (!override.isEmpty())
                api.insert(QStringLiteral("model"), override);
        }
        return api;
    }
    return {};
}
