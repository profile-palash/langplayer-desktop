#include "apppaths.h"
#include "appsettings.h"
#include "archive.h"
#include "backup.h"
#include "contextprompt.h"
#include "googleauth.h"
#include "learning.h"
#include "translation.h"
#include "wordstore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QSignalSpy>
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
        QCoreApplication::setApplicationName(
            QStringLiteral("LangPlayerTestWords-%1").arg(QString::fromLatin1(QTest::currentTestFunction())));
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

        QStringList columns;
        {
            QSqlDatabase check = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("legacy-check"));
            check.setDatabaseName(path);
            QVERIFY(check.open());
            QSqlQuery info(check);
            QVERIFY(info.exec(QStringLiteral("PRAGMA table_info(saved_words)")));
            while (info.next())
                columns << info.value(1).toString();
            check.close();
        }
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

    void googleApiErrorParsing()
    {
        // Drive API error shape.
        const QByteArray drive =
            R"({"error":{"code":401,"message":"Invalid Credentials","errors":[{"reason":"authError"}]}})";
        QCOMPARE(GoogleApi::errorMessage(401, drive, QStringLiteral("fallback")),
                 QStringLiteral("Google request failed (HTTP 401, authError): Invalid Credentials"));
        QVERIFY(!GoogleApi::isInvalidGrant(drive));

        // OAuth token endpoint error shape.
        const QByteArray oauth =
            R"({"error":"invalid_grant","error_description":"Token has been expired or revoked."})";
        QCOMPARE(GoogleApi::errorMessage(400, oauth, QStringLiteral("fallback")),
                 QStringLiteral("Google request failed (HTTP 400, invalid_grant): Token has been expired or revoked."));
        QVERIFY(GoogleApi::isInvalidGrant(oauth));

        // Non-JSON / empty bodies fall back to the network error text.
        QCOMPARE(GoogleApi::errorMessage(0, {}, QStringLiteral("Connection timed out")),
                 QStringLiteral("Connection timed out"));
        QCOMPARE(GoogleApi::errorMessage(503, QByteArrayLiteral("<html>down</html>"), QStringLiteral("Unavailable")),
                 QStringLiteral("Google request failed (HTTP 503): Unavailable"));
    }

    void googleAuthUnconfiguredBuild()
    {
        // Test builds have no compiled-in Google client secret, like a self-compiled
        // build: sign-in must explain itself instead of failing at Google.
        GoogleAuth auth;
        if (auth.configured())
            QSKIP("build has a Google client secret compiled in");
        QSignalSpy finished(&auth, &GoogleAuth::signInFinished);
        auth.signIn();
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.first().first().toBool(), false);
        QVERIFY(auth.error().contains(QStringLiteral("not available in this build")));
        QVERIFY(!auth.busy());
    }

    void googleClientJsonParsing()
    {
        QString id;
        QString secret;
        QString error;
        const QByteArray good = QByteArrayLiteral(
            "{\"installed\":{\"client_id\":\"123-abc.apps.googleusercontent.com\","
            "\"client_secret\":\"s3cr3t\",\"auth_uri\":\"https://accounts.google.com/o/oauth2/auth\"}}");
        QVERIFY(GoogleApi::parseClientJson(good, &id, &secret, &error));
        QCOMPARE(id, QStringLiteral("123-abc.apps.googleusercontent.com"));
        QCOMPARE(secret, QStringLiteral("s3cr3t"));
        QVERIFY(error.isEmpty());

        QVERIFY(!GoogleApi::parseClientJson(QByteArrayLiteral("not json"), &id, &secret, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!GoogleApi::parseClientJson(
            QByteArrayLiteral("{\"web\":{\"client_id\":\"1.apps.googleusercontent.com\",\"client_secret\":\"x\"}}"),
            &id, &secret, &error));
        QVERIFY(error.contains(QStringLiteral("Desktop app")));
        QVERIFY(!GoogleApi::parseClientJson(QByteArrayLiteral("{\"installed\":{\"client_id\":\"nope\"}}"), &id, &secret,
                                            &error));
    }

    void googleOwnClientPrecedence()
    {
        GoogleAuth auth;
        auth.clearOwnClient();
        auth.signOut();
        const QString compiledId = auth.clientId();
        QVERIFY(!compiledId.isEmpty());

        QVERIFY(!auth.setOwnClient(QStringLiteral("bad-id"), QStringLiteral("secret")));
        QVERIFY(!auth.usingOwnClient());

        // Pretend to be signed in under the previous client.
        AppSettings::instance()->setGoogleEmail(QStringLiteral("user@example.com"));
        AppSettings::instance()->setGoogleRefreshToken(QStringLiteral("refresh-token"));
        auth.reload();
        QVERIFY(auth.signedIn());

        QVERIFY(auth.setOwnClient(QStringLiteral("123-abc.apps.googleusercontent.com"), QStringLiteral("own-secret")));
        QVERIFY(auth.usingOwnClient());
        QVERIFY(auth.configured());
        QCOMPARE(auth.clientId(), QStringLiteral("123-abc.apps.googleusercontent.com"));
        QCOMPARE(auth.clientSecret(), QStringLiteral("own-secret"));
        // Changing client ends the old sign-in: its refresh token belongs to
        // the previous client.
        QVERIFY(!auth.signedIn());
        QVERIFY(AppSettings::instance()->googleRefreshToken().isEmpty());

        // Own credentials must never travel inside a backup export.
        const QJsonObject exported = AppSettings::instance()->exportJson();
        QVERIFY(!exported.contains(QStringLiteral("google/ownClientId")));
        QVERIFY(!exported.contains(QStringLiteral("google/ownClientSecret")));

        auth.clearOwnClient();
        QVERIFY(!auth.usingOwnClient());
        QCOMPARE(auth.clientId(), compiledId);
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
        // Answers are only checked once every word has been placed.
        QCOMPARE(game.score(), 0);
        QCOMPARE(game.pairedCount(), 0);
        QCOMPARE(game.attempts(), 0);
        QVERIFY(game.words().first().toMap().value(QStringLiteral("placed")).toBool());
        // Drag it back to the tiles.
        game.unplaceWord(id);
        QVERIFY(!game.words().first().toMap().value(QStringLiteral("placed")).toBool());
        game.dropWord(id, id);

        qint64 otherWord = -1;
        qint64 otherMeaning = -1;
        for (const QVariant &value : game.words()) {
            const QVariantMap map = value.toMap();
            if (!map.value(QStringLiteral("locked")).toBool() && !map.value(QStringLiteral("placed")).toBool()) {
                otherWord = map.value(QStringLiteral("id")).toLongLong();
                break;
            }
        }
        for (const QVariant &value : game.meanings()) {
            const QVariantMap map = value.toMap();
            const qint64 meaningId = map.value(QStringLiteral("id")).toLongLong();
            if (!map.value(QStringLiteral("locked")).toBool() && meaningId != otherWord && meaningId != id) {
                otherMeaning = meaningId;
                break;
            }
        }
        QVERIFY(otherWord >= 0);
        QVERIFY(otherMeaning >= 0);
        game.dropWord(otherWord, otherMeaning);
        QCOMPARE(game.attempts(), 0);
        // Place the two remaining words, each in the other's slot is avoided: match them correctly.
        QList<qint64> rest;
        for (const QVariant &value : game.words()) {
            const QVariantMap map = value.toMap();
            const qint64 wordId = map.value(QStringLiteral("id")).toLongLong();
            if (!map.value(QStringLiteral("placed")).toBool())
                rest << wordId;
        }
        QCOMPARE(rest.size(), 2);
        // Each remaining word goes to an empty slot; the last one fills the round and checks it.
        QList<qint64> empty;
        for (const QVariant &value : game.meanings()) {
            const QVariantMap map = value.toMap();
            if (map.value(QStringLiteral("placedWordId")).toLongLong() < 0)
                empty << map.value(QStringLiteral("id")).toLongLong();
        }
        QCOMPARE(empty.size(), 2);
        game.dropWord(rest.at(0), empty.at(0));
        QCOMPARE(game.attempts(), 0);
        game.dropWord(rest.at(1), empty.at(1));
        // Last placement checks everything.
        // The deliberately wrong placement is marked wrong; correct ones are locked.
        QCOMPARE(game.attempts(), 4);
        QVERIFY(game.pairedCount() >= 1);
        QVERIFY(game.pairedCount() <= 3);
        int wrong = -1;
        for (const WordStore::Row &row : store->rowsInRange(QStringLiteral("all"))) {
            if (row.id == otherWord)
                wrong = row.wrongCount;
        }
        QCOMPARE(wrong, 1);

        const int scoreBeforeRecall = game.score();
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
        // The match round before this scores a random number of points (placements are shuffled),
        // and recall answers do not change the score, so the score stays what the match round made.
        QCOMPARE(game.score(), scoreBeforeRecall);
        QTRY_VERIFY(game.recallIndex() == 1);
        QCOMPARE(game.recallPick(), -1);
    }

    void matchGameAutomaticallyDealsFourOlderSavedWords()
    {
        WordStore *store = WordStore::instance();
        AppSettings::instance()->setStudyLang(QStringLiteral("en"));
        for (int i = 0; i < 8; ++i) {
            const QString word = QStringLiteral("oldword%1").arg(i);
            const QStringList cues{QString(), QString(), word, QString(), QString()};
            QVERIFY(store->save(word, cues, QStringLiteral("meaning %1").arg(i), {}, {}, {}, QStringLiteral("en")) >=
                    0);
        }
        // 8 words in the database, backdated far outside the Week range: the SQL match
        // query must still deal a 4-word round automatically from the older saved words.
        store->closeDatabase();
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("backdate-match"));
            db.setDatabaseName(AppPaths::wordsDatabasePath());
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec(QStringLiteral("UPDATE saved_words SET saved_at = '2020-01-01T00:00:00.000Z'")));
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("backdate-match"));
        QVERIFY(store->openDatabase());
        QCOMPARE(store->countInRange(QStringLiteral("week")), 0);

        LearningGame game;
        game.setRange(QStringLiteral("week"));
        QCOMPARE(game.matchAvailable(), 4);
        QVERIFY(game.matchReady());
        game.startRound();
        QVERIFY(game.roundActive());
        QCOMPARE(game.words().size(), 4);
        QCOMPARE(game.meanings().size(), 4);
        QSet<QString> dealt;
        for (const QVariant &value : game.words())
            dealt.insert(value.toMap().value(QStringLiteral("text")).toString());
        QCOMPARE(dealt.size(), 4);
        // Every dealt word carries its five cues for the Cues section.
        for (const QVariant &value : game.words())
            QCOMPARE(value.toMap().value(QStringLiteral("cues")).toStringList().size(), 5);
    }

    void savedWordsKeepTheirStudyLanguage()
    {
        WordStore *store = WordStore::instance();
        AppSettings::instance()->setStudyLang(QStringLiteral("en"));
        const QStringList a{QString(), QString(), QStringLiteral("hola"), QString(), QString()};
        const QStringList b{QString(), QString(), QStringLiteral("hello"), QString(), QString()};
        QVERIFY(store->save(QStringLiteral("hola"), a, QStringLiteral("hi"), {}, {}, {}, QStringLiteral("es")) >= 0);
        QVERIFY(store->save(QStringLiteral("hello"), b, QStringLiteral("greeting"), {}) >= 0);
        QHash<QString, QString> langs;
        for (const WordStore::Row &row : store->rowsInRange(QStringLiteral("all")))
            langs.insert(row.word, row.language);
        QCOMPARE(langs.value(QStringLiteral("hola")), QStringLiteral("es"));
        QCOMPARE(langs.value(QStringLiteral("hello")), QStringLiteral("en"));

        LearningGame game;
        QCOMPARE(game.languageFilter(), QStringLiteral("en"));
        QCOMPARE(game.library().size(), 1);
        QCOMPARE(game.library().first().toMap().value(QStringLiteral("word")).toString(), QStringLiteral("hello"));
        QCOMPARE(game.totalSaved(), 1);

        game.setLanguageFilter(QStringLiteral("es"));
        QCOMPARE(game.library().size(), 1);
        QCOMPARE(game.library().first().toMap().value(QStringLiteral("word")).toString(), QStringLiteral("hola"));

        game.setLanguageFilter(QStringLiteral("all"));
        QCOMPARE(game.library().size(), 2);

        // Changing the learning language moves the default filter to it.
        AppSettings::instance()->setStudyLang(QStringLiteral("es"));
        QCOMPARE(game.languageFilter(), QStringLiteral("es"));
        QCOMPARE(game.library().size(), 1);
        QCOMPARE(game.library().first().toMap().value(QStringLiteral("word")).toString(), QStringLiteral("hola"));
        AppSettings::instance()->setStudyLang(QStringLiteral("en"));
        QCOMPARE(game.languageFilter(), QStringLiteral("en"));
    }

    void oldWordsWithoutLanguageGetTheCurrentStudyLanguage()
    {
        WordStore *store = WordStore::instance();
        store->closeDatabase();
        const QString path = AppPaths::wordsDatabasePath();
        QFile::remove(path);
        AppSettings::instance()->setStudyLang(QStringLiteral("fr"));
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("legacy-lang"));
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec(
                QStringLiteral("CREATE TABLE saved_words ("
                               "id INTEGER PRIMARY KEY, word TEXT NOT NULL, word_norm TEXT NOT NULL,"
                               "cues TEXT NOT NULL DEFAULT '[]', dict_definition TEXT NOT NULL DEFAULT '',"
                               "ai_context_definition TEXT NOT NULL DEFAULT '', saved_at TEXT NOT NULL,"
                               "correct_count INTEGER NOT NULL DEFAULT 0, wrong_count INTEGER NOT NULL DEFAULT 0,"
                               "consecutive_correct INTEGER NOT NULL DEFAULT 0,"
                               "status TEXT NOT NULL DEFAULT 'new', context_key TEXT NOT NULL DEFAULT '')")));
            for (const QString &word : {QStringLiteral("un"), QStringLiteral("deux")}) {
                const QStringList cues{QString(), QString(), word, QString(), QString()};
                QVERIFY(
                    q.prepare(QStringLiteral("INSERT INTO saved_words (word, word_norm, cues, saved_at, context_key) "
                                             "VALUES (?, ?, '[]', '2026-12-19T00:00:00.000Z', ?)")));
                q.addBindValue(word);
                q.addBindValue(word);
                q.addBindValue(WordStore::contextKey(word, cues));
                QVERIFY(q.exec());
            }
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("legacy-lang"));

        QVERIFY(store->openDatabase());
        auto rows = store->rowsInRange(QStringLiteral("all"));
        QCOMPARE(rows.size(), 2);
        for (const WordStore::Row &row : rows)
            QCOMPARE(row.language, QStringLiteral("fr"));

        // The backfill runs once: a later change of study language leaves old words where they are.
        AppSettings::instance()->setStudyLang(QStringLiteral("de"));
        store->closeDatabase();
        QVERIFY(store->openDatabase());
        rows = store->rowsInRange(QStringLiteral("all"));
        QCOMPARE(rows.size(), 2);
        for (const WordStore::Row &row : rows)
            QCOMPARE(row.language, QStringLiteral("fr"));
        AppSettings::instance()->setStudyLang(QStringLiteral("en"));
    }

    void mergeKeepsLanguagesAndTagsOldBackups()
    {
        WordStore *store = WordStore::instance();
        AppSettings::instance()->setStudyLang(QStringLiteral("en"));
        const QStringList cues{QString(), QString(), QStringLiteral("local"), QString(), QString()};
        QVERIFY(store->save(QStringLiteral("local"), cues, QStringLiteral("d"), {}, {}, {}, QStringLiteral("en")) >= 0);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString other = dir.filePath(QStringLiteral("other.sqlite"));
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("merge-lang"));
            db.setDatabaseName(other);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec(
                QStringLiteral("CREATE TABLE saved_words ("
                               "id INTEGER PRIMARY KEY, word TEXT NOT NULL, word_norm TEXT NOT NULL,"
                               "cues TEXT NOT NULL DEFAULT '[]', dict_definition TEXT NOT NULL DEFAULT '',"
                               "ai_context_definition TEXT NOT NULL DEFAULT '', saved_at TEXT NOT NULL,"
                               "correct_count INTEGER NOT NULL DEFAULT 0, wrong_count INTEGER NOT NULL DEFAULT 0,"
                               "consecutive_correct INTEGER NOT NULL DEFAULT 0,"
                               "status TEXT NOT NULL DEFAULT 'new', context_key TEXT NOT NULL DEFAULT '',"
                               "language TEXT NOT NULL DEFAULT '')")));
            const QStringList esCues{QString(), QString(), QStringLiteral("gato"), QString(), QString()};
            QVERIFY(
                q.prepare(QStringLiteral("INSERT INTO saved_words (word, word_norm, saved_at, context_key, language) "
                                         "VALUES ('gato', 'gato', '2026-12-19T00:00:00.000Z', ?, 'es')")));
            q.addBindValue(WordStore::contextKey(QStringLiteral("gato"), esCues));
            QVERIFY(q.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("merge-lang"));
        QString error;
        int added = 0;
        QVERIFY2(store->mergeDatabase(other, &added, &error), qPrintable(error));
        QCOMPARE(added, 1);

        const QString older = dir.filePath(QStringLiteral("older.sqlite"));
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("merge-old"));
            db.setDatabaseName(older);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec(
                QStringLiteral("CREATE TABLE saved_words ("
                               "id INTEGER PRIMARY KEY, word TEXT NOT NULL, word_norm TEXT NOT NULL,"
                               "cues TEXT NOT NULL DEFAULT '[]', dict_definition TEXT NOT NULL DEFAULT '',"
                               "ai_context_definition TEXT NOT NULL DEFAULT '', saved_at TEXT NOT NULL,"
                               "correct_count INTEGER NOT NULL DEFAULT 0, wrong_count INTEGER NOT NULL DEFAULT 0,"
                               "consecutive_correct INTEGER NOT NULL DEFAULT 0,"
                               "status TEXT NOT NULL DEFAULT 'new', context_key TEXT NOT NULL DEFAULT '')")));
            const QStringList oldCues{QString(), QString(), QStringLiteral("old"), QString(), QString()};
            QVERIFY(q.prepare(QStringLiteral("INSERT INTO saved_words (word, word_norm, saved_at, context_key) "
                                             "VALUES ('old', 'old', '2026-12-19T00:00:00.000Z', ?)")));
            q.addBindValue(WordStore::contextKey(QStringLiteral("old"), oldCues));
            QVERIFY(q.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("merge-old"));
        QVERIFY2(store->mergeDatabase(older, &added, &error), qPrintable(error));
        QCOMPARE(added, 1);

        QHash<QString, QString> langs;
        for (const WordStore::Row &row : store->rowsInRange(QStringLiteral("all")))
            langs.insert(row.word, row.language);
        QCOMPARE(langs.size(), 3);
        QCOMPARE(langs.value(QStringLiteral("local")), QStringLiteral("en"));
        QCOMPARE(langs.value(QStringLiteral("gato")), QStringLiteral("es"));
        QCOMPARE(langs.value(QStringLiteral("old")), QStringLiteral("en"));

        // A backup snapshot carries the language column.
        const QString snap = dir.filePath(QStringLiteral("snap.sqlite"));
        QVERIFY2(store->backupTo(snap, &error), qPrintable(error));
        {
            QSqlDatabase snapDb = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("snap-lang"));
            snapDb.setDatabaseName(snap);
            QVERIFY(snapDb.open());
            QSqlQuery sq(snapDb);
            QVERIFY(sq.exec(QStringLiteral("SELECT language FROM saved_words WHERE word = 'gato'")));
            QVERIFY(sq.next());
            QCOMPARE(sq.value(0).toString(), QStringLiteral("es"));
            snapDb.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("snap-lang"));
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
