#pragma once

#include <QDateTime>
#include <QObject>
#include <QSqlDatabase>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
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

public:
    struct Row {
        qint64 id = -1;
        QString word;
        QString wordNorm;
        QStringList cues; // exactly 5
        QString dictDefinition;
        QString aiContextDefinition;
        QString savedAt;
        int correctCount = 0;
        int wrongCount = 0;
        int consecutiveCorrect = 0;
        QString status; // new | learning | mastered
        QString meaning() const;
    };

    explicit WordStore(QObject *parent = nullptr);

    static WordStore *instance();
    static WordStore *create(QQmlEngine *, QJSEngine *);

    bool isOpen() const { return m_db.isOpen(); }
    QString errorString() const { return m_error; }

    void closeDatabase();
    bool openDatabase();

    // Insert or update. Returns the row id, or -1 on failure.
    qint64 save(const QString &word, const QStringList &cues, const QString &dictDefinition,
                const QString &aiDefinition);
    qint64 findId(const QString &word, const QStringList &cues) const;
    bool updateDetails(qint64 id, const QString &dictDefinition, const QString &aiDefinition);

    // Status transitions, persisted:
    //   new      --first correct--> learning
    //   new      --wrong----------> new        (wrong_count++, consecutive stays 0)
    //   learning --correct--------> learning    until consecutive_correct reaches 3
    //   learning --3rd consecutive correct--> mastered
    //   learning --wrong----------> learning    (consecutive_correct reset to 0)
    //   mastered --correct--------> mastered    (counts keep increasing)
    //   mastered --wrong----------> learning    (the run is broken; 3 corrects are required again)
    bool recordResult(qint64 id, bool correct);

    QList<Row> rowsInRange(const QString &rangeKey) const; // day, week, month, quarter, all
    QVariantMap counts() const;
    int countInRange(const QString &rangeKey) const;

    // Consistent snapshot via SQLite VACUUM INTO so a live writer cannot tear the file.
    bool backupTo(const QString &destPath, QString *error);
    bool replaceDatabase(const QString &snapshotPath, QString *error);

    static QString normalize(const QString &word);
    static QString contextKey(const QString &wordNorm, const QStringList &cues);
    static bool inRange(const QString &savedAtIso, const QString &rangeKey, const QDateTime &now);

signals:
    void wordsChanged();
    void errorChanged();

private:
    bool ensureSchema();
    bool ensureColumn(const QString &name, const QString &ddl);
    bool hasColumn(const QString &name) const;
    bool foldCueColumns();
    Row rowFromQuery(class QSqlQuery &query) const;
    static QStringList five(const QStringList &cues);

    QSqlDatabase m_db;
    QString m_error;
};
