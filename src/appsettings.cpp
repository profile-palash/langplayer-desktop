#include "appsettings.h"

#include "apppaths.h"
#include "database.h"
#include "languages.h"
#include "secretstore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QQmlEngine>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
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
    // #134: bring-your-own Google client is removed; one Google path,
    // secret compiled in core. A refresh token made under an own client
    // belongs to that client, so sign out rather than keep a dead token.
    if (m_settings.contains(QStringLiteral("google/ownClientId")) ||
        m_settings.contains(QStringLiteral("google/ownClientSecret"))) {
        m_settings.remove(QStringLiteral("google/ownClientId"));
        m_settings.remove(QStringLiteral("google/ownClientSecret"));
        m_settings.remove(QStringLiteral("google/email"));
        m_settings.remove(QStringLiteral("google/refreshToken"));
    }
    // Old single last-backup state belonged to built-in Google backup;
    // move it under the Google backup add-on id, then drop the old keys.
    if (m_settings.contains(QStringLiteral("backup/lastAt"))) {
        const QString googleId = QStringLiteral("org.langplayer.backup.google");
        if (!m_settings.contains(QStringLiteral("backupState/%1/lastAt").arg(googleId))) {
            m_settings.setValue(QStringLiteral("backupState/%1/lastAt").arg(googleId),
                                m_settings.value(QStringLiteral("backup/lastAt")));
            m_settings.setValue(QStringLiteral("backupState/%1/lastBytes").arg(googleId),
                                m_settings.value(QStringLiteral("backup/lastBytes")));
            m_settings.setValue(QStringLiteral("backupState/%1/lastId").arg(googleId),
                                m_settings.value(QStringLiteral("backup/lastFileId")));
        }
        m_settings.remove(QStringLiteral("backup/lastAt"));
        m_settings.remove(QStringLiteral("backup/lastBytes"));
        m_settings.remove(QStringLiteral("backup/lastFileId"));
    }

    // Drop the old speech-source settings (including any API keys stored
    // for them) so they are ignored and do not linger. The current
    // computer-voice/downloaded-voice choice (#161) lives under dictionary/, not
    // speech/, so this never touches it.
    m_settings.remove(QStringLiteral("speech"));

    // Issues #131/#132: translation and word help are add-on only, and AI
    // settings belong to the Context add-on, not core. One-time move of
    // the previously chosen AI entry (provider/key/model/base URL/prompt,
    // copied as opaque values) into that add-on's generic per-add-on
    // settings, only where nothing is stored there yet, then the old
    // AI-specific keys are removed. Keys are never logged.
    const QJsonArray list =
        QJsonDocument::fromJson(m_settings.value(QStringLiteral("ai/list")).toString().toUtf8()).array();
    const QString chosen = m_settings.value(QStringLiteral("contextAi/provider")).toString();
    QJsonObject entry;
    for (const QJsonValue &v : list) {
        const QJsonObject candidate = v.toObject();
        if (candidate.value(QStringLiteral("type")).toString() == u"deepl")
            continue; // translation-only; word help cannot use it
        if (entry.isEmpty())
            entry = candidate;
        if (chosen == QStringLiteral("api:") + candidate.value(QStringLiteral("id")).toString())
            entry = candidate;
    }
    if (entry.isEmpty()) {
        // Older layouts: one key per provider, or the shared translation key.
        const QString provider = chosen == u"openai" ? chosen : QStringLiteral("gemini");
        QString key = m_settings.value(QStringLiteral("ai/%1ApiKey").arg(provider)).toString();
        if (key.isEmpty())
            key = m_settings.value(QStringLiteral("translation/apiKey")).toString();
        if (!key.isEmpty() || m_settings.contains(QStringLiteral("ai/openaiBaseUrl")))
            entry = QJsonObject{
                {QStringLiteral("type"), provider},
                {QStringLiteral("apiKey"), key},
                {QStringLiteral("baseUrl"), m_settings.value(QStringLiteral("ai/openaiBaseUrl")).toString()},
                {QStringLiteral("model"), m_settings.value(QStringLiteral("ai/openaiModel")).toString()}};
    }
    const auto moveValue = [this](const QString &field, const QString &value) {
        const QString storageKey = QStringLiteral("pluginSettings/context-ai/%1").arg(field);
        if (value.trimmed().isEmpty())
            return;
        if (field == QStringLiteral("apiKey")) {
            // A key, not a plain setting: keychain/fallback (#188).
            if (SecretStore::instance()->read(QStringLiteral("plugin/context-ai/apiKey"), storageKey).isEmpty())
                SecretStore::instance()->write(QStringLiteral("plugin/context-ai/apiKey"), storageKey, value.trimmed());
        } else if (m_settings.value(storageKey).toString().isEmpty()) {
            m_settings.setValue(storageKey, value.trimmed());
        }
    };
    if (!entry.isEmpty()) {
        QString model = entry.value(QStringLiteral("model")).toString();
        const QJsonObject overrides =
            QJsonDocument::fromJson(m_settings.value(QStringLiteral("contextAi/models")).toString().toUtf8()).object();
        const QString override = overrides.value(entry.value(QStringLiteral("id")).toString()).toString();
        if (!override.trimmed().isEmpty())
            model = override;
        moveValue(QStringLiteral("provider"), entry.value(QStringLiteral("type")).toString());
        moveValue(QStringLiteral("apiKey"), entry.value(QStringLiteral("apiKey")).toString());
        moveValue(QStringLiteral("baseUrl"), entry.value(QStringLiteral("baseUrl")).toString());
        moveValue(QStringLiteral("model"), model);
    }
    moveValue(QStringLiteral("prompt"), m_settings.value(QStringLiteral("contextAi/prompt")).toString());
    m_settings.remove(QStringLiteral("ai"));
    m_settings.remove(QStringLiteral("contextAi"));
    m_settings.remove(QStringLiteral("translation/provider"));
    m_settings.remove(QStringLiteral("translation/apiKey"));
    m_settings.remove(QStringLiteral("translation/openaiBaseUrl"));
    m_settings.remove(QStringLiteral("translation/openaiModel"));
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

QString AppSettings::speechProvider() const
{
    // "system", the legacy "voice" (migrated to a plugin id by Plugins
    // once the installed voice add-ons are known), or a voice plugin id.
    const QString value = m_settings.value("dictionary/speechProvider", "system").toString().trimmed().left(120);
    return value.isEmpty() ? QStringLiteral("system") : value;
}
void AppSettings::setSpeechProvider(const QString &v)
{
    const QString value = v.trimmed().left(120);
    store("dictionary/speechProvider", value.isEmpty() ? QStringLiteral("system") : value,
          &AppSettings::speechProviderChanged);
}

// Preferred add-on per capability (#227). Stored as one JSON object so
// capability keys containing ':' '>' or a host name survive every
// settings backend (registry subkeys would mangle them on Windows).
namespace {
QJsonObject preferredObject(const QSettings &settings)
{
    return QJsonDocument::fromJson(settings.value(QStringLiteral("preferredProviders")).toString().toUtf8()).object();
}
bool safeCapabilityKey(const QString &capability)
{
    if (capability.isEmpty() || capability.size() > 160)
        return false;
    for (const QChar c : capability)
        if (!(c.isLetterOrNumber() || c == u'-' || c == u'_' || c == u':' || c == u'>' || c == u'.'))
            return false;
    return true;
}
} // namespace

QString AppSettings::preferredProvider(const QString &capability) const
{
    if (!safeCapabilityKey(capability))
        return {};
    return preferredObject(m_settings).value(capability).toString().left(120);
}

void AppSettings::setPreferredProvider(const QString &capability, const QString &pluginId)
{
    if (!safeCapabilityKey(capability))
        return;
    QJsonObject object = preferredObject(m_settings);
    const QString id = pluginId.trimmed().left(120);
    if (object.value(capability).toString() == id)
        return;
    if (id.isEmpty())
        object.remove(capability);
    else
        object.insert(capability, id);
    m_settings.setValue(QStringLiteral("preferredProviders"),
                        QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)));
    m_settings.sync();
    emit preferredProvidersChanged();
}

QVariantMap AppSettings::preferredProviders() const
{
    return preferredObject(m_settings).toVariantMap();
}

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

QString AppSettings::activeThemeId() const
{
    return m_settings.value("appearance/themePluginId").toString().left(120);
}
void AppSettings::setActiveThemeId(const QString &v)
{
    store("appearance/themePluginId", v.left(120), &AppSettings::activeThemeIdChanged);
}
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

QString AppSettings::asrPluginId() const
{
    return m_settings.value("asr/pluginId").toString();
}
void AppSettings::setAsrPluginId(const QString &v)
{
    store("asr/pluginId", v, &AppSettings::asrPluginIdChanged);
}
QString AppSettings::asrLanguage() const
{
    return m_settings.value("asr/language").toString();
}
void AppSettings::setAsrLanguage(const QString &v)
{
    store("asr/language", v, &AppSettings::asrLanguageChanged);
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
    // Keychain when available, plain settings fallback otherwise
    // (#188); an old plain copy migrates on first read.
    return SecretStore::instance()->read(QStringLiteral("google/refreshToken"), QStringLiteral("google/refreshToken"));
}
void AppSettings::setGoogleRefreshToken(const QString &v)
{
    if (googleRefreshToken() == v)
        return;
    SecretStore::instance()->write(QStringLiteral("google/refreshToken"), QStringLiteral("google/refreshToken"), v);
    emit googleRefreshTokenChanged();
}

QString AppSettings::backupSchedule() const
{
    return m_settings.value("backup/schedule", "off").toString();
}
void AppSettings::setBackupSchedule(const QString &v)
{
    store("backup/schedule", v, &AppSettings::backupScheduleChanged);
}

QString AppSettings::backupPluginId() const
{
    return m_settings.value("backup/pluginId").toString();
}
void AppSettings::setBackupPluginId(const QString &v)
{
    store("backup/pluginId", v, &AppSettings::backupPluginIdChanged);
}

QString AppSettings::backupState(const QString &pluginId, const QString &field) const
{
    return m_settings.value(QStringLiteral("backupState/%1/%2").arg(pluginId, field)).toString();
}
void AppSettings::setBackupState(const QString &pluginId, const QString &field, const QString &value)
{
    m_settings.setValue(QStringLiteral("backupState/%1/%2").arg(pluginId, field), value);
    m_settings.sync();
    emit backupStateChanged();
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
    // Same database file as the word list, its own table, and the
    // same shared setup as the word-list connection (#186).
    db = Database::open(AppPaths::wordsDatabasePath(), QStringLiteral("langplayer-history"));
    if (!db.isOpen()) {
        qWarning() << "Watch history database could not be opened:" << db.lastError().text();
        return db;
    }
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS watch_history ("
                               "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                               "location TEXT NOT NULL UNIQUE,"
                               "name TEXT NOT NULL DEFAULT '',"
                               "source TEXT NOT NULL DEFAULT '',"
                               "played_at INTEGER NOT NULL DEFAULT 0)")))
        qWarning() << "Watch history table could not be created:" << q.lastError().text();
    q.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS watch_history_played_at "
                          "ON watch_history(played_at DESC, id DESC)"));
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
    // Only links an add-on claimed (its name is stored as the source)
    // take a title. Decided from the stored source, not from the
    // displayed "Local" / "Web" words.
    if (!recentHasStoredSource(location))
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
            if (stored.startsWith(QStringLiteral("plugin:"))) {
                const qsizetype bar = stored.indexOf(u'|');
                if (bar > 0)
                    return stored.mid(bar + 1);
            }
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
        // Google sign-in state is for this computer only: the refresh token
        // is a secret, and the email/own-client values must never travel
        // inside a backup file (#134).
        if (key.startsWith(QStringLiteral("google/")))
            continue;
        // Add-on settings never travel in a backup: they can hold
        // secrets (password fields), and core does not know which.
        if (key.startsWith(QStringLiteral("pluginSettings/")))
            continue;
        if (key.startsWith(QStringLiteral("backupState/")) || key.startsWith(QStringLiteral("backup/")))
            continue;
        // Dead built-in AI/translation settings never travel.
        if (key.startsWith(QStringLiteral("ai/")) || key.startsWith(QStringLiteral("contextAi/")) ||
            key.startsWith(QStringLiteral("translation/")))
            continue;
        object.insert(key, QJsonValue::fromVariant(m_settings.value(key)));
    }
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

void AppSettings::importJson(const QJsonObject &object, bool mergeHistory)
{
    for (auto it = object.begin(); it != object.end(); ++it) {
        // Backups from older versions may carry speech-source settings and API keys; ignore them.
        if (it.key().startsWith(QStringLiteral("speech/")))
            continue;
        // Older backups may carry Google sign-in state; never import it.
        if (it.key().startsWith(QStringLiteral("google/")))
            continue;
        if (it.key().startsWith(QStringLiteral("pluginSettings/")))
            continue;
        if (it.key().startsWith(QStringLiteral("backupState/")) || it.key().startsWith(QStringLiteral("backup/")))
            continue;
        if (it.key().startsWith(QStringLiteral("ai/")) || it.key().startsWith(QStringLiteral("contextAi/")) ||
            it.key().startsWith(QStringLiteral("translation/")))
            continue;
        if (it.key() == QStringLiteral("watchHistory"))
            continue;
        m_settings.setValue(it.key(), it.value().toVariant());
    }
    if (object.contains(QStringLiteral("watchHistory"))) {
        QSqlDatabase db = historyDb();
        if (db.isOpen()) {
            db.transaction();
            if (!mergeHistory) {
                QSqlQuery clear(db);
                clear.exec(QStringLiteral("DELETE FROM watch_history"));
            }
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
    // A backup from an older version may still carry AI settings in the
    // old layout; migrate them into the Context add-on settings either way.
    migrate();
    emit studyLangChanged();
    emit nativeLangChanged();
    emit layoutChanged();
    emit volumeChanged();
    emit subtitleScaleChanged();
    emit gameFontScaleChanged();
    emit autoPlayWordAudioChanged();
    emit speechProviderChanged();
    emit autoRepeatCountChanged();
    emit offlineDictionaryChanged();
    emit touchpadGesturesChanged();
    emit themeModeChanged();
    emit activeThemeIdChanged();
    emit hwdecChanged();
    emit streamEngineChanged();
    emit prefetchTranscriptChanged();
    emit cacheForwardMiBChanged();
    emit cacheBackMiBChanged();
    emit asrModelChanged();
    emit googleEmailChanged();
    emit googleRefreshTokenChanged();
    emit backupScheduleChanged();
    emit backupPluginIdChanged();
    emit backupStateChanged();
    emit recentChanged();
    emit preferredProvidersChanged();
    emit asrPluginIdChanged();
}

bool AppSettings::recentHasStoredSource(const QString &location) const
{
    migrateHistoryFromSettings(m_settings);
    QSqlDatabase db = historyDb();
    if (!db.isOpen())
        return false;
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT source FROM watch_history WHERE location = ?"));
    q.addBindValue(location);
    return q.exec() && q.next() && !q.value(0).toString().trimmed().isEmpty();
}

QString AppSettings::recentSourcePluginId(const QString &location) const
{
    QSqlDatabase db = historyDb();
    if (!db.isOpen())
        return {};
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT source FROM watch_history WHERE location = ?"));
    q.addBindValue(location);
    if (q.exec() && q.next()) {
        const QString stored = q.value(0).toString().trimmed();
        if (stored.startsWith(QStringLiteral("plugin:"))) {
            const qsizetype bar = stored.indexOf(u'|');
            return bar > 0 ? stored.mid(7, bar - 7) : stored.mid(7);
        }
    }
    return {};
}
