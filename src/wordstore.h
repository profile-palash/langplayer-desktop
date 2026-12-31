#pragma once

#include <QDateTime>
#include <QObject>
#include <QSqlDatabase>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

class QJSEngine;
class QQmlEngine;

// Saved subtitle words. One SQLite file in the XDG data directory, shared by the dictionary
// Save button, the learning game and Drive backups.
//
// The five surrounding subtitles are one text field, `cues`: a JSON array of five strings
// (two before, the clicked line, two after). Blank slots stay empty strings so line 3 remains
// the clicked cue.
//
// Uniqueness key: SHA-256 of the normalized (trimmed, lowercased) word and those five lines,
// joined with ASCII unit separators (0x1F). A second Save for the same word in the same
// dialogue updates that row and does not insert another.
// `consecutive_correct` is stored so a three-in-a-row mastery run can be counted. `wrong_count`
// alone cannot.
class WordStore : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QString errorString READ errorString NOTIFY errorChanged)

public:
    struct Row {
        qint64 id = -1;
        QString word;
        QString wordNorm;
        QStringList cues; // exactly 5
        QString dictDefinition;
        QString aiContextDefinition;
        QString translation;
        QString ipa;
        QString language; // study language code (Settings.studyLang) when the word was saved
        QString source;   // dictionary source shown when saved (offline pack name or online)
        QString savedAt;
        int correctCount = 0;
        int wrongCount = 0;
        int consecutiveCorrect = 0;
        QString status; // new | learning | mastered
        QString meaning() const;
    };

    // No default parent: QML must use create() below, so QML and C++ share one instance.
    explicit WordStore(QObject *parent);

    static WordStore *instance();
    static WordStore *create(QQmlEngine *, QJSEngine *);

    bool isOpen() const { return m_db.isOpen(); }
    QString errorString() const { return m_error; }

    void closeDatabase();
    bool openDatabase();

    // Insert or update. Returns the row id, or -1 on failure.
    // language is the study language code of the word; empty leaves a stored language alone.
    qint64 save(const QString &word, const QStringList &cues, const QString &dictDefinition,
                const QString &aiDefinition, const QString &translation = {}, const QString &ipa = {},
                const QString &language = {}, const QString &source = {});
    // Study language codes that at least one saved word has, sorted.
    QStringList savedLanguages() const;
    qint64 findId(const QString &word, const QStringList &cues) const;
    bool updateDetails(qint64 id, const QString &dictDefinition, const QString &aiDefinition,
                       const QString &translation = {}, const QString &ipa = {}, const QString &source = {});
    // Adds every word from another LangPlayer word database that is not saved here yet, and
    // keeps both copies of a word saved in the same dialogue. Never deletes local words.
    bool mergeDatabase(const QString &otherPath, int *added, QString *error);

    // Status transitions, persisted:
    //   new      --first correct--> learning
    //   new      --wrong----------> new        (wrong_count++, consecutive stays 0)
    //   learning --correct--------> learning    until consecutive_correct reaches 3
    //   learning --3rd consecutive correct--> mastered
    //   learning --wrong----------> learning    (consecutive_correct reset to 0)
    //   mastered --correct--------> mastered    (counts keep increasing)
    //   mastered --wrong----------> learning    (the run is broken; 3 corrects are required again)
    bool recordResult(qint64 id, bool correct);
    // Every recorded match answer: {at (UTC ISO), correct}.
    QVariantList attemptHistory() const;

    // Saved words in a range (day, week, month, all), newest first.
    // Range and language filter run in SQL (#177); languageFilter "all"
    // or empty means every language, and words saved before the language
    // column existed (empty language) always match, as before.
    QList<Row> rowsInRange(const QString &rangeKey, const QString &languageFilter = {}, int limit = -1) const;
    // Practice counts in SQL aggregates, no rows loaded (#177).
    struct PracticeCounts {
        int total = 0;
        int countNew = 0;
        int countLearning = 0;
        int countMastered = 0;
        int allSaved = 0;    // selected language, any saved time
        int withMeaning = 0; // mixed meaning source, in range
        int distinctMeanings = 0;
    };
    PracticeCounts practiceCounts(const QString &rangeKey, const QString &languageFilter) const;
    // One page of the Word List, filtered/sorted in SQL (#177). status:
    // all, new, learning, mastered, weak. sort: saved, word (weak sorts
    // weakest first). query searches word, definitions and cues.
    QList<Row> libraryRows(const QString &rangeKey, const QString &languageFilter, const QString &query,
                           const QString &status, const QString &sort, int offset, int limit,
                           int *total = nullptr) const;
    QList<qint64> libraryIds(const QString &rangeKey, const QString &languageFilter, const QString &query,
                             const QString &status, const QString &sort) const;
    QList<qint64> allIds(const QString &languageFilter) const;
    bool rowById(qint64 id, Row *row) const;
    QStringList savedTimes(const QString &rangeKey, const QString &languageFilter) const;
    // Coalesce wordsChanged during a batch of answers (#177): listeners
    // reload once at endBatch instead of once per answer.
    void beginBatch();
    void endBatch();
    // Match-game words picked by one SQL query from the saved words: words with a meaning for
    // the selected source, in the selected language, strictly inside the selected saved range
    // (never widened to older words), preferring words not in the previous round. Duplicate
    // words and duplicate meanings are dropped so every tile has one clear slot.
    QList<Row> matchRows(const QString &languageFilter, const QString &meaningSource, const QString &rangeKey,
                         const QList<qint64> &avoidIds, int limit = 4) const;
    QVariantMap counts() const;
    int countInRange(const QString &rangeKey) const;
    // Deletes the given saved words in one transaction. Returns how many rows were
    // deleted, or -1 when nothing was deleted because the delete failed.
    int deleteWords(const QList<qint64> &ids);

    // Consistent snapshot via SQLite VACUUM INTO so a live writer cannot tear the file.
    bool backupTo(const QString &destPath, QString *error);
    bool replaceDatabase(const QString &snapshotPath, QString *error);

    // Free core path (#200): save and load saved words without a backup add-on.
    // These stay available after Pro ends. Load merges; words already on this
    // computer stay. A LangPlayer backup .tar is accepted so an earlier Local
    // backup export can still bring the words back.
    bool saveWordsToFile(const QString &path, QString *error);
    bool loadWordsFromFile(const QString &path, int *added, QString *error);
    Q_INVOKABLE bool saveWordsToFile(const QUrl &file);
    Q_INVOKABLE int loadWordsFromFile(const QUrl &file);

    static QString normalize(const QString &word);
    static QString contextKey(const QString &wordNorm, const QStringList &cues);
    static bool inRange(const QString &savedAtIso, const QString &rangeKey, const QDateTime &now);

signals:
    void wordsChanged();
    void errorChanged();

private:
    void emitWordsChanged();
    // WHERE fragments (with bound values appended) shared by the queries
    // above. Unknown range keys match nothing, as inRange() always did.
    QString rangeCondition(const QString &rangeKey, QVariantList *binds) const;
    QString languageCondition(const QString &languageFilter, QVariantList *binds) const;
    QString libraryCondition(const QString &rangeKey, const QString &languageFilter, const QString &query,
                             const QString &status, QVariantList *binds) const;
    static QString libraryOrder(const QString &status, const QString &sort);
    int m_batchDepth = 0;
    bool m_batchPending = false;
    bool ensureSchema();
    bool ensureColumn(const QString &name, const QString &ddl);
    bool hasColumn(const QString &name) const;
    bool foldCueColumns();
    Row rowFromQuery(class QSqlQuery &query) const;
    static QStringList five(const QStringList &cues);

    QSqlDatabase m_db;
    QString m_error;
};
