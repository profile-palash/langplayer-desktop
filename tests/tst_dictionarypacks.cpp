#include "dictionarypacks.h"
#include "proservice.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>
// Builds a pack folder + a stored (uncompressed) zip in-test, installs it, looks a word up.
static QByteArray storedZip(const QList<QPair<QString, QByteArray>> &files)
{
    QByteArray out;
    auto le16 = [&](quint16 v) {
        out.append(char(v & 255));
        out.append(char(v >> 8));
    };
    auto le32 = [&](quint32 v) {
        le16(quint16(v));
        le16(quint16(v >> 16));
    };
    for (auto &f : files) {
        le32(0x04034b50);
        le16(20);
        le16(0);
        le16(0);
        le16(0);
        le16(0);
        le32(0);
        le32(f.second.size());
        le32(f.second.size());
        le16(f.first.size());
        le16(0);
        out += f.first.toUtf8();
        out += f.second;
    }
    return out;
}
class TestDictionaryPacks : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase() { ProService::instance()->setActiveForTesting(true); }
    void installLookupRemove();
    void bilingualPackPreferredForNativeLanguage();
    void rejectsCode();
    void versionCompare();
};
void TestDictionaryPacks::installLookupRemove()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    qputenv("LANGPLAYER_DICTIONARY_PACK_DIR", tmp.path().toUtf8());
    // dictionary.db fixture
    QString dbPath = tmp.path() + "/dictionary.db";
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", "fixture");
        db.setDatabaseName(dbPath);
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec("CREATE TABLE entries(word TEXT PRIMARY KEY,phonetic TEXT,entries_json TEXT)"));
        q.prepare("INSERT INTO entries VALUES(?,?,?)");
        q.addBindValue("hola");
        q.addBindValue("ˈola");
        q.addBindValue("[{\"pos\":\"interjection\",\"defs\":[\"hello\"],\"examples\":[\"¡Hola!\"]}]");
        QVERIFY(q.exec());
        db.close();
    }
    QSqlDatabase::removeDatabase("fixture");
    QFile dbFile(dbPath);
    QVERIFY(dbFile.open(QIODevice::ReadOnly));
    QByteArray dbBytes = dbFile.readAll();
    QJsonObject m{{"apiVersion", 1},
                  {"id", "es-test"},
                  {"name", "Spanish test"},
                  {"language", "es"},
                  {"version", "1.0.0"},
                  {"license", "CC BY-SA 4.0"},
                  {"attribution", "Wiktionary contributors, CC BY-SA 4.0"},
                  {"entryCount", 1}};
    QByteArray zip = storedZip({{"pack.json", QJsonDocument(m).toJson()},
                                {"dictionary.db", dbBytes},
                                {"ATTRIBUTION.md", "Wiktionary CC BY-SA"}});
    QString packPath = tmp.path() + "/es.lpdpack";
    QFile pf(packPath);
    QVERIFY(pf.open(QIODevice::WriteOnly));
    pf.write(zip);
    pf.close();
    DictionaryPacks packs(nullptr);
    QVERIFY(packs.installFromFileForTesting(QUrl::fromLocalFile(packPath)));
    QCOMPARE(packs.packs().size(), 1);
    auto r = packs.lookup("¡Hola!", "es");
    QVERIFY(r.found());
    // Issue #176: the pack connection stays open between lookups and
    // closes when the pack goes away, so its folder can be deleted.
    const auto packConnections = [] {
        QStringList names;
        for (const QString &name : QSqlDatabase::connectionNames())
            if (name.startsWith(QStringLiteral("dictpack-es-test")))
                names << name;
        return names;
    };
    QCOMPARE(packConnections().size(), 1);
    QVERIFY(packs.lookup("hola", "es").found());
    QCOMPARE(packConnections().size(), 1);
    QCOMPARE(r.entries.first().definitions.first(), QString("hello"));
    QCOMPARE(r.phonetic, QString("ˈola"));
    QVERIFY(!packs.lookup("hola", "fr").found());
    QVERIFY(!packs.lookup("adios", "es").found());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.path());
    packs.setEnabled("es-test", false);
    QCOMPARE(packs.packs().first().toMap().value("enabled").toBool(), false);
    QVERIFY(!packs.lookup("hola", "es").found());
    packs.setEnabled("es-test", true);
    QVERIFY(packs.lookup("hola", "es").found());
    packs.removePack("es-test");
    QCOMPARE(packs.packs().size(), 0);
    QCOMPARE(packConnections().size(), 0);
    QVERIFY(!QDir(tmp.path() + "/es-test").exists());
}

static bool installFixturePack(DictionaryPacks &packs, const QString &dir, const QString &id, const QString &language,
                               const QString &definitionLanguage, const QString &word, const QString &definition)
{
    QString dbPath = dir + "/" + id + ".db";
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", "fixture-" + id);
        db.setDatabaseName(dbPath);
        if (!db.open())
            return false;
        QSqlQuery q(db);
        q.exec("CREATE TABLE entries(word TEXT PRIMARY KEY,phonetic TEXT,entries_json TEXT)");
        q.prepare("INSERT INTO entries VALUES(?,?,?)");
        q.addBindValue(word);
        q.addBindValue("");
        q.addBindValue(QStringLiteral("[{\"pos\":\"noun\",\"defs\":[\"%1\"],\"examples\":[\"\"]}]").arg(definition));
        if (!q.exec())
            return false;
        db.close();
    }
    QSqlDatabase::removeDatabase("fixture-" + id);
    QFile dbFile(dbPath);
    if (!dbFile.open(QIODevice::ReadOnly))
        return false;
    QJsonObject m{{"apiVersion", 1},
                  {"id", id},
                  {"name", id + " test"},
                  {"language", language},
                  {"version", "1.0.0"},
                  {"license", "CC BY-SA 4.0"},
                  {"attribution", "Wiktionary contributors, CC BY-SA 4.0"},
                  {"entryCount", 1}};
    if (!definitionLanguage.isEmpty())
        m["definitionLanguage"] = definitionLanguage;
    QByteArray zip = storedZip({{"pack.json", QJsonDocument(m).toJson()},
                                {"dictionary.db", dbFile.readAll()},
                                {"ATTRIBUTION.md", "Wiktionary CC BY-SA"}});
    QString packPath = dir + "/" + id + ".lpdpack";
    QFile pf(packPath);
    if (!pf.open(QIODevice::WriteOnly))
        return false;
    pf.write(zip);
    pf.close();
    return packs.installFromFileForTesting(QUrl::fromLocalFile(packPath));
}
void TestDictionaryPacks::bilingualPackPreferredForNativeLanguage()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    qputenv("LANGPLAYER_DICTIONARY_PACK_DIR", (tmp.path() + "/packs").toUtf8());
    DictionaryPacks packs(nullptr);
    QVERIFY(installFixturePack(packs, tmp.path(), "en", "en", "", "book", "a written work"));
    QVERIFY(installFixturePack(packs, tmp.path(), "en-bn", "en", "bn", "book", QString::fromUtf8("বই")));
    // Study English, own language Bangla: Bangla meanings win.
    auto bn = packs.lookup("book", "en", "bn");
    QVERIFY(bn.found());
    QCOMPARE(bn.entries.first().definitions.first(), QString::fromUtf8("বই"));
    QCOMPARE(packs.meaning("book", "en", "bn"), QString::fromUtf8("বই"));
    // Another own language keeps the English pack first.
    auto es = packs.lookup("book", "en", "es");
    QVERIFY(es.found());
    QCOMPARE(es.entries.first().definitions.first(), QString("a written work"));
    // No pack for the study language stays a plain miss.
    QVERIFY(!packs.lookup("book", "fr", "bn").found());
}
void TestDictionaryPacks::rejectsCode()
{
    QTemporaryDir tmp;
    qputenv("LANGPLAYER_DICTIONARY_PACK_DIR", tmp.path().toUtf8());
    QJsonObject m{{"apiVersion", 1},    {"id", "evil"},     {"name", "Evil"},    {"language", "en"},
                  {"version", "1.0.0"}, {"license", "MIT"}, {"attribution", "x"}};
    QByteArray zip = storedZip({{"pack.json", QJsonDocument(m).toJson()},
                                {"dictionary.db", "x"},
                                {"ATTRIBUTION.md", "x"},
                                {"run.py", "print(1)"}});
    QString p = tmp.path() + "/evil.lpdpack";
    QFile f(p);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(zip);
    f.close();
    DictionaryPacks packs(nullptr);
    QVERIFY(!packs.installFromFileForTesting(QUrl::fromLocalFile(p)));
    QCOMPARE(packs.packs().size(), 0);
}
void TestDictionaryPacks::versionCompare()
{
    QVERIFY(DictionaryPacks::versionNewer("1.0.1", "1.0.0"));
    QVERIFY(!DictionaryPacks::versionNewer("1.0.0", "1.0.0"));
}
QTEST_GUILESS_MAIN(TestDictionaryPacks)
#include "tst_dictionarypacks.moc"
