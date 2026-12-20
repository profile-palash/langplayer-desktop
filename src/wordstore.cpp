#include "wordstore.h"

#include "apppaths.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QSqlError>
#include <QSqlQuery>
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
    else if (rangeKey == u"quarter")
        start = now.addMonths(-3);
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
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QString conn = QStringLiteral("langplayer-words-%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
    m_db.setDatabaseName(path);
    if (!m_db.open()) {
        m_error = m_db.lastError().text();
        emit errorChanged();
        return false;
    }
    QSqlQuery pragma(m_db);
    pragma.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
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
    };
    for (const auto &column : columns) {
        if (!ensureColumn(QString::fromLatin1(column.name), QString::fromLatin1(column.ddl))) {
            m_error = QStringLiteral("Couldn't migrate column %1").arg(QString::fromLatin1(column.name));
            return false;
        }
    }
    if (!foldCueColumns())
        return false;
    if (!q.exec(QStringLiteral("CREATE UNIQUE INDEX IF NOT EXISTS saved_words_context_key "
                               "ON saved_words(context_key)"))) {
        m_error = q.lastError().text();
        return false;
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
                       const QString &aiDefinition)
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
                                 "saved_at = ? WHERE id = ?"));
        q.addBindValue(storedText(shown));
        q.addBindValue(storedText(dictDefinition));
        q.addBindValue(storedText(dictDefinition));
        q.addBindValue(storedText(aiDefinition));
        q.addBindValue(storedText(aiDefinition));
        q.addBindValue(now);
        q.addBindValue(existing);
    } else {
        q.prepare(
            QStringLiteral("INSERT INTO saved_words ("
                           "word, word_norm, cues, dict_definition, ai_context_definition, saved_at, context_key) "
                           "VALUES (?, ?, ?, ?, ?, ?, ?)"));
        q.addBindValue(storedText(shown));
        q.addBindValue(storedText(norm));
        q.addBindValue(packCues(lines));
        q.addBindValue(storedText(dictDefinition));
        q.addBindValue(storedText(aiDefinition));
        q.addBindValue(now);
        q.addBindValue(key);
    }
    if (!q.exec()) {
        m_error = q.lastError().text();
        emit errorChanged();
        return -1;
    }
    emit wordsChanged();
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

bool WordStore::updateDetails(qint64 id, const QString &dictDefinition, const QString &aiDefinition)
{
    if (!m_db.isOpen() || id < 0)
        return false;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE saved_words SET "
                             "dict_definition = CASE WHEN ? != '' THEN ? ELSE dict_definition END, "
                             "ai_context_definition = CASE WHEN ? != '' THEN ? ELSE ai_context_definition END "
                             "WHERE id = ?"));
    q.addBindValue(storedText(dictDefinition));
    q.addBindValue(storedText(dictDefinition));
    q.addBindValue(storedText(aiDefinition));
    q.addBindValue(storedText(aiDefinition));
    q.addBindValue(id);
    if (!q.exec()) {
        m_error = q.lastError().text();
        emit errorChanged();
        return false;
    }
    emit wordsChanged();
    return true;
}

bool WordStore::recordResult(qint64 id, bool correct)
{
    if (!m_db.isOpen() && !openDatabase())
        return false;
    QSqlQuery read(m_db);
    read.prepare(
        QStringLiteral("SELECT correct_count, wrong_count, consecutive_correct, status FROM saved_words WHERE id = ?"));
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
    emit wordsChanged();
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
        return true;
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
    return row;
}

QList<WordStore::Row> WordStore::rowsInRange(const QString &rangeKey) const
{
    QList<Row> rows;
    if (!m_db.isOpen())
        return rows;
    QSqlQuery q(m_db);
    q.exec(QStringLiteral(
        "SELECT id, word, word_norm, cues, dict_definition, ai_context_definition, saved_at, "
        "correct_count, wrong_count, consecutive_correct, status FROM saved_words ORDER BY saved_at DESC"));
    const QDateTime now = QDateTime::currentDateTime();
    while (q.next()) {
        Row row = rowFromQuery(q);
        if (inRange(row.savedAt, rangeKey, now))
            rows.append(row);
    }
    return rows;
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
    return int(rowsInRange(rangeKey).size());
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
            *error = QStringLiteral("Backup database is missing");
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
    emit wordsChanged();
    return true;
}
