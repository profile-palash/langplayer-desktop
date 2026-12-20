#include "apppaths.h"
#include "archive.h"
#include "backup.h"
#include "contextprompt.h"
#include "learning.h"
#include "translation.h"
#include "wordstore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

class TestWords : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("LangPlayer"));
        QCoreApplication::setApplicationName(QStringLiteral("LangPlayerTestWords"));
    }

    void init()
    {
        WordStore::instance()->closeDatabase();
        QFile::remove(AppPaths::wordsDatabasePath());
        QVERIFY(WordStore::instance()->openDatabase());
    }

    void saveUpdatesSameContext()
    {
        const QStringList cues{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("the word is here"),
                               QStringLiteral("d"), QStringLiteral("e")};
        const qint64 first = WordStore::instance()->save(QStringLiteral("Word"), cues, QStringLiteral("first"), {});
        QVERIFY(first >= 0);
        const qint64 second =
            WordStore::instance()->save(QStringLiteral("word"), cues, QStringLiteral("second"), QStringLiteral("ai"));
        QCOMPARE(second, first);
        QCOMPARE(WordStore::instance()->countInRange(QStringLiteral("all")), 1);
        const auto rows = WordStore::instance()->rowsInRange(QStringLiteral("all"));
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().dictDefinition, QStringLiteral("second"));
        QCOMPARE(rows.first().aiContextDefinition, QStringLiteral("ai"));
        QCOMPARE(rows.first().correctCount, 0);
        QCOMPARE(rows.first().cues, cues);
    }

    void differentCueIsAnotherRow()
    {
        const QStringList one{QString(), QString(), QStringLiteral("one"), QString(), QString()};
        const QStringList two{QString(), QString(), QStringLiteral("two"), QString(), QString()};
        QVERIFY(WordStore::instance()->save(QStringLiteral("why"), one, QStringLiteral("reason"), {}) >= 0);
        QVERIFY(WordStore::instance()->save(QStringLiteral("why"), two, QStringLiteral("other"), {}) >= 0);
        QCOMPARE(WordStore::instance()->countInRange(QStringLiteral("all")), 2);
    }

    void legacyCueColumnsFoldIntoOneField()
    {
        WordStore::instance()->closeDatabase();
        const QString path = AppPaths::wordsDatabasePath();
        QFile::remove(path);
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("legacy-cues"));
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec(QStringLiteral("CREATE TABLE saved_words ("
                                          "id INTEGER PRIMARY KEY,"
                                          "word TEXT NOT NULL,"
                                          "word_norm TEXT NOT NULL,"
                                          "cue_before_2 TEXT NOT NULL DEFAULT '',"
                                          "cue_before_1 TEXT NOT NULL DEFAULT '',"
                                          "cue_active TEXT NOT NULL DEFAULT '',"
                                          "cue_after_1 TEXT NOT NULL DEFAULT '',"
                                          "cue_after_2 TEXT NOT NULL DEFAULT '',"
                                          "dict_definition TEXT NOT NULL DEFAULT '',"
                                          "ai_context_definition TEXT NOT NULL DEFAULT '',"
                                          "saved_at TEXT NOT NULL,"
                                          "correct_count INTEGER NOT NULL DEFAULT 0,"
                                          "wrong_count INTEGER NOT NULL DEFAULT 0,"
                                          "consecutive_correct INTEGER NOT NULL DEFAULT 0,"
                                          "status TEXT NOT NULL DEFAULT 'new',"
                                          "context_key TEXT NOT NULL DEFAULT '')")));
            QVERIFY(q.prepare(QStringLiteral(
                "INSERT INTO saved_words (word, word_norm, cue_before_2, cue_before_1, cue_active, cue_after_1, "
                "cue_after_2, dict_definition, saved_at, context_key) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)")));
            const QStringList cues{QStringLiteral("before two"), QStringLiteral("before \"one\""),
                                   QStringLiteral("active\nline"), QStringLiteral("after one"), QString()};
            q.addBindValue(QStringLiteral("how"));
            q.addBindValue(QStringLiteral("how"));
            for (const QString &line : cues)
                q.addBindValue(line.isNull() ? QStringLiteral("") : line);
            q.addBindValue(QStringLiteral("manner"));
            q.addBindValue(QStringLiteral("2026-12-19T00:00:00.000Z"));
            q.addBindValue(WordStore::contextKey(QStringLiteral("how"), cues));
            QVERIFY(q.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("legacy-cues"));

        QVERIFY(WordStore::instance()->openDatabase());
        const auto rows = WordStore::instance()->rowsInRange(QStringLiteral("all"));
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().cues.at(0), QStringLiteral("before two"));
        QCOMPARE(rows.first().cues.at(1), QStringLiteral("before \"one\""));
        QCOMPARE(rows.first().cues.at(2), QStringLiteral("active\nline"));
        QCOMPARE(rows.first().cues.at(4), QString());
        QCOMPARE(rows.first().dictDefinition, QStringLiteral("manner"));

        QSqlDatabase check = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("legacy-check"));
        check.setDatabaseName(path);
        QVERIFY(check.open());
        QStringList columns;
        {
            QSqlQuery info(check);
            QVERIFY(info.exec(QStringLiteral("PRAGMA table_info(saved_words)")));
            while (info.next())
                columns << info.value(1).toString();
        }
        check.close();
        QSqlDatabase::removeDatabase(QStringLiteral("legacy-check"));
        QVERIFY(columns.contains(QStringLiteral("cues")));
        QVERIFY(!columns.contains(QStringLiteral("cue_active")));
        QVERIFY(!columns.contains(QStringLiteral("cue_before_2")));
    }

    void statusTransitions()
    {
        const QStringList cues{QStringLiteral("1"), QStringLiteral("2"), QStringLiteral("3"), QStringLiteral("4"),
                               QStringLiteral("5")};
        const qint64 id = WordStore::instance()->save(QStringLiteral("why"), cues, QStringLiteral("reason"), {});
        QVERIFY(id >= 0);
        QVERIFY(WordStore::instance()->recordResult(id, false));
        QCOMPARE(WordStore::instance()->rowsInRange(QStringLiteral("all")).first().status, QStringLiteral("new"));
        QVERIFY(WordStore::instance()->recordResult(id, true));
        QCOMPARE(WordStore::instance()->rowsInRange(QStringLiteral("all")).first().status, QStringLiteral("learning"));
        QVERIFY(WordStore::instance()->recordResult(id, true));
        QCOMPARE(WordStore::instance()->rowsInRange(QStringLiteral("all")).first().status, QStringLiteral("learning"));
        QVERIFY(WordStore::instance()->recordResult(id, true));
        auto row = WordStore::instance()->rowsInRange(QStringLiteral("all")).first();
        QCOMPARE(row.status, QStringLiteral("mastered"));
        QCOMPARE(row.consecutiveCorrect, 3);
        QCOMPARE(row.correctCount, 3);
        QCOMPARE(row.wrongCount, 1);
        QVERIFY(WordStore::instance()->recordResult(id, false));
        row = WordStore::instance()->rowsInRange(QStringLiteral("all")).first();
        QCOMPARE(row.status, QStringLiteral("learning"));
        QCOMPARE(row.consecutiveCorrect, 0);
    }

    void contextWindowPadsEdges()
    {
        const QStringList cues{QStringLiteral("only")};
        const QStringList window = ContextPrompt::contextWindow(cues, 0);
        QCOMPARE(window.size(), 5);
        QCOMPARE(window.at(0), QString());
        QCOMPARE(window.at(1), QString());
        QCOMPARE(window.at(2), QStringLiteral("only"));
        QCOMPARE(window.at(3), QString());
        QCOMPARE(window.at(4), QString());
        QVERIFY(ContextPrompt::defaultTemplate().contains(QStringLiteral("{word}")));
        QVERIFY(ContextPrompt::defaultTemplate().contains(QStringLiteral("{cues}")));
        const QString rendered =
            ContextPrompt::render(QStringLiteral("{word}\n{cues}\n{line3}"), QStringLiteral("only"), window);
        QVERIFY(!rendered.contains(QStringLiteral("{word}")));
        QVERIFY(!rendered.contains(QStringLiteral("{cues}")));
        QVERIFY(rendered.contains(QStringLiteral("3. only")));
        QVERIFY(rendered.endsWith(QStringLiteral("only")));
        const QString fromDefault =
            ContextPrompt::render(ContextPrompt::defaultTemplate(), QStringLiteral("only"), window);
        QVERIFY(fromDefault.contains(QStringLiteral("3. only")));
        QVERIFY(!fromDefault.contains(QStringLiteral("{cues}")));
        const QString legacy =
            ContextPrompt::render(QStringLiteral("explain {word} in line 3"), QStringLiteral("only"), window);
        QVERIFY(legacy.contains(QStringLiteral("explain only in line 3")));
        QVERIFY(legacy.contains(QStringLiteral("3. only")));
    }

    void myMemoryEmailParameter()
    {
        const QUrl anon = TranslationService::myMemoryRequestUrl(QStringLiteral("hello there"), QStringLiteral("en"),
                                                                 QStringLiteral("bn"), {});
        const QUrlQuery anonQuery(anon);
        QCOMPARE(anon.path(), QStringLiteral("/get"));
        QVERIFY(!anonQuery.hasQueryItem(QStringLiteral("de")));
        QCOMPARE(anonQuery.queryItemValue(QStringLiteral("q"), QUrl::FullyDecoded), QStringLiteral("hello there"));
        QCOMPARE(anonQuery.queryItemValue(QStringLiteral("langpair"), QUrl::FullyDecoded), QStringLiteral("en|bn"));

        const QUrl signedIn = TranslationService::myMemoryRequestUrl(
            QStringLiteral("a&b"), QStringLiteral("en"), QStringLiteral("bn"), QStringLiteral("user+test@example.com"));
        const QUrlQuery signedQuery(signedIn);
        QCOMPARE(signedQuery.queryItemValue(QStringLiteral("de"), QUrl::FullyDecoded),
                 QStringLiteral("user+test@example.com"));
        QVERIFY(signedIn.toString().contains(QStringLiteral("de=")));
    }

    void backupScheduleDue()
    {
        const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-19T12:00:00Z"), Qt::ISODate);
        QVERIFY(!BackupSchedule::isDue({}, QStringLiteral("off"), now));
        QVERIFY(BackupSchedule::isDue({}, QStringLiteral("daily"), now));
        const QString recent = now.addSecs(-3600).toString(Qt::ISODateWithMs);
        QVERIFY(!BackupSchedule::isDue(recent, QStringLiteral("daily"), now));
        QVERIFY(BackupSchedule::isDue(recent, QStringLiteral("hour"), now));
        const QDateTime next = BackupSchedule::nextRunUtc(recent, QStringLiteral("hour"), now);
        QCOMPARE(next, now);
    }

    void archiveRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("sample.tar"));
        const QByteArray blob("sqlite\0bytes", 12);
        QString error;
        QVERIFY(Archive::writeTar(
            path,
            {{QStringLiteral("words.sqlite"), blob}, {QStringLiteral("context-prompt.txt"), QByteArray("prompt")}},
            &error));
        const auto files = Archive::readTarFile(path, &error);
        QCOMPARE(files.size(), 2);
        QCOMPARE(files.at(0).first, QStringLiteral("words.sqlite"));
        QCOMPARE(files.at(0).second, blob);
        QCOMPARE(files.at(1).second, QByteArray("prompt"));
    }

    void learningMatchAndRecall()
    {
        WordStore *store = WordStore::instance();
        for (int i = 0; i < 4; ++i) {
            const QString word = QStringLiteral("w%1").arg(i);
            const QStringList cues{QString::number(i), QStringLiteral("near"), word, QStringLiteral("after"),
                                   QStringLiteral("end")};
            const QString dict = i < 2 ? QStringLiteral("dict %1").arg(i) : QString();
            const QString ai = i >= 2 ? QStringLiteral("ai %1\nmore").arg(i) : QString();
            QVERIFY(store->save(word, cues, dict, ai) >= 0);
        }

        LearningGame game;
        game.setMeaningSource(QStringLiteral("dictionary"));
        QVERIFY(!game.matchReady());
        game.startRound();
        QVERIFY(!game.roundActive());
        QVERIFY(game.words().isEmpty());

        game.setMeaningSource(QStringLiteral("ai"));
        QVERIFY(!game.matchReady());

        game.setMeaningSource(QStringLiteral("mixed"));
        QVERIFY(game.matchReady());
        QVERIFY(game.recallReady());
        game.startRound();
        QVERIFY(game.roundActive());
        QCOMPARE(game.roundNumber(), 1);
        QCOMPARE(game.words().size(), 4);
        QCOMPARE(game.meanings().size(), 4);

        int dictSources = 0;
        int aiSources = 0;
        for (const QVariant &value : game.meanings()) {
            const QString source = value.toMap().value(QStringLiteral("source")).toString();
            if (source == QLatin1String("dictionary"))
                ++dictSources;
            else if (source == QLatin1String("ai"))
                ++aiSources;
            QVERIFY(!value.toMap().value(QStringLiteral("text")).toString().isEmpty());
        }
        QCOMPARE(dictSources, 2);
        QCOMPARE(aiSources, 2);

        const QVariantList library = game.library();
        QCOMPARE(library.size(), 4);
        const QVariantMap first = library.first().toMap();
        QCOMPARE(first.value(QStringLiteral("cues")).toStringList().size(), 5);
        QCOMPARE(first.value(QStringLiteral("activeCue")).toString(), first.value(QStringLiteral("word")).toString());
        QVERIFY(first.value(QStringLiteral("savedLabel")).toString().contains(QStringLiteral(",")));
        QVERIFY(first.value(QStringLiteral("savedLabel")).toString().contains(QStringLiteral(":")));
        QCOMPARE(first.value(QStringLiteral("snippet")).toString(), QStringLiteral("ai 3"));

        const qint64 id = game.words().first().toMap().value(QStringLiteral("id")).toLongLong();
        game.dropWord(id, id);
        QCOMPARE(game.score(), 10);
        QCOMPARE(game.streak(), 1);
        QCOMPARE(game.pairedCount(), 1);
        QCOMPARE(game.attempts(), 1);

        qint64 otherWord = -1;
        qint64 otherMeaning = -1;
        for (const QVariant &value : game.words()) {
            const QVariantMap map = value.toMap();
            if (!map.value(QStringLiteral("locked")).toBool()) {
                otherWord = map.value(QStringLiteral("id")).toLongLong();
                break;
            }
        }
        for (const QVariant &value : game.meanings()) {
            const QVariantMap map = value.toMap();
            const qint64 meaningId = map.value(QStringLiteral("id")).toLongLong();
            if (!map.value(QStringLiteral("locked")).toBool() && meaningId != otherWord) {
                otherMeaning = meaningId;
                break;
            }
        }
        QVERIFY(otherWord >= 0);
        QVERIFY(otherMeaning >= 0);
        game.dropWord(otherWord, otherMeaning);
        QCOMPARE(game.streak(), 0);
        QCOMPARE(game.pairedCount(), 1);
        QCOMPARE(game.attempts(), 2);
        int wrong = -1;
        for (const WordStore::Row &row : store->rowsInRange(QStringLiteral("all"))) {
            if (row.id == otherWord)
                wrong = row.wrongCount;
        }
        QCOMPARE(wrong, 1);

        game.startRecall();
        QVERIFY(game.recallActive());
        QCOMPARE(game.recallCount(), 4);
        QCOMPARE(game.recallChoices().size(), 3);
        QCOMPARE(game.recallCard().value(QStringLiteral("cues")).toStringList().size(), 5);
        int correctIndex = -1;
        int correctFlags = 0;
        for (int i = 0; i < game.recallChoices().size(); ++i) {
            if (game.recallChoices().at(i).toMap().value(QStringLiteral("correct")).toBool()) {
                ++correctFlags;
                correctIndex = i;
            }
        }
        QCOMPARE(correctFlags, 1);
        game.pickRecall(correctIndex);
        game.confirmRecall();
        QVERIFY(game.recallRevealed());
        QCOMPARE(game.score(), 10);
        QTRY_VERIFY(game.recallIndex() == 1);
        QCOMPARE(game.recallPick(), -1);
    }

    void vacuumBackupReplaces()
    {
        const QStringList cues{QString(), QString(), QStringLiteral("line"), QString(), QString()};
        QVERIFY(WordStore::instance()->save(QStringLiteral("alpha"), cues, QStringLiteral("def"), {}) >= 0);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString snap = dir.filePath(QStringLiteral("snap.sqlite"));
        QString error;
        QVERIFY2(WordStore::instance()->backupTo(snap, &error), qPrintable(error));
        QVERIFY(WordStore::instance()->save(QStringLiteral("beta"), cues, QStringLiteral("other"), {}) >= 0);
        QCOMPARE(WordStore::instance()->countInRange(QStringLiteral("all")), 2);
        QVERIFY2(WordStore::instance()->replaceDatabase(snap, &error), qPrintable(error));
        QCOMPARE(WordStore::instance()->countInRange(QStringLiteral("all")), 1);
        QCOMPARE(WordStore::instance()->rowsInRange(QStringLiteral("all")).first().word, QStringLiteral("alpha"));
    }
};

QTEST_GUILESS_MAIN(TestWords)
#include "tst_words.moc"
