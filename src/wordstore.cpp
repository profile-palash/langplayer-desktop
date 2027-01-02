#include "wordstore.h"

#include "apppaths.h"
#include "appsettings.h"
#include "archive.h"
#include "database.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryFile>
#include <QUrl>
#include <QUuid>
#include <QVariant>

namespace {
WordStore *g_instance = nullptr;

// A default-constructed QString is null. The SQLite driver stores that as NULL, and the
// NOT NULL text columns reject the insert. An explicit empty string stays empty.
QString storedText(const QString &value)
{
    return value.isNull() ? QStringLiteral("") : value;
}

// One field for the five-line window. JSON keeps quotes and line breaks inside a cue intact.
QString packCues(const QStringList &lines)
{
    QJsonArray array;
    for (const QString &line : lines)
        array.append(line);
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

QStringList unpackCues(const QString &stored)
{
    QStringList lines;
    const QJsonDocument doc = QJsonDocument::fromJson(stored.toUtf8());
    if (doc.isArray()) {
        for (const QJsonValue &value : doc.array())
            lines << value.toString();
    }
    return lines;
}

QString rangeStartIso(const QString &rangeKey, const QDateTime &now)
{
    QDateTime start;
    if (rangeKey == u"day")
        start = now.date().startOfDay(now.timeZone());
    else if (rangeKey == u"week")
        start = now.addDays(-7);
    else if (rangeKey == u"month")
        start = now.addMonths(-1);
    else
        return {};
    return start.toUTC().toString(Qt::ISODateWithMs);
}
} // namespace

WordStore::WordStore(QObject *parent)
    : QObject(parent)
{
    openDatabase();
}

WordStore *WordStore::instance()
{
    if (!g_instance)
        g_instance = new WordStore(QCoreApplication::instance());
    return g_instance;
}

WordStore *WordStore::create(QQmlEngine *, QJSEngine *)
{
    WordStore *store = instance();
    QQmlEngine::setObjectOwnership(store, QQmlEngine::CppOwnership);
    return store;
}

namespace {
QString localFilePath(const QUrl &file)
{
    return file.isLocalFile() ? file.toLocalFile() : file.toString();
}

bool looksLikeSqlite(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    return file.read(16) == QByteArray("SQLite format 3\0", 16);
}

bool looksLikeTar(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() < 262)
        return false;
    if (!file.seek(257))
        return false;
    return file.read(5) == QByteArray("ustar");
}

// Saving over (or loading) the live words database itself would
// delete/merge the file the app has open. Compare canonical paths
// so a symlink or a different spelling of the same file is caught.
bool isLiveWordsDatabase(const QString &path)
{
    const QString live = QFileInfo(AppPaths::wordsDatabasePath()).canonicalFilePath();
    const QString chosen = QFileInfo(path).canonicalFilePath();
    if (!live.isEmpty() && !chosen.isEmpty())
        return live == chosen;
    return QFileInfo(path).absoluteFilePath() == QFileInfo(AppPaths::wordsDatabasePath()).absoluteFilePath();
}

// A words file is text; anything this big is not one, and the .tar
// path reads the whole archive into memory. Same cap as the zip
// reader in archive.cpp.
constexpr qint64 kMaxWordsFileBytes = 512 * 1024 * 1024;
} // namespace

bool WordStore::saveWordsToFile(const QString &path, QString *error)
{
    if (path.trimmed().isEmpty()) {
        const QString text = tr("Choose a file to save your words.");
        m_error = text;
        if (error)
            *error = text;
        emit errorChanged();
        return false;
    }
    if (QFileInfo(path).isDir() || isLiveWordsDatabase(path)) {
        const QString text = tr("Choose a different file to save your words.");
        m_error = text;
        if (error)
            *error = text;
        emit errorChanged();
        return false;
    }
    QString snapshotError;
    if (!backupTo(path, &snapshotError)) {
        const QString text = snapshotError.isEmpty() ? tr("Couldn't save your words to that file.") : snapshotError;
        m_error = text;
        if (error)
            *error = text;
        emit errorChanged();
        return false;
    }
    return true;
}

bool WordStore::loadWordsFromFile(const QString &path, int *added, QString *error)
{
    if (added)
        *added = 0;
    if (path.trimmed().isEmpty() || !QFileInfo::exists(path)) {
        const QString text = tr("That words file is missing.");
        m_error = text;
        if (error)
            *error = text;
        emit errorChanged();
        return false;
    }

    if (isLiveWordsDatabase(path) || QFileInfo(path).size() > kMaxWordsFileBytes) {
        const QString text = tr("That file is not a LangPlayer words file.");
        m_error = text;
        if (error)
            *error = text;
        emit errorChanged();
        return false;
    }

    QString snapshot = path;
    // Unique, private temp file for the words database inside a
    // backup .tar: a fixed name in the shared temp folder could be
    // pre-created or read by another program, and two loads could
    // overwrite each other. Closed before the merge so SQLite can
    // open it on Windows; removed when this object goes away.
    QTemporaryFile tempSnapshot;
    if (looksLikeTar(path) && !looksLikeSqlite(path)) {
        QString tarError;
        const QList<Archive::File> files = Archive::readTarFile(path, &tarError);
        QByteArray dbBytes;
        for (const Archive::File &file : files) {
            if (file.first == QLatin1String("words.sqlite")) {
                dbBytes = file.second;
                break;
            }
        }
        if (!dbBytes.startsWith(QByteArray("SQLite format 3\0", 16))) {
            const QString text = tarError.isEmpty() ? tr("That file is not a LangPlayer words file.") : tarError;
            m_error = text;
            if (error)
                *error = text;
            emit errorChanged();
            return false;
        }
        if (!tempSnapshot.open() || tempSnapshot.write(dbBytes) != dbBytes.size()) {
            const QString text = tr("Couldn't load words from that file.");
            m_error = text;
            if (error)
                *error = text;
            emit errorChanged();
            return false;
        }
        tempSnapshot.close();
        snapshot = tempSnapshot.fileName();
    } else if (!looksLikeSqlite(path)) {
        const QString text = tr("That file is not a LangPlayer words file.");
        m_error = text;
        if (error)
            *error = text;
        emit errorChanged();
        return false;
    }

    QString mergeError;
    const bool ok = mergeDatabase(snapshot, added, &mergeError);
    if (!ok) {
        const QString text = mergeError.isEmpty() ? tr("Couldn't load words from that file.") : mergeError;
        m_error = text;
        if (error)
            *error = text;
        emit errorChanged();
        return false;
    }
    return true;
}

bool WordStore::saveWordsToFile(const QUrl &file)
{
    return saveWordsToFile(localFilePath(file), nullptr);
}

int WordStore::loadWordsFromFile(const QUrl &file)
{
    int added = 0;
    if (!loadWordsFromFile(localFilePath(file), &added, nullptr))
        return -1;
    return added;
}

QString WordStore::normalize(const QString &word)
{
    return word.trimmed().toLower();
}

QStringList WordStore::five(const QStringList &cues)
{
    QStringList out = cues;
    while (out.size() < 5)
        out << QString();
    if (out.size() > 5)
        out = out.mid(0, 5);
    return out;
}

QString WordStore::contextKey(const QString &wordNorm, const QStringList &cues)
{
    const QStringList lines = five(cues);
    QByteArray raw = wordNorm.toUtf8();
    for (const QString &line : lines) {
        raw += '\x1f';
        raw += line.toUtf8();
    }
    return QString::fromLatin1(QCryptographicHash::hash(raw, QCryptographicHash::Sha256).toHex());
}

QString WordStore::Row::meaning() const
{
    const QString ai = aiContextDefinition.trimmed();
    if (!ai.isEmpty())
        return ai;
    const QString dict = dictDefinition.trimmed();
    if (!dict.isEmpty())
        return dict;
    return QString();
}

void WordStore::closeDatabase()
{
    if (m_db.isOpen())
        m_db.close();
    const QString name = m_db.connectionName();
    m_db = QSqlDatabase();
    if (!name.isEmpty())
        QSqlDatabase::removeDatabase(name);
}

bool WordStore::openDatabase()
{
    if (m_db.isOpen())
        return true;
    const QString path = AppPaths::wordsDatabasePath();
    const QString conn = QStringLiteral("langplayer-words-%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    // Shared setup with the history connection (#186): WAL,
    // synchronous=NORMAL, busy_timeout, foreign_keys.
    m_db = Database::open(path, conn);
    if (!m_db.isOpen()) {
        m_error = m_db.lastError().text();
        emit errorChanged();
        return false;
    }
    if (!ensureSchema())
        return false;
    m_error.clear();
    emit errorChanged();
    return true;
}

bool WordStore::ensureColumn(const QString &name, const QString &ddl)
{
    QSqlQuery info(m_db);
    if (!info.exec(QStringLiteral("PRAGMA table_info(saved_words)")))
        return false;
    while (info.next()) {
        if (info.value(1).toString() == name)
            return true;
    }
    QSqlQuery alter(m_db);
    return alter.exec(QStringLiteral("ALTER TABLE saved_words ADD COLUMN %1 %2").arg(name, ddl));
}

bool WordStore::ensureSchema()
{
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS schema_meta ("
                               "key TEXT PRIMARY KEY, value TEXT NOT NULL)"))) {
        m_error = q.lastError().text();
        return false;
    }
    if (!q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS saved_words ("
                               "id INTEGER PRIMARY KEY,"
                               "word TEXT NOT NULL,"
                               "word_norm TEXT NOT NULL,"
                               "cues TEXT NOT NULL DEFAULT '[]',"
                               "dict_definition TEXT NOT NULL DEFAULT '',"
                               "ai_context_definition TEXT NOT NULL DEFAULT '',"
                               "saved_at TEXT NOT NULL,"
                               "correct_count INTEGER NOT NULL DEFAULT 0,"
                               "wrong_count INTEGER NOT NULL DEFAULT 0,"
                               "consecutive_correct INTEGER NOT NULL DEFAULT 0,"
                               "status TEXT NOT NULL DEFAULT 'new',"
                               "context_key TEXT NOT NULL DEFAULT '')"))) {
        m_error = q.lastError().text();
        return false;
    }
    const struct {
        const char *name;
        const char *ddl;
    } columns[] = {
        {"word_norm", "TEXT NOT NULL DEFAULT ''"},       {"cues", "TEXT NOT NULL DEFAULT '[]'"},
        {"dict_definition", "TEXT NOT NULL DEFAULT ''"}, {"ai_context_definition", "TEXT NOT NULL DEFAULT ''"},
        {"saved_at", "TEXT NOT NULL DEFAULT ''"},        {"correct_count", "INTEGER NOT NULL DEFAULT 0"},
        {"wrong_count", "INTEGER NOT NULL DEFAULT 0"},   {"consecutive_correct", "INTEGER NOT NULL DEFAULT 0"},
        {"status", "TEXT NOT NULL DEFAULT 'new'"},       {"context_key", "TEXT NOT NULL DEFAULT ''"},
        {"translation", "TEXT NOT NULL DEFAULT ''"},     {"ipa", "TEXT NOT NULL DEFAULT ''"},
        {"language", "TEXT NOT NULL DEFAULT ''"},        {"source", "TEXT NOT NULL DEFAULT ''"},
    };
    for (const auto &column : columns) {
        if (!ensureColumn(QString::fromLatin1(column.name), QString::fromLatin1(column.ddl))) {
            m_error = QStringLiteral("Couldn't migrate column %1").arg(QString::fromLatin1(column.name));
            return false;
        }
    }
    if (!foldCueColumns())
        return false;
    // #169: error/install messages were once saved as translations.
    // Clear the known ones; real translations are untouched.
    {
        QSqlQuery clean(m_db);
        clean.exec(QStringLiteral("UPDATE saved_words SET translation = '' WHERE translation IN "
                                  "('(No translation available)') OR translation LIKE 'Install a translation add-on%' "
                                  "OR translation LIKE 'The translation add-on could not translate%'"));
    }
    // Words saved before the language column existed have no language. Give them the study
    // language chosen now, once, so they keep showing under the default Learning filter.
    // Rows are never removed here.
    {
        QSqlQuery done(m_db);
        bool backfilled = false;
        if (done.exec(QStringLiteral("SELECT value FROM schema_meta WHERE key = 'language_backfill'")))
            backfilled = done.next();
        if (!backfilled) {
            QString lang = AppSettings::instance()->studyLang().trimmed();
            if (lang.isEmpty())
                lang = QStringLiteral("en");
            QSqlQuery fill(m_db);
            fill.prepare(QStringLiteral("UPDATE saved_words SET language = ? WHERE language = ''"));
            fill.addBindValue(lang);
            if (!fill.exec()) {
                m_error = fill.lastError().text();
                return false;
            }
            QSqlQuery mark(m_db);
            mark.prepare(
                QStringLiteral("INSERT OR REPLACE INTO schema_meta(key, value) VALUES('language_backfill', ?)"));
            mark.addBindValue(lang);
            if (!mark.exec()) {
                m_error = mark.lastError().text();
                return false;
            }
        }
    }
    // Match-game answers with their time, for the Stats chart.
    if (!q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS match_attempts ("
                               "id INTEGER PRIMARY KEY,"
                               "at TEXT NOT NULL,"
                               "word_key TEXT NOT NULL DEFAULT '',"
                               "correct INTEGER NOT NULL DEFAULT 0,"
                               "UNIQUE(at, word_key, correct))"))) {
        m_error = q.lastError().text();
        return false;
    }
    if (!q.exec(QStringLiteral("CREATE UNIQUE INDEX IF NOT EXISTS saved_words_context_key "
                               "ON saved_words(context_key)"))) {
        m_error = q.lastError().text();
        return false;
    }
    // Practice filters by language + saved time and sorts newest first;
    // Stats reads attempts in time order (#177).
    for (const char *index : {"CREATE INDEX IF NOT EXISTS saved_words_saved_at ON saved_words(saved_at DESC, id DESC)",
                              "CREATE INDEX IF NOT EXISTS saved_words_language_saved "
                              "ON saved_words(language, saved_at DESC, id DESC)",
                              "CREATE INDEX IF NOT EXISTS match_attempts_at ON match_attempts(at, id)"}) {
        if (!q.exec(QString::fromLatin1(index))) {
            m_error = q.lastError().text();
            return false;
        }
    }
    q.exec(QStringLiteral("INSERT INTO schema_meta(key, value) VALUES('version', '2') "
                          "ON CONFLICT(key) DO UPDATE SET value = excluded.value"));
    return true;
}

bool WordStore::hasColumn(const QString &name) const
{
    QSqlQuery info(m_db);
    if (!info.exec(QStringLiteral("PRAGMA table_info(saved_words)")))
        return false;
    while (info.next()) {
        if (info.value(1).toString() == name)
            return true;
    }
    return false;
}

bool WordStore::foldCueColumns()
{
    if (!hasColumn(QStringLiteral("cue_before_2")))
        return true;
    QSqlQuery read(m_db);
    if (!read.exec(QStringLiteral("SELECT id, cue_before_2, cue_before_1, cue_active, cue_after_1, cue_after_2, cues "
                                  "FROM saved_words"))) {
        m_error = read.lastError().text();
        return false;
    }
    struct Packed {
        qint64 id;
        QString cues;
    };
    QList<Packed> updates;
    while (read.next()) {
        if (!read.value(6).toString().isEmpty() && read.value(6).toString() != QStringLiteral("[]"))
            continue;
        const QStringList lines{read.value(1).toString(), read.value(2).toString(), read.value(3).toString(),
                                read.value(4).toString(), read.value(5).toString()};
        updates.append(Packed{read.value(0).toLongLong(), packCues(five(lines))});
    }
    QSqlQuery write(m_db);
    if (!write.prepare(QStringLiteral("UPDATE saved_words SET cues = ? WHERE id = ?"))) {
        m_error = write.lastError().text();
        return false;
    }
    for (const Packed &item : updates) {
        write.bindValue(0, item.cues);
        write.bindValue(1, item.id);
        if (!write.exec()) {
            m_error = write.lastError().text();
            return false;
        }
    }
    const char *oldColumns[] = {"cue_before_2", "cue_before_1", "cue_active", "cue_after_1", "cue_after_2"};
    for (const char *name : oldColumns) {
        QSqlQuery drop(m_db);
        if (!drop.exec(QStringLiteral("ALTER TABLE saved_words DROP COLUMN %1").arg(QLatin1String(name)))) {
            m_error = drop.lastError().text();
            return false;
        }
    }
    return true;
}

qint64 WordStore::save(const QString &word, const QStringList &cues, const QString &dictDefinition,
                       const QString &aiDefinition, const QString &translation, const QString &ipa,
                       const QString &language, const QString &source)
{
    if (!m_db.isOpen() && !openDatabase())
        return -1;
    const QString shown = word.trimmed();
    const QString norm = normalize(shown);
    if (norm.isEmpty())
        return -1;
    const QStringList lines = five(cues);
    const QString key = contextKey(norm, lines);
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);

    const qint64 existing = findId(shown, lines);
    QSqlQuery q(m_db);
    if (existing >= 0) {
        // Same word and the same five cues: update the row. Counts and status stay.
        q.prepare(QStringLiteral("UPDATE saved_words SET word = ?, "
                                 "dict_definition = CASE WHEN ? != '' THEN ? ELSE dict_definition END, "
                                 "ai_context_definition = CASE WHEN ? != '' THEN ? ELSE ai_context_definition END, "
                                 "translation = CASE WHEN ? != '' THEN ? ELSE translation END, "
                                 "ipa = CASE WHEN ? != '' THEN ? ELSE ipa END, "
                                 "language = CASE WHEN ? != '' THEN ? ELSE language END, "
                                 "source = CASE WHEN ? != '' THEN ? ELSE source END, "
                                 "saved_at = ? WHERE id = ?"));
        q.addBindValue(storedText(shown));
        q.addBindValue(storedText(dictDefinition));
        q.addBindValue(storedText(dictDefinition));
        q.addBindValue(storedText(aiDefinition));
        q.addBindValue(storedText(aiDefinition));
        q.addBindValue(storedText(translation));
        q.addBindValue(storedText(translation));
        q.addBindValue(storedText(ipa));
        q.addBindValue(storedText(ipa));
        q.addBindValue(storedText(language.trimmed()));
        q.addBindValue(storedText(language.trimmed()));
        q.addBindValue(storedText(source.trimmed()));
        q.addBindValue(storedText(source.trimmed()));
        q.addBindValue(now);
        q.addBindValue(existing);
    } else {
        q.prepare(
            QStringLiteral("INSERT INTO saved_words ("
                           "word, word_norm, cues, dict_definition, ai_context_definition, saved_at, context_key, "
                           "translation, ipa, language, source) "
                           "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
        q.addBindValue(storedText(shown));
        q.addBindValue(storedText(norm));
        q.addBindValue(packCues(lines));
        q.addBindValue(storedText(dictDefinition));
        q.addBindValue(storedText(aiDefinition));
        q.addBindValue(now);
        q.addBindValue(key);
        q.addBindValue(storedText(translation));
        q.addBindValue(storedText(ipa));
        QString lang = language.trimmed();
        if (lang.isEmpty())
            lang = AppSettings::instance()->studyLang().trimmed();
        q.addBindValue(storedText(lang));
        q.addBindValue(storedText(source.trimmed()));
    }
    if (!q.exec()) {
        m_error = q.lastError().text();
        emit errorChanged();
        return -1;
    }
    emitWordsChanged();
    if (existing >= 0)
        return existing;
    const QVariant inserted = q.lastInsertId();
    if (inserted.isValid())
        return inserted.toLongLong();
    return findId(shown, lines);
}

qint64 WordStore::findId(const QString &word, const QStringList &cues) const
{
    if (!m_db.isOpen())
        return -1;
    const QString key = contextKey(normalize(word), cues);
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id FROM saved_words WHERE context_key = ?"));
    q.addBindValue(key);
    if (!q.exec() || !q.next())
        return -1;
    return q.value(0).toLongLong();
}

bool WordStore::updateDetails(qint64 id, const QString &dictDefinition, const QString &aiDefinition,
                              const QString &translation, const QString &ipa, const QString &source)
{
    if (!m_db.isOpen() || id < 0)
        return false;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE saved_words SET "
                             "dict_definition = CASE WHEN ? != '' THEN ? ELSE dict_definition END, "
                             "ai_context_definition = CASE WHEN ? != '' THEN ? ELSE ai_context_definition END, "
                             "translation = CASE WHEN ? != '' THEN ? ELSE translation END, "
                             "ipa = CASE WHEN ? != '' THEN ? ELSE ipa END, "
                             "source = CASE WHEN ? != '' THEN ? ELSE source END "
                             "WHERE id = ?"));
    q.addBindValue(storedText(dictDefinition));
    q.addBindValue(storedText(dictDefinition));
    q.addBindValue(storedText(aiDefinition));
    q.addBindValue(storedText(aiDefinition));
    q.addBindValue(storedText(translation));
    q.addBindValue(storedText(translation));
    q.addBindValue(storedText(ipa));
    q.addBindValue(storedText(ipa));
    q.addBindValue(storedText(source.trimmed()));
    q.addBindValue(storedText(source.trimmed()));
    q.addBindValue(id);
    if (!q.exec()) {
        m_error = q.lastError().text();
        emit errorChanged();
        return false;
    }
    emitWordsChanged();
    return true;
}

bool WordStore::recordResult(qint64 id, bool correct)
{
    if (!m_db.isOpen() && !openDatabase())
        return false;
    QSqlQuery read(m_db);
    read.prepare(QStringLiteral(
        "SELECT correct_count, wrong_count, consecutive_correct, status, context_key FROM saved_words WHERE id = ?"));
    read.addBindValue(id);
    if (!read.exec() || !read.next())
        return false;

    int correctCount = read.value(0).toInt();
    int wrongCount = read.value(1).toInt();
    int consecutive = read.value(2).toInt();
    QString status = read.value(3).toString();
    if (status.isEmpty())
        status = QStringLiteral("new");

    if (correct) {
        ++correctCount;
        ++consecutive;
        // First correct leaves `new`. Three corrects in a row, without a wrong in between, master it.
        if (status == u"new")
            status = QStringLiteral("learning");
        if (consecutive >= 3)
            status = QStringLiteral("mastered");
    } else {
        ++wrongCount;
        consecutive = 0;
        // A wrong answer breaks the consecutive run. Mastered drops back to learning.
        if (status == u"mastered")
            status = QStringLiteral("learning");
    }

    QSqlQuery write(m_db);
    write.prepare(
        QStringLiteral("UPDATE saved_words SET correct_count = ?, wrong_count = ?, consecutive_correct = ?, status = ? "
                       "WHERE id = ?"));
    write.addBindValue(correctCount);
    write.addBindValue(wrongCount);
    write.addBindValue(consecutive);
    write.addBindValue(status);
    write.addBindValue(id);
    if (!write.exec()) {
        m_error = write.lastError().text();
        emit errorChanged();
        return false;
    }
    {
        QSqlQuery log(m_db);
        log.prepare(QStringLiteral("INSERT OR IGNORE INTO match_attempts (at, word_key, correct) VALUES (?, ?, ?)"));
        log.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        log.addBindValue(read.value(4).toString());
        log.addBindValue(correct ? 1 : 0);
        log.exec();
    }
    emitWordsChanged();
    return true;
}

bool WordStore::inRange(const QString &savedAtIso, const QString &rangeKey, const QDateTime &now)
{
    if (rangeKey == u"all" || rangeKey.isEmpty())
        return true;
    QDateTime saved = QDateTime::fromString(savedAtIso, Qt::ISODateWithMs);
    if (!saved.isValid())
        saved = QDateTime::fromString(savedAtIso, Qt::ISODate);
    if (!saved.isValid())
        return false;
    saved = saved.toUTC();
    if (rangeKey == u"day")
        return saved.toLocalTime().date() == now.toLocalTime().date();
    const QString start = rangeStartIso(rangeKey, now);
    if (start.isEmpty())
        return false; // unknown range key matches nothing
    return saved >= QDateTime::fromString(start, Qt::ISODateWithMs);
}

WordStore::Row WordStore::rowFromQuery(QSqlQuery &query) const
{
    Row row;
    row.id = query.value(0).toLongLong();
    row.word = query.value(1).toString();
    row.wordNorm = query.value(2).toString();
    row.cues = five(unpackCues(query.value(3).toString()));
    row.dictDefinition = query.value(4).toString();
    row.aiContextDefinition = query.value(5).toString();
    row.savedAt = query.value(6).toString();
    row.correctCount = query.value(7).toInt();
    row.wrongCount = query.value(8).toInt();
    row.consecutiveCorrect = query.value(9).toInt();
    row.status = query.value(10).toString();
    row.translation = query.value(11).toString();
    row.ipa = query.value(12).toString();
    row.language = query.value(13).toString();
    row.source = query.value(14).toString();
    return row;
}

void WordStore::emitWordsChanged()
{
    if (m_batchDepth > 0) {
        m_batchPending = true;
        return;
    }
    emit wordsChanged();
}

void WordStore::beginBatch()
{
    ++m_batchDepth;
}

void WordStore::endBatch()
{
    if (m_batchDepth > 0)
        --m_batchDepth;
    if (m_batchDepth == 0 && m_batchPending) {
        m_batchPending = false;
        emit wordsChanged();
    }
}

// Callers must call the condition builders in placeholder order, in
// separate statements: each appends its bound values to binds.
QString WordStore::rangeCondition(const QString &rangeKey, QVariantList *binds) const
{
    if (rangeKey == u"all" || rangeKey.isEmpty())
        return QStringLiteral("1");
    const QDateTime now = QDateTime::currentDateTime();
    const QString start = rangeStartIso(rangeKey, now);
    if (start.isEmpty())
        return QStringLiteral("0"); // unknown range key matches nothing
    binds->append(start);
    if (rangeKey == u"day") {
        binds->append(now.date().addDays(1).startOfDay(now.timeZone()).toUTC().toString(Qt::ISODateWithMs));
        return QStringLiteral("saved_at >= ? AND saved_at < ?");
    }
    return QStringLiteral("saved_at >= ?");
}

QString WordStore::languageCondition(const QString &languageFilter, QVariantList *binds) const
{
    const QString filter = languageFilter.trimmed();
    if (filter.isEmpty() || filter == u"all")
        return QStringLiteral("1");
    binds->append(filter);
    return QStringLiteral("(language = '' OR lower(language) = lower(?))");
}

QString WordStore::libraryCondition(const QString &rangeKey, const QString &languageFilter, const QString &query,
                                    const QString &status, QVariantList *binds) const
{
    QStringList parts{rangeCondition(rangeKey, binds), languageCondition(languageFilter, binds)};
    if (status == u"weak")
        parts << QStringLiteral("wrong_count > 0");
    else if (!status.isEmpty() && status != u"all") {
        parts << QStringLiteral("status = ?");
        binds->append(status);
    }
    const QString needle = query.trimmed();
    if (!needle.isEmpty()) {
        QString pattern = needle;
        pattern.replace(QLatin1Char('\\'), QStringLiteral("\\\\"))
            .replace(QLatin1Char('%'), QStringLiteral("\\%"))
            .replace(QLatin1Char('_'), QStringLiteral("\\_"));
        pattern = QLatin1Char('%') + pattern + QLatin1Char('%');
        parts << QStringLiteral("(lower(word) LIKE lower(?) ESCAPE '\\' OR lower(word_norm) LIKE lower(?) "
                                "ESCAPE '\\' OR lower(dict_definition) LIKE lower(?) ESCAPE '\\' OR "
                                "lower(ai_context_definition) LIKE lower(?) ESCAPE '\\' OR "
                                "lower(cues) LIKE lower(?) ESCAPE '\\')");
        for (int i = 0; i < 5; ++i)
            binds->append(pattern);
    }
    return parts.join(QStringLiteral(" AND "));
}

QString WordStore::libraryOrder(const QString &status, const QString &sort)
{
    if (status == u"weak")
        return QStringLiteral("wrong_count DESC, CAST(correct_count AS REAL) / MAX(1, correct_count + wrong_count) "
                              "ASC, lower(word) ASC, saved_at DESC, id DESC");
    if (sort == u"word")
        return QStringLiteral("lower(word) ASC, saved_at DESC, id DESC");
    return QStringLiteral("saved_at DESC, id DESC");
}

namespace {
const QString kRowColumns = QStringLiteral(
    "id, word, word_norm, cues, dict_definition, ai_context_definition, saved_at, correct_count, wrong_count, "
    "consecutive_correct, status, translation, ipa, language, source");
void bindAll(QSqlQuery &query, const QVariantList &binds)
{
    for (const QVariant &value : binds)
        query.addBindValue(value);
}
} // namespace

QList<WordStore::Row> WordStore::rowsInRange(const QString &rangeKey, const QString &languageFilter, int limit) const
{
    QList<Row> rows;
    if (!m_db.isOpen())
        return rows;
    QVariantList binds;
    QString where = rangeCondition(rangeKey, &binds);
    where += QStringLiteral(" AND ") + languageCondition(languageFilter, &binds);
    QSqlQuery q(m_db);
    // saved_at only has millisecond resolution, so words saved in the same millisecond tie.
    // Break ties by id (insertion order) so the newest word is always first; without it SQLite
    // may return tied rows in any order.
    q.prepare(QStringLiteral("SELECT %1 FROM saved_words WHERE %2 ORDER BY saved_at DESC, id DESC%3")
                  .arg(kRowColumns, where, limit >= 0 ? QStringLiteral(" LIMIT ?") : QString()));
    bindAll(q, binds);
    if (limit >= 0)
        q.addBindValue(limit);
    if (!q.exec())
        return rows;
    while (q.next())
        rows.append(rowFromQuery(q));
    return rows;
}

WordStore::PracticeCounts WordStore::practiceCounts(const QString &rangeKey, const QString &languageFilter) const
{
    PracticeCounts counts;
    if (!m_db.isOpen())
        return counts;
    QVariantList binds;
    QString where = rangeCondition(rangeKey, &binds);
    where += QStringLiteral(" AND ") + languageCondition(languageFilter, &binds);
    QSqlQuery q(m_db);
    q.prepare(
        QStringLiteral("SELECT COUNT(*), "
                       "COALESCE(SUM(status = 'learning'), 0), COALESCE(SUM(status = 'mastered'), 0), "
                       "COALESCE(SUM(trim(ai_context_definition) != '' OR trim(dict_definition) != ''), 0), "
                       "COUNT(DISTINCT CASE WHEN trim(ai_context_definition) != '' THEN trim(ai_context_definition) "
                       "WHEN trim(dict_definition) != '' THEN trim(dict_definition) END) "
                       "FROM saved_words WHERE %1")
            .arg(where));
    bindAll(q, binds);
    if (q.exec() && q.next()) {
        counts.total = q.value(0).toInt();
        counts.countLearning = q.value(1).toInt();
        counts.countMastered = q.value(2).toInt();
        counts.countNew = counts.total - counts.countLearning - counts.countMastered;
        counts.withMeaning = q.value(3).toInt();
        counts.distinctMeanings = q.value(4).toInt();
    }
    QVariantList allBinds;
    QSqlQuery all(m_db);
    all.prepare(
        QStringLiteral("SELECT COUNT(*) FROM saved_words WHERE %1").arg(languageCondition(languageFilter, &allBinds)));
    bindAll(all, allBinds);
    if (all.exec() && all.next())
        counts.allSaved = all.value(0).toInt();
    return counts;
}

QList<WordStore::Row> WordStore::libraryRows(const QString &rangeKey, const QString &languageFilter,
                                             const QString &query, const QString &status, const QString &sort,
                                             int offset, int limit, int *total) const
{
    QList<Row> rows;
    if (total)
        *total = 0;
    if (!m_db.isOpen() || limit <= 0)
        return rows;
    QVariantList binds;
    const QString where = libraryCondition(rangeKey, languageFilter, query, status, &binds);
    if (total) {
        QSqlQuery count(m_db);
        count.prepare(QStringLiteral("SELECT COUNT(*) FROM saved_words WHERE %1").arg(where));
        bindAll(count, binds);
        if (count.exec() && count.next())
            *total = count.value(0).toInt();
    }
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT %1 FROM saved_words WHERE %2 ORDER BY %3 LIMIT ? OFFSET ?")
                  .arg(kRowColumns, where, libraryOrder(status, sort)));
    bindAll(q, binds);
    q.addBindValue(limit);
    q.addBindValue(qMax(0, offset));
    if (!q.exec())
        return rows;
    while (q.next())
        rows.append(rowFromQuery(q));
    return rows;
}

QList<qint64> WordStore::libraryIds(const QString &rangeKey, const QString &languageFilter, const QString &query,
                                    const QString &status, const QString &sort) const
{
    QList<qint64> ids;
    if (!m_db.isOpen())
        return ids;
    QVariantList binds;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id FROM saved_words WHERE %1 ORDER BY %2")
                  .arg(libraryCondition(rangeKey, languageFilter, query, status, &binds), libraryOrder(status, sort)));
    bindAll(q, binds);
    if (q.exec())
        while (q.next())
            ids.append(q.value(0).toLongLong());
    return ids;
}

QList<qint64> WordStore::allIds(const QString &languageFilter) const
{
    QList<qint64> ids;
    if (!m_db.isOpen())
        return ids;
    QVariantList binds;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id FROM saved_words WHERE %1 ORDER BY saved_at DESC, id DESC")
                  .arg(languageCondition(languageFilter, &binds)));
    bindAll(q, binds);
    if (q.exec())
        while (q.next())
            ids.append(q.value(0).toLongLong());
    return ids;
}

bool WordStore::rowById(qint64 id, Row *row) const
{
    if (!m_db.isOpen() || !row)
        return false;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT %1 FROM saved_words WHERE id = ?").arg(kRowColumns));
    q.addBindValue(id);
    if (!q.exec() || !q.next())
        return false;
    *row = rowFromQuery(q);
    return true;
}

QStringList WordStore::savedTimes(const QString &rangeKey, const QString &languageFilter) const
{
    QStringList times;
    if (!m_db.isOpen())
        return times;
    QVariantList binds;
    QString where = rangeCondition(rangeKey, &binds);
    where += QStringLiteral(" AND ") + languageCondition(languageFilter, &binds);
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT saved_at FROM saved_words WHERE %1 ORDER BY saved_at ASC, id ASC").arg(where));
    bindAll(q, binds);
    if (q.exec())
        while (q.next())
            times.append(q.value(0).toString());
    return times;
}

QList<WordStore::Row> WordStore::matchRows(const QString &languageFilter, const QString &meaningSource,
                                           const QString &rangeKey, const QList<qint64> &avoidIds, int limit) const
{
    QList<Row> rows;
    if (!m_db.isOpen() || limit <= 0)
        return rows;

    QString meaningCondition;
    if (meaningSource == u"ai")
        meaningCondition = QStringLiteral("trim(ai_context_definition) != ''");
    else if (meaningSource == u"dictionary")
        meaningCondition = QStringLiteral("trim(dict_definition) != ''");
    else
        meaningCondition = QStringLiteral("(trim(ai_context_definition) != '' OR trim(dict_definition) != '')");

    const bool filterLanguage = !languageFilter.trimmed().isEmpty() && languageFilter != u"all";
    QStringList avoidMarks;
    for (qsizetype i = 0; i < avoidIds.size(); ++i)
        avoidMarks << QStringLiteral("?");
    const QString avoidList = avoidMarks.isEmpty() ? QStringLiteral("-1") : avoidMarks.join(QLatin1Char(','));
    // The saved-time filter is strict: a round is dealt only from words saved inside the
    // selected range. "all" has no bounds; "day" is the local calendar day, so it also
    // needs an upper bound; an unknown key matches nothing.
    const QDateTime now = QDateTime::currentDateTime();
    const QString rangeStart = rangeStartIso(rangeKey, now);
    const bool bounded = !rangeStart.isEmpty();
    if (!bounded && rangeKey != u"all" && !rangeKey.isEmpty())
        return rows;
    const QString rangeEnd = rangeKey == u"day"
                                 ? now.date().addDays(1).startOfDay(now.timeZone()).toUTC().toString(Qt::ISODateWithMs)
                                 : QString();
    QString rangeCondition;
    if (bounded)
        rangeCondition = QStringLiteral(" AND saved_at >= ?");
    if (!rangeEnd.isEmpty())
        rangeCondition += QStringLiteral(" AND saved_at < ?");

    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id, word, word_norm, cues, dict_definition, ai_context_definition, saved_at, "
                             "correct_count, wrong_count, consecutive_correct, status, translation, ipa, language, "
                             "source "
                             "FROM saved_words WHERE %1 %2%4 "
                             "ORDER BY CASE WHEN id IN (%3) THEN 1 ELSE 0 END, RANDOM() LIMIT ?")
                  .arg(meaningCondition,
                       filterLanguage ? QStringLiteral("AND (language = '' OR lower(language) = lower(?))") : QString(),
                       avoidList, rangeCondition));
    if (filterLanguage)
        q.addBindValue(languageFilter.trimmed());
    if (bounded)
        q.addBindValue(rangeStart);
    if (!rangeEnd.isEmpty())
        q.addBindValue(rangeEnd);
    for (const qint64 id : avoidIds)
        q.addBindValue(id);
    // Extra candidates so duplicate words/meanings can be dropped and still fill the round.
    q.addBindValue(limit * 8);
    if (!q.exec())
        return rows;

    QSet<QString> seenWords;
    QSet<QString> seenMeanings;
    while (q.next() && rows.size() < limit) {
        const Row row = rowFromQuery(q);
        const QString wordKey = row.wordNorm.isEmpty() ? normalize(row.word) : row.wordNorm;
        const QString meaning = meaningSource == u"ai"           ? row.aiContextDefinition.trimmed()
                                : meaningSource == u"dictionary" ? row.dictDefinition.trimmed()
                                                                 : row.meaning();
        const QString meaningKey = meaning.simplified().toLower();
        if (wordKey.isEmpty() || meaningKey.isEmpty() || seenWords.contains(wordKey) ||
            seenMeanings.contains(meaningKey))
            continue;
        seenWords.insert(wordKey);
        seenMeanings.insert(meaningKey);
        rows.append(row);
    }
    return rows;
}

QStringList WordStore::savedLanguages() const
{
    QStringList out;
    if (!m_db.isOpen())
        return out;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT DISTINCT language FROM saved_words WHERE language != '' ORDER BY language")))
        return out;
    while (q.next())
        out << q.value(0).toString();
    return out;
}

QVariantMap WordStore::counts() const
{
    QVariantMap map{{QStringLiteral("total"), 0},
                    {QStringLiteral("new"), 0},
                    {QStringLiteral("learning"), 0},
                    {QStringLiteral("mastered"), 0}};
    if (!m_db.isOpen())
        return map;
    QSqlQuery q(m_db);
    q.exec(QStringLiteral("SELECT status, COUNT(*) FROM saved_words GROUP BY status"));
    int total = 0;
    while (q.next()) {
        const int n = q.value(1).toInt();
        total += n;
        map.insert(q.value(0).toString(), n);
    }
    map.insert(QStringLiteral("total"), total);
    return map;
}

int WordStore::countInRange(const QString &rangeKey) const
{
    if (!m_db.isOpen())
        return 0;
    QVariantList binds;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM saved_words WHERE %1").arg(rangeCondition(rangeKey, &binds)));
    bindAll(q, binds);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

int WordStore::deleteWords(const QList<qint64> &ids)
{
    if (!m_db.isOpen() && !openDatabase())
        return -1;
    // De-duplicate and drop placeholder ids so the returned count is exact.
    QList<qint64> unique;
    QSet<qint64> seen;
    for (const qint64 id : ids) {
        if (id >= 0 && !seen.contains(id)) {
            seen.insert(id);
            unique.append(id);
        }
    }
    if (unique.isEmpty())
        return 0;
    if (!m_db.transaction())
        return -1;
    int deleted = 0;
    // Chunk the placeholders: older SQLite builds cap bound variables at 999.
    for (qsizetype begin = 0; begin < unique.size(); begin += 500) {
        const QList<qint64> chunk = unique.mid(begin, 500);
        QStringList marks;
        for (qsizetype i = 0; i < chunk.size(); ++i)
            marks << QStringLiteral("?");
        QSqlQuery q(m_db);
        q.prepare(QStringLiteral("DELETE FROM saved_words WHERE id IN (%1)").arg(marks.join(QLatin1Char(','))));
        for (const qint64 id : chunk)
            q.addBindValue(id);
        if (!q.exec()) {
            m_error = q.lastError().text();
            m_db.rollback();
            emit errorChanged();
            return -1;
        }
        deleted += q.numRowsAffected();
    }
    if (!m_db.commit()) {
        m_db.rollback();
        return -1;
    }
    if (deleted > 0)
        emitWordsChanged();
    return deleted;
}

bool WordStore::backupTo(const QString &destPath, QString *error)
{
    if (!m_db.isOpen() && !openDatabase()) {
        if (error)
            *error = m_error;
        return false;
    }
    QFile::remove(destPath);
    QSqlQuery q(m_db);
    QString escaped = destPath;
    escaped.replace(QLatin1Char('\''), QStringLiteral("''"));
    // VACUUM INTO writes a consistent snapshot. A bound parameter is not accepted here.
    if (!q.exec(QStringLiteral("VACUUM INTO '%1'").arg(escaped))) {
        const QString text = q.lastError().text();
        m_error = text;
        if (error)
            *error = text;
        return false;
    }
    return true;
}

bool WordStore::replaceDatabase(const QString &snapshotPath, QString *error)
{
    if (!QFileInfo::exists(snapshotPath)) {
        if (error)
            *error = QCoreApplication::translate("WordStore", "That backup has no saved words.");
        return false;
    }
    const QString path = AppPaths::wordsDatabasePath();
    closeDatabase();
    QFile::remove(path + QStringLiteral("-wal"));
    QFile::remove(path + QStringLiteral("-shm"));
    QFile::remove(path);
    if (!QFile::copy(snapshotPath, path)) {
        openDatabase();
        if (error)
            *error = QStringLiteral("Couldn't replace the word database");
        return false;
    }
    if (!openDatabase()) {
        if (error)
            *error = m_error;
        return false;
    }
    emitWordsChanged();
    return true;
}

bool WordStore::mergeDatabase(const QString &otherPath, int *added, QString *error)
{
    if (added)
        *added = 0;
    if (!m_db.isOpen() && !openDatabase()) {
        if (error)
            *error = m_error;
        return false;
    }
    if (!QFileInfo::exists(otherPath)) {
        if (error)
            *error = QCoreApplication::translate("WordStore", "That backup has no saved words.");
        return false;
    }
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("ATTACH DATABASE ? AS other"));
    q.addBindValue(otherPath);
    if (!q.exec()) {
        if (error)
            *error = q.lastError().text();
        return false;
    }
    const auto detach = [&] { QSqlQuery(m_db).exec(QStringLiteral("DETACH DATABASE other")); };
    QStringList otherColumns;
    {
        QSqlQuery cols(m_db);
        cols.exec(QStringLiteral("PRAGMA other.table_info(saved_words)"));
        while (cols.next())
            otherColumns << cols.value(1).toString();
    }
    if (!otherColumns.contains(QStringLiteral("context_key"))) {
        detach();
        if (error)
            *error = QCoreApplication::translate("WordStore", "That file is not a LangPlayer words file.");
        return false;
    }
    const QString translationExpr =
        otherColumns.contains(QStringLiteral("translation")) ? QStringLiteral("o.translation") : QStringLiteral("''");
    const QString ipaExpr =
        otherColumns.contains(QStringLiteral("ipa")) ? QStringLiteral("o.ipa") : QStringLiteral("''");
    const QString languageExpr =
        otherColumns.contains(QStringLiteral("language")) ? QStringLiteral("o.language") : QStringLiteral("''");
    const QString sourceExpr =
        otherColumns.contains(QStringLiteral("source")) ? QStringLiteral("o.source") : QStringLiteral("''");
    int inserted = 0;
    m_db.transaction();
    QSqlQuery ins(m_db);
    const QString sql =
        QStringLiteral(
            "INSERT OR IGNORE INTO saved_words (word, word_norm, cues, dict_definition, ai_context_definition, "
            "saved_at, "
            "correct_count, wrong_count, consecutive_correct, status, context_key, translation, ipa, language, source) "
            "SELECT o.word, o.word_norm, o.cues, o.dict_definition, o.ai_context_definition, o.saved_at, "
            "o.correct_count, o.wrong_count, o.consecutive_correct, o.status, o.context_key, %1, %2, %3, %4 "
            "FROM other.saved_words o")
            .arg(translationExpr, ipaExpr, languageExpr, sourceExpr);
    if (!ins.exec(sql)) {
        m_db.rollback();
        const QString message = ins.lastError().text();
        detach();
        if (error)
            *error = message;
        return false;
    }
    inserted = ins.numRowsAffected();
    QSqlQuery merge(m_db);
    const QString mergeSql =
        QStringLiteral(
            "UPDATE saved_words SET "
            "correct_count = MAX(correct_count, (SELECT o.correct_count FROM other.saved_words o WHERE o.context_key = "
            "saved_words.context_key)), "
            "wrong_count = MAX(wrong_count, (SELECT o.wrong_count FROM other.saved_words o WHERE o.context_key = "
            "saved_words.context_key)), "
            "consecutive_correct = MAX(consecutive_correct, (SELECT o.consecutive_correct FROM other.saved_words o "
            "WHERE o.context_key = saved_words.context_key)), "
            "status = CASE "
            "  WHEN status = 'mastered' OR (SELECT o.status FROM other.saved_words o WHERE o.context_key = "
            "saved_words.context_key) = 'mastered' THEN 'mastered' "
            "  WHEN status = 'learning' OR (SELECT o.status FROM other.saved_words o WHERE o.context_key = "
            "saved_words.context_key) = 'learning' THEN 'learning' "
            "  ELSE status END, "
            "dict_definition = CASE WHEN dict_definition = '' THEN COALESCE((SELECT o.dict_definition FROM "
            "other.saved_words o WHERE o.context_key = saved_words.context_key), '') ELSE dict_definition END, "
            "ai_context_definition = CASE WHEN ai_context_definition = '' THEN COALESCE((SELECT "
            "o.ai_context_definition FROM other.saved_words o WHERE o.context_key = saved_words.context_key), '') ELSE "
            "ai_context_definition END, "
            "translation = CASE WHEN translation = '' THEN COALESCE((SELECT %1 FROM other.saved_words o WHERE "
            "o.context_key = saved_words.context_key), '') ELSE translation END, "
            "ipa = CASE WHEN ipa = '' THEN COALESCE((SELECT %2 FROM other.saved_words o WHERE o.context_key = "
            "saved_words.context_key), '') ELSE ipa END, "
            "language = CASE WHEN language = '' THEN COALESCE((SELECT %3 FROM other.saved_words o WHERE o.context_key "
            "= saved_words.context_key), '') ELSE language END, "
            "source = CASE WHEN source = '' THEN COALESCE((SELECT %4 FROM other.saved_words o WHERE o.context_key "
            "= saved_words.context_key), '') ELSE source END "
            "WHERE context_key IN (SELECT context_key FROM other.saved_words)")
            .arg(translationExpr, ipaExpr, languageExpr, sourceExpr);
    if (!merge.exec(mergeSql)) {
        m_db.rollback();
        const QString message = merge.lastError().text();
        detach();
        if (error)
            *error = message;
        return false;
    }
    {
        QSqlQuery has(m_db);
        bool otherHasAttempts = false;
        if (has.exec(
                QStringLiteral("SELECT 1 FROM other.sqlite_master WHERE type = 'table' AND name = 'match_attempts'")))
            otherHasAttempts = has.next();
        if (otherHasAttempts) {
            QSqlQuery copy(m_db);
            if (!copy.exec(QStringLiteral("INSERT OR IGNORE INTO match_attempts (at, word_key, correct) "
                                          "SELECT at, word_key, correct FROM other.match_attempts"))) {
                m_db.rollback();
                const QString message = copy.lastError().text();
                detach();
                if (error)
                    *error = message;
                return false;
            }
        }
    }
    {
        // Words from an older backup carry no language. Tag them with the study language now,
        // the same rule used when this database was migrated.
        QString lang = AppSettings::instance()->studyLang().trimmed();
        if (lang.isEmpty())
            lang = QStringLiteral("en");
        QSqlQuery fill(m_db);
        fill.prepare(QStringLiteral("UPDATE saved_words SET language = ? WHERE language = ''"));
        fill.addBindValue(lang);
        if (!fill.exec()) {
            m_db.rollback();
            const QString message = fill.lastError().text();
            detach();
            if (error)
                *error = message;
            return false;
        }
    }
    m_db.commit();
    detach();
    if (added)
        *added = inserted;
    emitWordsChanged();
    return true;
}

QVariantList WordStore::attemptHistory() const
{
    QVariantList out;
    if (!m_db.isOpen())
        return out;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT at, correct FROM match_attempts ORDER BY at ASC, id ASC")))
        return out;
    while (q.next())
        out << QVariantMap{{QStringLiteral("at"), q.value(0).toString()},
                           {QStringLiteral("correct"), q.value(1).toInt() != 0}};
    return out;
}
