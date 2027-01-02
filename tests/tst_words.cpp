#include "apppaths.h"
#include "appsettings.h"
#include "archive.h"
#include "backup.h"
#include "contextai.h"
#include "contextprompt.h"
#include "googleauth.h"
#include "learning.h"
#include "plugins.h"
#include "proservice.h"
#include "secretstore.h"
#include "session.h"
#include "supportlog.h"
#include "translation.h"
#include "wordstore.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSettings>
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
        ProService::instance()->setActiveForTesting(true);
    }

    void init()
    {
        QCoreApplication::setApplicationName(
            QStringLiteral("LangPlayerTestWords-%1").arg(QString::fromLatin1(QTest::currentTestFunction())));
        WordStore::instance()->closeDatabase();
        QFile::remove(AppPaths::wordsDatabasePath());
        QVERIFY(WordStore::instance()->openDatabase());
    }

    // Fixture word-game add-ons (#135): Match, Context Recall and a
    // community example (choices/input/statistics) sharing one contract.
    void installGamePlugins(QTemporaryDir &dir)
    {
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const QByteArray mainPy = R"GAME(import json, sys
req = json.loads(sys.stdin.read() or "{}")
if req.get("action") == "setup":
    print(json.dumps({"ok": True})); raise SystemExit
words = req.get("words") or []
settings = req.get("settings") or {}
avoid = set(req.get("avoidIds") or [])
def meaning(w, mode="mixed"):
    ai = (w.get("aiContextDefinition") or "").strip()
    dic = (w.get("dictDefinition") or "").strip()
    if mode == "ai": return (ai, "ai") if ai else ("", "")
    if mode == "dictionary": return (dic, "dictionary") if dic else ("", "")
    return (ai, "ai") if ai else ((dic, "dictionary") if dic else ("", ""))
pool = []
for w in words:
    m, src = meaning(w, settings.get("meaningSource", "mixed") if req.get("game") == "match" else "mixed")
    if m: pool.append((w, m, src))
pool.sort(key=lambda item: item[0]["id"] in avoid)
game = req.get("game")
if game == "match":
    pairs, seen = [], set()
    for w, m, src in pool:
        if m in seen: continue
        seen.add(m)
        pairs.append({"id": w["id"], "word": w["word"], "meaning": m, "source": src,
                      "cue": (w.get("cues") or ["", "", "", "", ""])[2]})
        if len(pairs) == 4: break
    print(json.dumps({"ok": len(pairs) == 4, "kind": "match", "pairs": pairs,
                      "message": "not enough"}))
elif game == "recall":
    cards = []
    for w, m, src in pool[:4]:
        choices = [{"id": w["id"], "text": m, "correct": True}]
        for other, om, _ in pool:
            if other["id"] != w["id"] and om != m and all(c["text"] != om for c in choices):
                choices.append({"id": other["id"], "text": om, "correct": False})
            if len(choices) == 3: break
        cards.append({"id": w["id"], "choices": choices})
    print(json.dumps({"ok": len(cards) == 4, "kind": "recall", "cards": cards, "message": "not enough"}))
else:
    mode = settings.get("mode", "choices")
    if mode == "statistics" or not pool:
        print(json.dumps({"ok": True, "kind": "statistics", "title": "Example stats",
                          "rows": [{"label": "Saved words", "value": str(len(words)), "detail": "fixture v2" if settings.get("marker") else ""}]}))
    elif mode == "input":
        w, m, src = pool[0]
        print(json.dumps({"ok": True, "kind": "input", "wordId": w["id"],
                          "question": "Type the word for: " + m, "cue": (w.get("cues") or [""]*5)[2],
                          "answers": [w["word"]]}))
    else:
        w, m, src = pool[0]
        choices = [{"id": "a", "text": m}]
        for i, (other, om, _) in enumerate(pool[1:4]):
            choices.append({"id": chr(98 + i), "text": om})
        print(json.dumps({"ok": True, "kind": "choices", "wordId": w["id"],
                          "question": "What does " + w["word"] + " mean?",
                          "cue": (w.get("cues") or [""]*5)[2], "choices": choices,
                          "answerId": "a", "explanation": m}))
)GAME";
        const auto writePlugin = [&](const QString &id, const QByteArray &manifest) {
            const QString pluginDir = dir.filePath(id);
            QVERIFY(QDir().mkpath(pluginDir));
            QFile manifestFile(pluginDir + QStringLiteral("/plugin.json"));
            QVERIFY(manifestFile.open(QIODevice::WriteOnly));
            QCOMPARE(manifestFile.write(manifest), manifest.size());
            QFile entryFile(pluginDir + QStringLiteral("/main.py"));
            QVERIFY(entryFile.open(QIODevice::WriteOnly));
            QCOMPARE(entryFile.write(mainPy), mainPy.size());
        };
        writePlugin(QStringLiteral("org.langplayer.game.match"),
                    R"({"id":"org.langplayer.game.match","name":"Match Game","version":"1.0.0","apiVersion":1,)"
                    R"("type":"word-game","hosts":[],"game":{"kind":"match","tab":"Match Game"},)"
                    R"("settings":[{"key":"meaningSource","label":"Meanings from","type":"choice","default":"mixed",)"
                    R"("options":[{"value":"mixed","label":"Mixed"},{"value":"ai","label":"AI"},)"
                    R"({"value":"dictionary","label":"Dictionary"}]}],)"
                    R"("entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("org.langplayer.game.context-recall"),
                    R"({"id":"org.langplayer.game.context-recall","name":"Context Recall","version":"1.0.0",)"
                    R"("apiVersion":1,"type":"word-game","hosts":[],)"
                    R"("game":{"kind":"recall","tab":"Context Recall"},)"
                    R"("entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("org.langplayer.game.example"),
                    R"({"id":"org.langplayer.game.example","name":"Example Game","version":"1.0.0","apiVersion":1,)"
                    R"("type":"word-game","hosts":[],"game":{"kind":"choices","tab":"Example Game"},)"
                    R"("settings":[{"key":"mode","label":"Mode","type":"choice","default":"choices",)"
                    R"("options":[{"value":"choices","label":"Choices"},{"value":"input","label":"Input"},)"
                    R"({"value":"statistics","label":"Statistics"}]}],)"
                    R"("entry":{"type":"python","file":"main.py"}})");
        Plugins::instance()->refresh();
        Plugins::instance()->setEnabled(QStringLiteral("org.langplayer.game.match"), true);
        Plugins::instance()->setEnabled(QStringLiteral("org.langplayer.game.context-recall"), true);
        Plugins::instance()->setEnabled(QStringLiteral("org.langplayer.game.example"), true);
        // Settings persist between test runs; start from defaults.
        Plugins::instance()->setPluginSetting(QStringLiteral("org.langplayer.game.match"),
                                              QStringLiteral("meaningSource"), QStringLiteral("mixed"));
        Plugins::instance()->setPluginSetting(QStringLiteral("org.langplayer.game.example"), QStringLiteral("mode"),
                                              QStringLiteral("choices"));
    }

    void removeGamePlugins()
    {
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    void cleanup() { removeGamePlugins(); }

    // #186: the word-list connection and the watch-history connection
    // share one database file and one setup (WAL), and the tables the
    // Practice/History queries scan carry indexes. init() opened only
    // the word store on a fresh file, so WAL here proves the word
    // connection sets it too (before #186 only history did).
    void databaseSetupAndIndexes()
    {
        auto probe = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("tst-words-probe"));
        probe.setDatabaseName(AppPaths::wordsDatabasePath());
        QVERIFY(probe.open());
        QSqlQuery pragma(probe);
        QVERIFY(pragma.exec(QStringLiteral("PRAGMA journal_mode")));
        QVERIFY(pragma.next());
        QCOMPARE(pragma.value(0).toString().toLower(), QStringLiteral("wal"));
        pragma.finish(); // release the read snapshot before history writes
        auto indexNames = [&probe] {
            QStringList names;
            QSqlQuery q(probe);
            if (q.exec(QStringLiteral("SELECT name FROM sqlite_master WHERE type='index'")))
                while (q.next())
                    names << q.value(0).toString();
            q.finish();
            return names;
        };
        QVERIFY(indexNames().contains(QStringLiteral("saved_words_saved_at")));
        QVERIFY(indexNames().contains(QStringLiteral("saved_words_language_saved")));
        QVERIFY(indexNames().contains(QStringLiteral("match_attempts_at")));
        // History table + its index appear once history is used, on the
        // same file, without disturbing the word tables.
        AppSettings::instance()->addRecent(QStringLiteral("https://example.com/movie.mp4"));
        QVERIFY(indexNames().contains(QStringLiteral("watch_history_played_at")));
        probe.close();
        QSqlDatabase::removeDatabase(QStringLiteral("tst-words-probe"));
    }

    // #188: secrets migrate from the plain settings file into the
    // keychain, the plain copy is removed, and without a keychain the
    // plain fallback is used and reported as such. A fake keychain
    // stands in for the OS one; the real backends are Credential
    // Manager / Keychain / Secret Service.
    void secretStoreMigrationAndFallback()
    {
        struct FakeKeychain : SecretStore::Keychain {
            bool isAvailable = true;
            QHash<QString, QString> values;
            bool available() override { return isAvailable; }
            bool read(const QString &key, QString *value) override
            {
                if (!values.contains(key))
                    return false;
                *value = values.value(key);
                return true;
            }
            bool write(const QString &key, const QString &value) override
            {
                if (!isAvailable)
                    return false;
                values.insert(key, value);
                return true;
            }
            bool remove(const QString &key) override
            {
                values.remove(key);
                return true;
            }
        };
        auto fake = std::make_unique<FakeKeychain>();
        FakeKeychain *fakePtr = fake.get();
        SecretStore *store = SecretStore::instance();
        store->setKeychainForTesting(std::move(fake));

        QSettings settings;
        const QString plainKey = QStringLiteral("pluginSettings/test.addon/apiKey");
        settings.setValue(plainKey, QStringLiteral("old-plain-key"));
        settings.sync();
        QCOMPARE(store->read(QStringLiteral("plugin/test.addon/apiKey"), plainKey), QStringLiteral("old-plain-key"));
        QCOMPARE(fakePtr->values.value(QStringLiteral("plugin/test.addon/apiKey")), QStringLiteral("old-plain-key"));
        QVERIFY(!settings.contains(plainKey)); // plain copy migrated away
        QCOMPARE(store->backend(), SecretStore::Backend::Keychain);
        QVERIFY(store->statusText().contains(QStringLiteral("keychain")));

        store->write(QStringLiteral("plugin/test.addon/apiKey"), plainKey, QStringLiteral("new-key"));
        QCOMPARE(fakePtr->values.value(QStringLiteral("plugin/test.addon/apiKey")), QStringLiteral("new-key"));
        QVERIFY(!settings.contains(plainKey));
        // Secrets never travel in a backup, keychain or not.
        QVERIFY(!AppSettings::instance()->exportJson().contains(plainKey));

        // No keychain: plain fallback, clearly reported, still works.
        auto unavailable = std::make_unique<FakeKeychain>();
        unavailable->isAvailable = false;
        store->setKeychainForTesting(std::move(unavailable));
        store->write(QStringLiteral("google/refreshToken"), QStringLiteral("google/refreshToken"),
                     QStringLiteral("token-123"));
        QCOMPARE(settings.value(QStringLiteral("google/refreshToken")).toString(), QStringLiteral("token-123"));
        QCOMPARE(store->backend(), SecretStore::Backend::PlainFallback);
        QVERIFY(store->statusText().contains(QStringLiteral("No keychain")));
        QCOMPARE(AppSettings::instance()->googleRefreshToken(), QStringLiteral("token-123"));
        QVERIFY(!AppSettings::instance()->exportJson().contains(QStringLiteral("google/refreshToken")));
        AppSettings::instance()->setGoogleRefreshToken({});
        QVERIFY(!settings.contains(QStringLiteral("google/refreshToken")));

        // Restore the native backend choice for other tests.
        store->setKeychainForTesting(nullptr);
        qputenv("LANGPLAYER_SECRET_STORE", "plain");
    }

    // #180: cached translations stay provider-agnostic (a line made by
    // a removed add-on still counts) through the suffix index, and a
    // miss stays a miss. Eviction order is covered by the bench/proof;
    // this pins the behaviour the index must preserve.
    void translationCacheIndexBehaviour()
    {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir().mkpath(dir);
        QFile file(dir + QStringLiteral("/translations.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(
                       QJsonArray{
                           QJsonArray{QStringLiteral("addon:old|en|bn|Hello|world"), QStringLiteral("old translation")},
                           QJsonArray{QStringLiteral("addon:new|en|bn|Hello|world"), QStringLiteral("new translation")},
                           QJsonArray{QStringLiteral("addon:new|en|bn|Empty"), QString()},
                       })
                       .toJson(QJsonDocument::Compact));
        file.close();
        TranslationService service;
        QCOMPARE(service.cachedTranslation(QStringLiteral("Hello|world"), QStringLiteral("en"), QStringLiteral("bn")),
                 QStringLiteral("old translation")); // oldest first, any provider
        QCOMPARE(service.cachedTranslation(QStringLiteral("Empty"), QStringLiteral("en"), QStringLiteral("bn")),
                 QString());
        QCOMPARE(service.cachedTranslation(QStringLiteral("Missing"), QStringLiteral("en"), QStringLiteral("bn")),
                 QString());
        QCOMPARE(service.cachedTranslation(QStringLiteral("Hello|world"), QStringLiteral("en"), QStringLiteral("de")),
                 QString());
    }

    void saveUpdatesSameContext()
    {
        const QStringList cues{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("the word is here"),
                               QStringLiteral("d"), QStringLiteral("e")};
        const qint64 first = WordStore::instance()->save(QStringLiteral("Word"), cues, QStringLiteral("first"), {}, {},
                                                         {}, QStringLiteral("en"), QStringLiteral("Spanish test"));
        QVERIFY(first >= 0);
        const qint64 second =
            WordStore::instance()->save(QStringLiteral("word"), cues, QStringLiteral("second"), QStringLiteral("ai"));
        QCOMPARE(second, first);
        QCOMPARE(WordStore::instance()->countInRange(QStringLiteral("all")), 1);
        const auto rows = WordStore::instance()->rowsInRange(QStringLiteral("all"));
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().dictDefinition, QStringLiteral("second"));
        // The dictionary source shown when saved is kept; a later save
        // without one does not clear it, and updateDetails can replace it.
        QCOMPARE(rows.first().source, QStringLiteral("Spanish test"));
        QVERIFY(WordStore::instance()->updateDetails(first, {}, {}, {}, {}, QStringLiteral("Online dictionary")));
        QCOMPARE(WordStore::instance()->rowsInRange(QStringLiteral("all")).first().source,
                 QStringLiteral("Online dictionary"));
        QCOMPARE(rows.first().aiContextDefinition, QStringLiteral("ai"));
        QCOMPARE(rows.first().correctCount, 0);
        QCOMPARE(rows.first().cues, cues);
    }

    void offlineDictionaryAsksNoOutsideService()
    {
        AppSettings *settings = AppSettings::instance();
        settings->setOfflineDictionary(true);

        TranslationService service;
        // Offline answers must come back at once, from packs/cache only;
        // no dictionary add-on is asked in offline-only mode (#142).
        bool done = false;
        TranslationService::DictResult result;
        service.lookup(QStringLiteral("hello"), QStringLiteral("en"), QStringLiteral("bn"), &service,
                       [&](const TranslationService::DictResult &r) {
                           done = true;
                           result = r;
                       });
        QVERIFY(done);
        QVERIFY(result.entries.isEmpty());
        QVERIFY(result.offline);
        QVERIFY(result.source.isEmpty());
        QVERIFY(
            service.cachedTranslation(QStringLiteral("hello"), QStringLiteral("en"), QStringLiteral("bn")).isEmpty());

        WordLookup lookup(&service);
        lookup.lookup(QStringLiteral("hello"), QStringLiteral("en"), QStringLiteral("bn"));
        QVERIFY(!lookup.translating());
        QVERIFY(!lookup.lookingUp());
        QVERIFY(lookup.translation().isEmpty());
        QVERIFY(lookup.source().isEmpty());
        QVERIFY(lookup.offline());

        ContextAi context;
        context.explain(QStringLiteral("hello"), {QStringLiteral("hello there")}, QStringLiteral("en"),
                        QStringLiteral("bn"));
        QVERIFY(!context.busy());
        QVERIFY(context.error().contains(QStringLiteral("downloaded dictionaries")));

        settings->setOfflineDictionary(false);
    }

    // #168: looking up a new word must not write its details onto the
    // previously saved word (immediate cached answer).
    void lookupNewWordDoesNotOverwriteSavedWord()
    {
        AppSettings *settings = AppSettings::instance();
        settings->setStudyLang(QStringLiteral("en"));
        settings->setNativeLang(QStringLiteral("bn"));
        settings->setOfflineDictionary(true);
        const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QVERIFY(QDir().mkpath(cacheDir));
        QFile cache(cacheDir + QStringLiteral("/translations.json"));
        QVERIFY(cache.open(QIODevice::WriteOnly));
        cache.write(R"([["addon:x|en|bn|banana","banana-tr"]])");
        cache.close();

        const QStringList cues{QString(), QString(), QStringLiteral("apple and banana"), QString(), QString()};
        const qint64 appleId = WordStore::instance()->save(QStringLiteral("apple"), cues, QStringLiteral("fruit"), {},
                                                           QStringLiteral("apple-tr"), {}, QStringLiteral("en"));
        QVERIFY(appleId >= 0);
        Session session;
        session.setCuesForTesting(CueList{Cue{1, 0, 1000, QStringLiteral("apple and banana")}});
        session.lookupWord(QStringLiteral("apple"), 0);
        QVERIFY(session.wordSaved());
        session.lookupWord(QStringLiteral("banana"), 0);
        const auto rows = WordStore::instance()->rowsInRange(QStringLiteral("all"));
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().translation, QStringLiteral("apple-tr"));
        settings->setOfflineDictionary(false);
    }

    // #169: an install/error message is not a translation.
    void lookupErrorIsNotATranslation()
    {
        AppSettings::instance()->setOfflineDictionary(false);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins::instance()->refresh();
        TranslationService service;
        WordLookup lookup(&service);
        lookup.lookup(QStringLiteral("hello"), QStringLiteral("en"), QStringLiteral("bn"));
        QVERIFY(lookup.translation().isEmpty());
        QVERIFY(lookup.translationError().contains(QStringLiteral("Install a translation add-on")));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    // #171: registry downloads require a valid checksum; file installs do not.
    void checksumRequirement()
    {
        const QByteArray bytes("package");
        const QString sha = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        QVERIFY(Archive::checksumOk(bytes, sha, true));
        QVERIFY(!Archive::checksumOk(bytes, QString(), true));
        QVERIFY(!Archive::checksumOk(bytes, QStringLiteral("not-a-hash"), true));
        QVERIFY(!Archive::checksumOk(bytes, QString(64, u'0'), true));
        QVERIFY(Archive::checksumOk(bytes, QString(), false));
    }

    // #173: importing settings merges history and never imports secrets.
    void importSettingsMergesHistory()
    {
        AppSettings *settings = AppSettings::instance();
        settings->addRecent(QStringLiteral("/tmp/keep.mkv"));
        QJsonObject object;
        object.insert(QStringLiteral("google/refreshToken"), QStringLiteral("secret"));
        object.insert(QStringLiteral("pluginSettings/x/key"), QStringLiteral("secret"));
        object.insert(QStringLiteral("watchHistory"),
                      QJsonArray{QJsonObject{{QStringLiteral("location"), QStringLiteral("/tmp/from-backup.mkv")},
                                             {QStringLiteral("name"), QStringLiteral("from-backup.mkv")},
                                             {QStringLiteral("source"), QStringLiteral("Local")},
                                             {QStringLiteral("playedAt"), 1}}});
        settings->importJson(object, true);
        const QStringList history = settings->recent();
        QVERIFY(history.contains(QStringLiteral("/tmp/keep.mkv")));
        QVERIFY(history.contains(QStringLiteral("/tmp/from-backup.mkv")));
        QVERIFY(settings->exportJson().value(QStringLiteral("google/refreshToken")).isUndefined());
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
        GoogleAuth auth(nullptr);
        if (auth.configured())
            QSKIP("build has a Google client secret compiled in");
        QSignalSpy finished(&auth, &GoogleAuth::signInFinished);
        auth.signIn();
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.first().first().toBool(), false);
        QVERIFY(auth.error().contains(QStringLiteral("not available in this build")));
        QVERIFY(!auth.busy());
    }

    void googleSecretsNeverInBackup()
    {
        // #134: one Google path, secret compiled in core. Sign-in state,
        // add-on settings and per-add-on backup state must never travel
        // inside a backup export, and older backups carrying them must
        // not import them.
        AppSettings *settings = AppSettings::instance();
        settings->setGoogleEmail(QStringLiteral("user@example.com"));
        settings->setGoogleRefreshToken(QStringLiteral("refresh-token"));
        settings->setBackupState(QStringLiteral("org.langplayer.backup.google"), QStringLiteral("lastAt"),
                                 QStringLiteral("2026-12-30T00:00:00Z"));
        const QJsonObject exported = settings->exportJson();
        for (auto it = exported.begin(); it != exported.end(); ++it) {
            QVERIFY2(!it.key().startsWith(QStringLiteral("google/")), qPrintable(it.key()));
            QVERIFY2(!it.key().startsWith(QStringLiteral("pluginSettings/")), qPrintable(it.key()));
            QVERIFY2(!it.key().startsWith(QStringLiteral("backupState/")), qPrintable(it.key()));
            QVERIFY2(!it.key().startsWith(QStringLiteral("backup/")), qPrintable(it.key()));
        }
        settings->setGoogleEmail({});
        settings->setGoogleRefreshToken({});
        settings->importJson(QJsonObject{{QStringLiteral("google/email"), QStringLiteral("x@y.z")},
                                         {QStringLiteral("google/refreshToken"), QStringLiteral("tok")},
                                         {QStringLiteral("google/ownClientSecret"), QStringLiteral("s")},
                                         {QStringLiteral("backupState/x/lastAt"), QStringLiteral("t")}});
        QVERIFY(settings->googleEmail().isEmpty());
        QVERIFY(settings->googleRefreshToken().isEmpty());
        QCOMPARE(settings->backupState(QStringLiteral("org.langplayer.backup.google"), QStringLiteral("lastAt")),
                 QStringLiteral("2026-12-30T00:00:00Z"));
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
        QTemporaryDir pluginDir;
        QVERIFY(pluginDir.isValid());
        installGamePlugins(pluginDir);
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
        QTRY_VERIFY2_WITH_TIMEOUT(game.roundActive(), qPrintable(game.gameError()), 20000);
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
        QTRY_VERIFY2_WITH_TIMEOUT(game.recallActive(), qPrintable(game.gameError()), 20000);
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

    // Backdates saved words by word prefix: {prefix, days ago}. Reopens the store.
    void backdate(const QList<QPair<QString, int>> &ages)
    {
        WordStore *store = WordStore::instance();
        store->closeDatabase();
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("backdate-words"));
            db.setDatabaseName(AppPaths::wordsDatabasePath());
            QVERIFY(db.open());
            QSqlQuery q(db);
            for (const auto &age : ages) {
                const QString at = QDateTime::currentDateTimeUtc().addDays(-age.second).toString(Qt::ISODateWithMs);
                QVERIFY(q.prepare(QStringLiteral("UPDATE saved_words SET saved_at = ? WHERE word LIKE ?")));
                q.addBindValue(at);
                q.addBindValue(age.first + QStringLiteral("%"));
                QVERIFY(q.exec());
            }
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("backdate-words"));
        QVERIFY(store->openDatabase());
    }

    void saveWords(const QString &prefix, int count, const QString &language = QStringLiteral("en"))
    {
        for (int i = 0; i < count; ++i) {
            const QString word = QStringLiteral("%1%2").arg(prefix).arg(i);
            const QStringList cues{QString(), QString(), word, QString(), QString()};
            QVERIFY(WordStore::instance()->save(word, cues, QStringLiteral("meaning %1").arg(word), {}, {}, {},
                                                language) >= 0);
        }
    }

    // Issue #135: games are add-ons, core is the Practice host.
    void gamePluginsHostContract()
    {
        AppSettings::instance()->setStudyLang(QStringLiteral("en"));
        saveWords(QStringLiteral("gameword"), 6);
        LearningGame game;
        game.setRange(QStringLiteral("all"));
        // No game add-on: no tabs, no ready games, plain error.
        QVERIFY(game.games().isEmpty());
        QVERIFY(!game.matchReady());
        QVERIFY(!game.recallReady());
        game.startRound();
        QVERIFY(!game.roundActive());
        QVERIFY(!game.gameError().isEmpty());

        QTemporaryDir pluginDir;
        QVERIFY(pluginDir.isValid());
        installGamePlugins(pluginDir);
        QCOMPARE(game.games().size(), 3);
        QVERIFY(game.matchReady());
        QVERIFY(game.recallReady());

        // Generic choices round, result recorded by core.
        game.startGame(QStringLiteral("org.langplayer.game.example"));
        QTRY_VERIFY2_WITH_TIMEOUT(game.genericActive(), qPrintable(game.gameError()), 20000);
        QCOMPARE(game.genericKind(), QStringLiteral("choices"));
        QCOMPARE(game.genericChoices().size(), 4);
        const int attemptsBefore = game.attempts();
        game.pickGeneric(0); // fixture answerId "a" is first
        game.confirmGeneric();
        QVERIFY(game.genericRevealed());
        QVERIFY(game.genericCorrect());
        QCOMPARE(game.attempts(), attemptsBefore + 1);

        // Settings schema drives the same add-on: input, then statistics.
        Plugins::instance()->setPluginSetting(QStringLiteral("org.langplayer.game.example"), QStringLiteral("mode"),
                                              QStringLiteral("input"));
        game.startGame(QStringLiteral("org.langplayer.game.example"));
        QTRY_VERIFY(game.genericActive() && game.genericKind() == QStringLiteral("input"));
        // Fixture asks for the first filtered word.
        game.answerGeneric(QStringLiteral("gameword0"));
        QVERIFY(game.genericRevealed());
        Plugins::instance()->setPluginSetting(QStringLiteral("org.langplayer.game.example"), QStringLiteral("mode"),
                                              QStringLiteral("statistics"));
        game.startGame(QStringLiteral("org.langplayer.game.example"));
        QTRY_VERIFY(game.genericActive() && game.genericKind() == QStringLiteral("statistics"));
        QVERIFY(!game.genericStats().isEmpty());

        // Updated add-on is used without restarting: rewrite the example
        // entry to a v2 marker and refresh; the next round shows it.
        {
            QFile entry(pluginDir.filePath(QStringLiteral("org.langplayer.game.example/main.py")));
            QVERIFY(entry.open(QIODevice::WriteOnly));
            entry.write("import json,sys; sys.stdin.read(); print(json.dumps({\"ok\":True,"
                        "\"kind\":\"statistics\",\"title\":\"V2 stats\",\"rows\":[{\"label\":\"Version\","
                        "\"value\":\"2\",\"detail\":\"updated\"}]}))\n");
        }
        Plugins::instance()->refresh();
        game.startGame(QStringLiteral("org.langplayer.game.example"));
        QTRY_VERIFY(game.genericTitle() == QStringLiteral("V2 stats"));

        // Disable/remove hides the game and clears its live round.
        Plugins::instance()->setEnabled(QStringLiteral("org.langplayer.game.example"), false);
        QCOMPARE(game.games().size(), 2);
        QVERIFY(!game.genericActive());
        Plugins::instance()->removePlugin(QStringLiteral("org.langplayer.game.match"));
        QVERIFY(!game.matchReady());
        removeGamePlugins();
        QVERIFY(game.games().isEmpty());
    }

    void savedRangeBoundaries()
    {
        const QDateTime now = QDateTime::currentDateTime();
        const auto iso = [](const QDateTime &when) { return when.toUTC().toString(Qt::ISODateWithMs); };
        QVERIFY(WordStore::inRange(iso(now), QStringLiteral("day"), now));
        QVERIFY(!WordStore::inRange(iso(now.addDays(-1)), QStringLiteral("day"), now));
        QVERIFY(!WordStore::inRange(iso(now.addDays(1)), QStringLiteral("day"), now));
        QVERIFY(WordStore::inRange(iso(now.addDays(-6)), QStringLiteral("week"), now));
        QVERIFY(!WordStore::inRange(iso(now.addDays(-8)), QStringLiteral("week"), now));
        QVERIFY(WordStore::inRange(iso(now.addDays(-20)), QStringLiteral("month"), now));
        QVERIFY(!WordStore::inRange(iso(now.addDays(-40)), QStringLiteral("month"), now));
        QVERIFY(WordStore::inRange(iso(now.addDays(-400)), QStringLiteral("all"), now));
        QVERIFY(!WordStore::inRange(iso(now), QStringLiteral("quarter"), now));
        QVERIFY(!WordStore::inRange(QStringLiteral("not-a-date"), QStringLiteral("week"), now));
    }

    void matchGameNeverWidensPastSavedRange()
    {
        QTemporaryDir pluginDir;
        QVERIFY(pluginDir.isValid());
        installGamePlugins(pluginDir);
        AppSettings::instance()->setStudyLang(QStringLiteral("en"));
        saveWords(QStringLiteral("oldword"), 8);
        backdate({{QStringLiteral("oldword"), 60}});
        WordStore *store = WordStore::instance();
        QCOMPARE(store->countInRange(QStringLiteral("week")), 0);
        QCOMPARE(store->matchRows(QStringLiteral("en"), QStringLiteral("mixed"), QStringLiteral("week"), {}, 4).size(),
                 0);

        LearningGame game;
        game.setRange(QStringLiteral("week"));
        QCOMPARE(game.totalSaved(), 0);
        QCOMPARE(game.allSavedCount(), 8);
        QCOMPARE(game.library().size(), 0);
        QCOMPARE(game.matchAvailable(), 0);
        QVERIFY(!game.matchReady());
        QVERIFY(!game.recallReady());
        game.startRound();
        QVERIFY(!game.roundActive());
        game.startRecall();
        QVERIFY(!game.recallActive());

        game.setRange(QStringLiteral("all"));
        QCOMPARE(game.totalSaved(), 8);
        QCOMPARE(game.library().size(), 8);
        QVERIFY(game.matchReady());
        QVERIFY(game.recallReady());
        game.startRound();
        QTRY_VERIFY2_WITH_TIMEOUT(game.roundActive(), qPrintable(game.gameError()), 20000);
        QCOMPARE(game.words().size(), 4);

        // Narrowing the filter clears the live round instead of playing on
        // with words outside the range.
        game.setRange(QStringLiteral("day"));
        QVERIFY(!game.roundActive());
        QCOMPARE(game.library().size(), 0);
        // Unknown ranges are ignored.
        game.setRange(QStringLiteral("quarter"));
        QCOMPARE(game.range(), QStringLiteral("day"));
    }

    void savedRangeFiltersEveryPracticeSurface()
    {
        QTemporaryDir pluginDir;
        QVERIFY(pluginDir.isValid());
        installGamePlugins(pluginDir);
        AppSettings::instance()->setStudyLang(QStringLiteral("en"));
        saveWords(QStringLiteral("today"), 4);
        saveWords(QStringLiteral("recent"), 4);
        saveWords(QStringLiteral("monthly"), 4);
        saveWords(QStringLiteral("ancient"), 4);
        backdate({{QStringLiteral("recent"), 3}, {QStringLiteral("monthly"), 20}, {QStringLiteral("ancient"), 60}});

        LearningGame game;
        const QList<QPair<QString, int>> expected{{QStringLiteral("day"), 4},
                                                  {QStringLiteral("week"), 8},
                                                  {QStringLiteral("month"), 12},
                                                  {QStringLiteral("all"), 16}};
        for (const auto &range : expected) {
            game.setRange(range.first);
            QCOMPARE(game.totalSaved(), range.second);
            QCOMPARE(game.poolCount(), range.second);
            QCOMPARE(game.library().size(), range.second);
            QCOMPARE(game.countNew(), range.second);
            QCOMPARE(game.allSavedCount(), 16);
            QVERIFY(game.matchReady());
            QVERIFY(game.recallReady());
            game.startRound();
            QTRY_VERIFY2_WITH_TIMEOUT(game.roundActive(), qPrintable(game.gameError()), 20000);
            QCOMPARE(game.words().size(), 4);
            if (range.first == QStringLiteral("day")) {
                for (const QVariant &value : game.words())
                    QVERIFY(value.toMap().value(QStringLiteral("text")).toString().startsWith(QStringLiteral("today")));
            }
            game.startRecall();
            QTRY_VERIFY2_WITH_TIMEOUT(game.recallActive(), qPrintable(game.gameError()), 20000);
            if (range.first == QStringLiteral("day")) {
                QVERIFY(game.recallCard().value(QStringLiteral("word")).toString().startsWith(QStringLiteral("today")));
                for (const QVariant &choice : game.recallChoices())
                    QVERIFY(choice.toMap().value(QStringLiteral("text")).toString().contains(QStringLiteral("today")));
            }
            // Clear both rounds before the next range.
            game.setRange(QStringLiteral("all"));
            game.setRange(range.first);
        }
    }

    void deleteWordsFilteredAndAll()
    {
        AppSettings::instance()->setStudyLang(QStringLiteral("en"));
        saveWords(QStringLiteral("keep"), 4);
        saveWords(QStringLiteral("drop"), 4);
        saveWords(QStringLiteral("gato"), 2, QStringLiteral("es"));
        backdate({{QStringLiteral("drop"), 60}});

        LearningGame game;
        game.setRange(QStringLiteral("week"));
        QCOMPARE(game.library().size(), 4);
        QCOMPARE(game.allSavedCount(), 8); // English only; Spanish words are another list
        QCOMPARE(game.allWordIds().size(), 8);

        // Filtered delete: exactly the shown ids, duplicates counted once.
        QVariantList filtered;
        for (const QVariant &row : game.library())
            filtered << row.toMap().value(QStringLiteral("id"));
        filtered << filtered.first() << QVariant(-1) << QVariant(999999);
        QCOMPARE(game.deleteWords(filtered), 4);
        QCOMPARE(game.library().size(), 0);
        QCOMPARE(game.totalSaved(), 0);
        QCOMPARE(game.allSavedCount(), 4);
        QCOMPARE(WordStore::instance()->countInRange(QStringLiteral("all")), 6);

        // All delete: every English word, whatever its saved time; Spanish stays.
        QCOMPARE(game.deleteWords(game.allWordIds()), 4);
        QCOMPARE(game.allSavedCount(), 0);
        QCOMPARE(WordStore::instance()->countInRange(QStringLiteral("all")), 2);
        game.setLanguageFilter(QStringLiteral("es"));
        QCOMPARE(game.allSavedCount(), 2);
        QCOMPARE(game.deleteWords({}), 0);
    }

    void deletingLiveRoundWordsClearsTheRound()
    {
        QTemporaryDir pluginDir;
        QVERIFY(pluginDir.isValid());
        installGamePlugins(pluginDir);
        AppSettings::instance()->setStudyLang(QStringLiteral("en"));
        saveWords(QStringLiteral("live"), 8);
        LearningGame game;
        game.setRange(QStringLiteral("all"));
        game.startRound();
        QTRY_VERIFY2_WITH_TIMEOUT(game.roundActive(), qPrintable(game.gameError()), 20000);
        const qint64 dealt = game.words().first().toMap().value(QStringLiteral("id")).toLongLong();
        QCOMPARE(game.deleteWords({dealt}), 1);
        QVERIFY(!game.roundActive());
        QCOMPARE(game.totalSaved(), 7);

        game.startRecall();
        QTRY_VERIFY2_WITH_TIMEOUT(game.recallActive(), qPrintable(game.gameError()), 20000);
        const qint64 card = game.recallCard().value(QStringLiteral("id")).toLongLong();
        QCOMPARE(game.deleteWords({card}), 1);
        QVERIFY(!game.recallActive());
        QCOMPARE(game.library().size(), 6);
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

    // A downloaded voice for the language speaks first; when it fails, the
    // built-in system voice is the fallback and only a plain error (never
    // the plugin's own words) can reach the user.
    // Issue #161: Computer voice (the default) never calls the voice
    // add-on; Downloaded voice chosen calls it, and its failure is a plain error
    // pointing at Installed plugins, never the add-on's own words.
    void voiceProviderChoice()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty() &&
            QStandardPaths::findExecutable(QStringLiteral("python")).isEmpty())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Voice plugin speak needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pluginDir = dir.filePath(QStringLiteral("test.voice"));
        QVERIFY(QDir().mkpath(pluginDir));
        const auto write = [](const QString &path, const QByteArray &contents) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
        };
        const QByteArray manifest =
            R"({"id":"test.voice","name":"Test Voice","version":"1.0.0","apiVersion":1,"type":"voice",)"
            R"("hosts":[],"languages":["es"],"entry":{"type":"python","file":"main.py"}})";
        QVERIFY(write(pluginDir + QStringLiteral("/plugin.json"), manifest));
        QVERIFY(write(pluginDir + QStringLiteral("/main.py"),
                      "import json,os,sys\n"
                      "req=json.load(sys.stdin)\n"
                      "open(os.path.join(os.getcwd(),'request.json'),'w').write(json.dumps(req))\n"
                      "print(json.dumps({'ok':True}))\n"));
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins::instance()->refresh();
        Plugins::instance()->setEnabled(QStringLiteral("test.voice"), true);

        TranslationService service;
        WordLookup lookup(&service);
        // Whatever voices this computer has, each is listed name + locale.
        for (const QVariant &voice : lookup.systemVoices()) {
            QVERIFY(!voice.toMap().value(QStringLiteral("name")).toString().isEmpty());
            QVERIFY(!voice.toMap().value(QStringLiteral("locale")).toString().isEmpty());
        }
        AppSettings::instance()->setSpeechProvider(QStringLiteral("system"));
        lookup.speakWord(QStringLiteral("hola"), QStringLiteral("es-MX"));
        QTest::qWait(400);
        QVERIFY(!QFileInfo::exists(pluginDir + QStringLiteral("/request.json")));

        AppSettings::instance()->setSpeechProvider(QStringLiteral("voice"));
        lookup.speakWord(QStringLiteral("hola"), QStringLiteral("es-MX"));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(pluginDir + QStringLiteral("/request.json")), 10000);
        QTest::qWait(300);
        QVERIFY(lookup.speechError().isEmpty());
        QFile request(pluginDir + QStringLiteral("/request.json"));
        QVERIFY(request.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(request.readAll()).contains(QStringLiteral(R"("lang": "es-MX")")));

        QVERIFY(write(pluginDir + QStringLiteral("/main.py"),
                      "import json,os,sys\n"
                      "json.load(sys.stdin)\n"
                      "open(os.path.join(os.getcwd(),'failed.txt'),'w').write('ran')\n"
                      "print('secret-tool exploded',file=sys.stderr)\n"
                      "print(json.dumps({'error':'speak','message':'secret-tool exploded'}))\n"));
        lookup.speakWord(QStringLiteral("gracias"), QStringLiteral("es"));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(pluginDir + QStringLiteral("/failed.txt")), 10000);
        QTRY_VERIFY(lookup.speechError().contains(QStringLiteral("Installed plugins")));
        // The add-on's own words never reach the user.
        QVERIFY(!lookup.speechError().contains(QStringLiteral("secret-tool")));
        AppSettings::instance()->setSpeechProvider(QStringLiteral("system"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    // Issue #177: Word List pages/filters/counts in SQL and a batch of
    // answers reloads once, with 250 words (pages of 100).
    void practiceLibraryPagingCountsAndBatch()
    {
        WordStore *store = WordStore::instance();
        QList<qint64> ids;
        for (int i = 0; i < 250; ++i) {
            const QString word = QStringLiteral("page%1").arg(i, 3, 10, QLatin1Char('0'));
            const QStringList cues{QString(), QString(), QStringLiteral("the %1 cue").arg(word), QString(), QString()};
            const qint64 id = store->save(word, cues, QStringLiteral("meaning %1").arg(i), {});
            QVERIFY(id >= 0);
            ids << id;
        }
        LearningGame game;
        game.setRange(QStringLiteral("all"));
        QCOMPARE(game.totalSaved(), 250);
        QCOMPARE(game.allSavedCount(), 250);
        QCOMPARE(game.countNew(), 250);
        QCOMPARE(game.library().size(), 100); // first page only
        QCOMPARE(game.libraryTotal(QString(), QStringLiteral("all")), 250);
        QCOMPARE(game.libraryPage(QString(), QStringLiteral("all"), QStringLiteral("saved"), 100, 100).size(), 100);
        QCOMPARE(game.libraryPage(QString(), QStringLiteral("all"), QStringLiteral("saved"), 200, 100).size(), 50);
        // Newest first, and word sort/search/status run in SQL.
        QCOMPARE(game.library().first().toMap().value(QStringLiteral("word")).toString(), QStringLiteral("page249"));
        QCOMPARE(game.libraryPage(QString(), QStringLiteral("all"), QStringLiteral("word"), 0, 1)
                     .first()
                     .toMap()
                     .value(QStringLiteral("word"))
                     .toString(),
                 QStringLiteral("page000"));
        QCOMPARE(game.libraryTotal(QStringLiteral("page24"), QStringLiteral("all")), 10);
        QCOMPARE(game.libraryIds(QStringLiteral("page24"), QStringLiteral("all"), QStringLiteral("saved")).size(), 10);
        QCOMPARE(game.savedTimes().size(), 250);

        // Four answers in one batch: one wordsChanged, counts follow.
        QSignalSpy changed(store, &WordStore::wordsChanged);
        store->beginBatch();
        for (int i = 0; i < 4; ++i)
            QVERIFY(store->recordResult(ids.at(i), i < 3));
        QCOMPARE(changed.count(), 0);
        store->endBatch();
        QCOMPARE(changed.count(), 1);
        QCOMPARE(game.countLearning(), 3);
        QCOMPARE(game.countNew(), 247);
        QCOMPARE(game.libraryTotal(QString(), QStringLiteral("learning")), 3);
        QCOMPARE(game.libraryTotal(QString(), QStringLiteral("weak")), 1);
        QCOMPARE(game.libraryPage(QString(), QStringLiteral("weak"), QStringLiteral("saved"), 0, 10)
                     .first()
                     .toMap()
                     .value(QStringLiteral("word"))
                     .toString(),
                 QStringLiteral("page003"));
        QCOMPARE(game.libraryRow(ids.at(7)).value(QStringLiteral("word")).toString(), QStringLiteral("page007"));
        QVERIFY(game.libraryRow(999999).isEmpty());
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

    // Issue #200: when Pro ends, Local backup pauses, but saved words stay
    // core. Save/load of a words file must still work with no backup add-on.
    void freeWordFileSaveLoadWhenProEnded()
    {
        WordStore *store = WordStore::instance();
        const QStringList cues{QString(), QString(), QStringLiteral("hola amigo"), QString(), QString()};
        QVERIFY(store->save(QStringLiteral("hola"), cues, QStringLiteral("hello"), {}, {}, {}, QStringLiteral("es")) >=
                0);

        ProService::instance()->setActiveForTesting(false, true);
        QVERIFY(ProService::instance()->expired());
        QVERIFY(!Plugins::instance()->backupAvailable());

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("my-words.sqlite"));
        QString error;
        QVERIFY2(store->saveWordsToFile(path, &error), qPrintable(error));
        QVERIFY(QFileInfo::exists(path));

        QCOMPARE(store->deleteWords(store->allIds(QString())), 1);
        QCOMPARE(store->countInRange(QStringLiteral("all")), 0);

        int added = 0;
        QVERIFY2(store->loadWordsFromFile(path, &added, &error), qPrintable(error));
        QCOMPARE(added, 1);
        QCOMPARE(store->countInRange(QStringLiteral("all")), 1);
        QCOMPARE(store->rowsInRange(QStringLiteral("all")).first().word, QStringLiteral("hola"));
        QCOMPARE(store->rowsInRange(QStringLiteral("all")).first().language, QStringLiteral("es"));

        // Load merges: a word already on this computer is kept.
        QVERIFY(store->save(QStringLiteral("local"), cues, QStringLiteral("here"), {}) >= 0);
        QVERIFY2(store->loadWordsFromFile(path, &added, &error), qPrintable(error));
        QCOMPARE(store->countInRange(QStringLiteral("all")), 2);

        // A file that is not a LangPlayer words file fails plainly and keeps
        // the words already saved.
        const QString junk = dir.filePath(QStringLiteral("not-words.txt"));
        {
            QFile file(junk);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("not a word file");
        }
        QVERIFY(!store->loadWordsFromFile(junk, &added, &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(store->countInRange(QStringLiteral("all")), 2);

        // An earlier Local backup export is a .tar; loading it still brings
        // the words back after Pro has ended.
        QFile snap(path);
        QVERIFY(snap.open(QIODevice::ReadOnly));
        const QByteArray dbBytes = snap.readAll();
        snap.close();
        const QString tarPath = dir.filePath(QStringLiteral("old-backup.tar"));
        QVERIFY2(Archive::writeTar(tarPath, {{QStringLiteral("words.sqlite"), dbBytes}}, &error), qPrintable(error));
        QCOMPARE(store->deleteWords(store->allIds(QString())), 2);
        QVERIFY2(store->loadWordsFromFile(tarPath, &added, &error), qPrintable(error));
        QCOMPARE(added, 1);
        QCOMPARE(store->rowsInRange(QStringLiteral("all")).first().word, QStringLiteral("hola"));

        // A backup-shaped .tar without a words database inside fails
        // plainly and keeps the words already saved.
        const QString emptyTarPath = dir.filePath(QStringLiteral("no-words.tar"));
        QVERIFY2(Archive::writeTar(emptyTarPath, {{QStringLiteral("settings.json"), QByteArray("{}")}}, &error),
                 qPrintable(error));
        QVERIFY(!store->loadWordsFromFile(emptyTarPath, &added, &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(store->countInRange(QStringLiteral("all")), 1);

        // The live words database itself is never a save/load target:
        // saving over it would delete the file the app has open.
        QVERIFY(!store->saveWordsToFile(AppPaths::wordsDatabasePath(), &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!store->loadWordsFromFile(AppPaths::wordsDatabasePath(), &added, &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(store->countInRange(QStringLiteral("all")), 1);
        QCOMPARE(store->rowsInRange(QStringLiteral("all")).first().word, QStringLiteral("hola"));

        ProService::instance()->setActiveForTesting(true);
    }

    // Stage 3: copied support details carry no private data.
    void supportDetailsHidePrivateData()
    {
        const QString dirty = QStringLiteral(
            "Could not open https://www.youtube.com/watch?v=abc123 for palash@example.com "
            "api_key=SECRETVALUE123 in /home/palash/Videos/movie.mkv token: abcdefghijklmnopqrstuvwxyz0123456789");
        const QString clean = SupportLog::redact(dirty);
        QVERIFY2(!clean.contains(QStringLiteral("youtube")), qPrintable(clean));
        QVERIFY2(!clean.contains(QStringLiteral("palash@example.com")), qPrintable(clean));
        QVERIFY2(!clean.contains(QStringLiteral("SECRETVALUE123")), qPrintable(clean));
        QVERIFY2(!clean.contains(QStringLiteral("movie.mkv")), qPrintable(clean));
        QVERIFY2(!clean.contains(QStringLiteral("/home/palash")), qPrintable(clean));
        QVERIFY2(!clean.contains(QStringLiteral("abcdefghijklmnopqrstuvwxyz")), qPrintable(clean));
        SupportLog::instance()->add(dirty);
        const QString details = SupportLog::instance()->details();
        QVERIFY(details.contains(QStringLiteral("LangPlayer")));
        QVERIFY(details.contains(QStringLiteral("Add-ons:")));
        QVERIFY(!details.contains(QStringLiteral("youtube.com")));
        QVERIFY(!details.contains(QStringLiteral("palash@example.com")));
        QVERIFY(!details.contains(QStringLiteral("movie.mkv")));
    }
};

QTEST_GUILESS_MAIN(TestWords)
#include "tst_words.moc"
