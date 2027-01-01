// Two-of-a-type contract tests (#238): every add-on type must work
// with two installed providers, a preferred choice, and plain
// fallback when the preferred one goes away. Fixture add-ons only.
#include "appsettings.h"
#include "backup.h"
#include "envgate.h"
#include "languages.h"
#include "plugins.h"
#include "proservice.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

namespace {

bool writeFile(const QString &path, const QByteArray &contents)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

const char *kScript = R"PY(
import json, sys
raw = sys.stdin.read()
try:
    req = json.loads(raw) if raw.strip() else {}
except Exception:
    req = {}
action = req.get("action", "")
if action == "status":
    print(json.dumps({"ok": True, "languages": [
        {"code": "en", "name": "English", "downloaded": True, "sizeBytes": 10},
        {"code": "bn", "name": "Bangla", "downloaded": False, "sizeBytes": 20}]}))
elif action == "feeds":
    print(json.dumps({"ok": True, "feeds": [{"id": "custom", "name": "Feed"}]}))
elif action == "options":
    print(json.dumps({"ok": True, "options": [{"value": "a", "label": "A"}, {"value": "b", "label": "B"}]}))
else:
    print(json.dumps({"ok": True, "text": "ok", "entries": [], "results": []}))
)PY";

QJsonObject publishedManifest(const QString &file)
{
    QFile source(QStringLiteral(LANGPLAYER_ADDON_MANIFESTS_DIR "/") + file);
    return source.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(source.readAll()).object() : QJsonObject{};
}

void writePlugin(const QString &root, const QJsonObject &manifest)
{
    const QString id = manifest.value(QStringLiteral("id")).toString();
    const QString dir = QDir(root).filePath(id);
    writeFile(QDir(dir).filePath(QStringLiteral("plugin.json")),
              QJsonDocument(manifest).toJson(QJsonDocument::Compact));
    if (manifest.contains(QStringLiteral("entry"))) {
        const QString entryFile =
            manifest.value(QStringLiteral("entry")).toObject().value(QStringLiteral("file")).toString();
        writeFile(QDir(dir).filePath(entryFile.isEmpty() ? QStringLiteral("main.py") : entryFile), kScript);
    }
    // Signed-install marker: fixtures stand in for Pro installs.
    writeFile(QDir(dir).filePath(QStringLiteral(".langplayer-signed.json")), "{}");
}

QJsonObject manifest(const QString &id, const QString &name, const QString &type)
{
    return QJsonObject{{QStringLiteral("id"), id},
                       {QStringLiteral("name"), name},
                       {QStringLiteral("version"), QStringLiteral("1.0.0")},
                       {QStringLiteral("apiVersion"), 1},
                       {QStringLiteral("type"), type},
                       {QStringLiteral("entry"), QJsonObject{{QStringLiteral("type"), QStringLiteral("python")},
                                                             {QStringLiteral("file"), QStringLiteral("main.py")}}}};
}

QStringList ids(const QList<Plugins::Plugin> &plugins)
{
    QStringList out;
    for (const Plugins::Plugin &p : plugins)
        out << p.id;
    return out;
}

} // namespace

class TestPluggable : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QString m_root;

    void installFixtures()
    {
        m_root = m_dir.filePath(QStringLiteral("plugins"));
        const QStringList types = {QStringLiteral("speech"),          QStringLiteral("voice"),
                                   QStringLiteral("translate"),       QStringLiteral("context"),
                                   QStringLiteral("ai-tutor"),        QStringLiteral("dictionary"),
                                   QStringLiteral("subtitle-search"), QStringLiteral("podcast"),
                                   QStringLiteral("backup"),          QStringLiteral("theme")};
        for (const QString &type : types) {
            for (const QString &suffix : {QStringLiteral("one"), QStringLiteral("two")}) {
                QJsonObject m = manifest(type + u'-' + suffix, type + u' ' + suffix, type);
                if (type == QStringLiteral("speech")) {
                    m.insert(QStringLiteral("entry"),
                             QJsonObject{{QStringLiteral("type"), QStringLiteral("executable")},
                                         {QStringLiteral("file"), QStringLiteral("speech-helper.exe")}});
                    m.insert(QStringLiteral("speechEngine"),
                             suffix == QStringLiteral("one") ? QStringLiteral("whisper") : QStringLiteral("tinyasr"));
                    m.insert(QStringLiteral("sessionMode"),
                             suffix == QStringLiteral("one") ? QStringLiteral("chunk") : QStringLiteral("session"));
                }
                if (type == QStringLiteral("translate") || type == QStringLiteral("dictionary") ||
                    type == QStringLiteral("voice"))
                    m.insert(QStringLiteral("languages"), suffix == QStringLiteral("one")
                                                              ? QJsonArray{QStringLiteral("en"), QStringLiteral("bn")}
                                                              : QJsonArray{QStringLiteral("en")});
                if (type == QStringLiteral("ai-tutor"))
                    m.insert(QStringLiteral("modes"),
                             QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("chat")},
                                                    {QStringLiteral("label"), QStringLiteral("Chat")}}});
                if (type == QStringLiteral("backup"))
                    m.insert(QStringLiteral("auth"),
                             suffix == QStringLiteral("one") ? QStringLiteral("google") : QStringLiteral("webdav"));
                if (type == QStringLiteral("theme")) {
                    m.remove(QStringLiteral("entry"));
                    m.insert(QStringLiteral("theme"),
                             QJsonObject{{QStringLiteral("variants"),
                                          QJsonArray{QJsonObject{
                                              {QStringLiteral("id"), QStringLiteral("dark")},
                                              {QStringLiteral("label"), QStringLiteral("Dark")},
                                              {QStringLiteral("mode"), QStringLiteral("dark")},
                                              {QStringLiteral("colors"),
                                               QJsonObject{{QStringLiteral("bg"), QStringLiteral("#111111")},
                                                           {QStringLiteral("panel"), QStringLiteral("#222222")},
                                                           {QStringLiteral("text"), QStringLiteral("#ffffff")}}}}}}});
                }
                writePlugin(m_root, m);
            }
        }
        for (const QString &suffix : {QStringLiteral("one"), QStringLiteral("two")}) {
            QJsonObject source = manifest(QStringLiteral("source-") + suffix, QStringLiteral("Source ") + suffix,
                                          QStringLiteral("source"));
            source.insert(QStringLiteral("hosts"), QJsonArray{QStringLiteral("example.com")});
            writePlugin(m_root, source);
            QJsonObject game = manifest(QStringLiteral("game-") + suffix, QStringLiteral("Game ") + suffix,
                                        QStringLiteral("word-game"));
            game.insert(QStringLiteral("game"), QJsonObject{{QStringLiteral("kind"), QStringLiteral("match")}});
            writePlugin(m_root, game);
        }
        QJsonObject unknown =
            manifest(QStringLiteral("mystery-one"), QStringLiteral("Mystery"), QStringLiteral("mystery-kind"));
        unknown.insert(QStringLiteral("category"), QStringLiteral("other"));
        writePlugin(m_root, unknown);
    }

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("LangPlayer"));
        QCoreApplication::setApplicationName(QStringLiteral("LangPlayerTestPluggable"));
        QStandardPaths::setTestModeEnabled(true);
        QSettings().clear();
        installFixtures();
        qputenv("LANGPLAYER_PLUGIN_DIR", m_root.toUtf8());
        ProService::instance()->setActiveForTesting(true);
        Plugins::instance()->refresh();
    }

    void cleanupTestCase()
    {
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        ProService::instance()->clearForTesting();
    }

    void twoOfEveryTypePreferredAndFallback()
    {
        Plugins *plugins = Plugins::instance();
        const QStringList types = {QStringLiteral("speech"),          QStringLiteral("voice"),
                                   QStringLiteral("translate"),       QStringLiteral("context"),
                                   QStringLiteral("ai-tutor"),        QStringLiteral("dictionary"),
                                   QStringLiteral("subtitle-search"), QStringLiteral("podcast"),
                                   QStringLiteral("backup"),          QStringLiteral("theme")};
        for (const QString &type : types) {
            QVERIFY2(ids(plugins->providersFor(type)).size() == 2,
                     qPrintable(type + QStringLiteral(": ") + ids(plugins->providersFor(type)).join(u',')));
            plugins->setPreferredProvider(type, type + QStringLiteral("-two"));
            QCOMPARE(plugins->providersFor(type).first().id, type + QStringLiteral("-two"));
            // Preferred removed from choice: automatic returns.
            plugins->setPreferredProvider(type, QString());
            QCOMPARE(plugins->providersFor(type).size(), 2);
        }
        // Source per host, games per kind.
        QCOMPARE(ids(plugins->providersFor(QStringLiteral("source:example.com"))).size(), 2);
        plugins->setPreferredProvider(QStringLiteral("source:example.com"), QStringLiteral("source-two"));
        QCOMPARE(plugins->providersFor(QStringLiteral("source:example.com")).first().id, QStringLiteral("source-two"));
        QVERIFY(plugins->providersFor(QStringLiteral("source:other.example")).isEmpty());
        QCOMPARE(ids(plugins->providersFor(QStringLiteral("word-game:match"))).size(), 2);
        plugins->setPreferredProvider(QStringLiteral("word-game:match"), QStringLiteral("game-two"));
        QCOMPARE(plugins->providersFor(QStringLiteral("word-game:match")).first().id, QStringLiteral("game-two"));
        // Language routing: only provider one claims bn.
        QCOMPARE(ids(plugins->providersFor(QStringLiteral("translate:en>bn"))),
                 QStringList{QStringLiteral("translate-one")});
        QCOMPARE(ids(plugins->providersFor(QStringLiteral("dictionary:en>bn"))),
                 QStringList{QStringLiteral("dictionary-one")});
        // Picker groups cover every type with manifest names.
        const QVariantList groups = plugins->providerGroups();
        QVERIFY(groups.size() >= 12);
        bool sawSource = false;
        bool sawGame = false;
        for (const QVariant &value : groups) {
            const QVariantMap group = value.toMap();
            sawSource = sawSource ||
                        group.value(QStringLiteral("capability")).toString() == QStringLiteral("source:example.com");
            sawGame =
                sawGame || group.value(QStringLiteral("capability")).toString() == QStringLiteral("word-game:match");
        }
        QVERIFY(sawSource);
        QVERIFY(sawGame);
        // Preference persists in settings.
        QCOMPARE(AppSettings::instance()->preferredProvider(QStringLiteral("source:example.com")),
                 QStringLiteral("source-two"));
    }

    void proPauseAppliesToBothProviders()
    {
        ProService::instance()->setActiveForTesting(false);
        QVERIFY(Plugins::instance()->providersFor(QStringLiteral("translate")).isEmpty());
        QVERIFY(Plugins::instance()->providerGroups().isEmpty());
        ProService::instance()->setActiveForTesting(true);
        QCOMPARE(Plugins::instance()->providersFor(QStringLiteral("translate")).size(), 2);
    }

    void speechTwoEngines()
    {
        const auto speech = Plugins::instance()->speechPlugins();
        QCOMPARE(speech.size(), 2);
        QCOMPARE(speech.at(0).sessionMode, QStringLiteral("chunk"));
        QCOMPARE(speech.at(1).sessionMode, QStringLiteral("session"));
    }

    void unknownTypeIsNotVideo()
    {
        QCOMPARE(Plugins::categoryOf(QStringLiteral("mystery-kind"), QString(), QString()), QStringLiteral("other"));
        QCOMPARE(Plugins::categoryOf(QStringLiteral("dictionary-pack"), QString(), QString()),
                 QStringLiteral("dictionary"));
        QCOMPARE(Plugins::categoryOf(QStringLiteral("source"), QString(), QString()), QStringLiteral("video"));
        bool found = false;
        for (const QVariant &value : Plugins::instance()->plugins()) {
            const QVariantMap row = value.toMap();
            if (row.value(QStringLiteral("id")).toString() == QStringLiteral("mystery-one")) {
                found = true;
                QCOMPARE(row.value(QStringLiteral("category")).toString(), QStringLiteral("other"));
            }
        }
        QVERIFY(found);
    }

    void installPolicy()
    {
        QVERIFY(!Plugins::unsignedMayRun(true, true));
        QVERIFY(!Plugins::unsignedMayRun(true, false));
        QVERIFY(Plugins::unsignedMayRun(false, false));
    }

    void settingsSchemaV2AndSecretMasking()
    {
        const QJsonObject number{{QStringLiteral("key"), QStringLiteral("n")},
                                 {QStringLiteral("type"), QStringLiteral("number")},
                                 {QStringLiteral("min"), 1},
                                 {QStringLiteral("max"), 10}};
        QCOMPARE(Plugins::validatedSettingValue(number, 99).toInt(), 10);
        const QJsonObject url{{QStringLiteral("key"), QStringLiteral("u")},
                              {QStringLiteral("type"), QStringLiteral("url")}};
        QVERIFY(!Plugins::validatedSettingValue(url, QStringLiteral("javascript:alert(1)")).isValid());
        QVERIFY(!Plugins::validatedSettingValue(url, QStringLiteral("https://example.com")).toString().isEmpty());
        const QJsonObject required{{QStringLiteral("key"), QStringLiteral("t")},
                                   {QStringLiteral("type"), QStringLiteral("text")},
                                   {QStringLiteral("required"), true}};
        QVERIFY(!Plugins::validatedSettingValue(required, QString()).isValid());
        const QJsonObject pattern{{QStringLiteral("key"), QStringLiteral("p")},
                                  {QStringLiteral("type"), QStringLiteral("text")},
                                  {QStringLiteral("pattern"), QStringLiteral("[a-z]+")}};
        QVERIFY(!Plugins::validatedSettingValue(pattern, QStringLiteral("abc1")).isValid());
        QCOMPARE(Plugins::validatedSettingValue(pattern, QStringLiteral("abc")).toString(), QStringLiteral("abc"));
    }

    void modelCatalogueValidation()
    {
        const QJsonArray good{QJsonObject{{QStringLiteral("id"), QStringLiteral("m1")},
                                          {QStringLiteral("label"), QStringLiteral("Model")},
                                          {QStringLiteral("file"), QStringLiteral("m.bin")},
                                          {QStringLiteral("url"), QStringLiteral("https://example.com/m.bin")},
                                          {QStringLiteral("sha256"), QString(64, u'a')},
                                          {QStringLiteral("sizeBytes"), 123}}};
        QCOMPARE(Plugins::validatedModelCatalogue(good).size(), 1);
        QJsonArray bad = good;
        QJsonObject row = bad.at(0).toObject();
        row.insert(QStringLiteral("url"), QStringLiteral("http://example.com/m.bin"));
        bad[0] = row;
        QVERIFY(Plugins::validatedModelCatalogue(bad).isEmpty());
        row.insert(QStringLiteral("url"), QStringLiteral("https://example.com/m.bin"));
        row.insert(QStringLiteral("file"), QStringLiteral("../m.bin"));
        bad[0] = row;
        QVERIFY(Plugins::validatedModelCatalogue(bad).isEmpty());
    }

    // Issue #253: the published manifests, not a hand-written copy.
    void publishedManifestWords()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QJsonObject piper = publishedManifest(QStringLiteral("piper-1.1.1.json"));
        QCOMPARE(piper.value(QStringLiteral("version")).toString(), QStringLiteral("1.1.1"));
        writePlugin(dir.path(), piper);
        // Another voice add-on, with the object form of capabilities.
        QJsonObject studio = manifest(QStringLiteral("studio"), QStringLiteral("Studio"), QStringLiteral("voice"));
        studio.insert(QStringLiteral("capabilities"), QJsonObject{{QStringLiteral("voice-catalogue"), true},
                                                                  {QStringLiteral("downloadableVoices"), true},
                                                                  {QStringLiteral("model-catalogue"), false}});
        writePlugin(dir.path(), studio);
        QJsonObject speakOnly =
            manifest(QStringLiteral("speak-only"), QStringLiteral("Speak only"), QStringLiteral("voice"));
        speakOnly.insert(QStringLiteral("capabilities"), QJsonArray{QStringLiteral("voice-speak")});
        writePlugin(dir.path(), speakOnly);
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins::instance()->refresh();
        QHash<QString, QVariantMap> rows;
        for (const QVariant &value : Plugins::instance()->plugins())
            rows.insert(value.toMap().value(QStringLiteral("id")).toString(), value.toMap());
        qputenv("LANGPLAYER_PLUGIN_DIR", m_root.toUtf8());
        Plugins::instance()->refresh();

        const auto caps = [&](const char *id) {
            return rows.value(QString::fromLatin1(id)).value(QStringLiteral("capabilities")).toStringList();
        };
        QCOMPARE(caps("piper"), (QStringList{QStringLiteral("voice-speak"), QStringLiteral("downloadableVoices"),
                                             QStringLiteral("downloadableModels"), QStringLiteral("offline")}));
        QCOMPARE(caps("studio"), QStringList{QStringLiteral("downloadableVoices")});
        QCOMPARE(caps("speak-only"), QStringList{QStringLiteral("voice-speak")});
        // The same voices are also listed as models, without a download
        // address: core must not show every language twice.
        QVERIFY(rows.value(QStringLiteral("piper")).value(QStringLiteral("modelCatalogue")).toList().isEmpty());
    }

    void modelCatalogueObjectForm()
    {
        const QJsonValue published =
            publishedManifest(QStringLiteral("whisper-1.0.2.json")).value(QStringLiteral("modelCatalogue"));
        QVERIFY(published.isObject());
        const QJsonArray models = Plugins::validatedModelCatalogue(published);
        QCOMPARE(models.size(), 4);
        QCOMPARE(models.at(1).toObject().value(QStringLiteral("id")).toString(), QStringLiteral("base"));
        // Published as "size"; a lost size makes every download fail
        // its check.
        QCOMPARE(models.at(1).toObject().value(QStringLiteral("sizeBytes")).toInteger(), qint64(59707625));
        QVERIFY(Plugins::validatedModelCatalogue(QJsonObject{}).isEmpty());
        QVERIFY(Plugins::validatedModelCatalogue(QStringLiteral("models.json")).isEmpty());
    }

    void languagesDataDriven()
    {
        QVERIFY(Languages::model().size() > 100);
        QVERIFY(Languages::indexOf(QStringLiteral("pt-BR")) >= 0);
        QVERIFY(Languages::indexOf(QStringLiteral("zh-Hans")) >= 0);
        QVERIFY(Languages::sameLanguage(QStringLiteral("pt-BR"), QStringLiteral("pt")));
        QVERIFY(!Languages::displayName(QStringLiteral("pt-BR")).isEmpty());
    }

    void pricesFromServerWithFallback()
    {
        const QJsonObject account{
            {QStringLiteral("pricing"),
             QJsonObject{
                 {QStringLiteral("monthly"), QJsonObject{{QStringLiteral("display"), QStringLiteral("$4")}}},
                 {QStringLiteral("yearly"),
                  QJsonObject{{QStringLiteral("amount"), 36}, {QStringLiteral("currency"), QStringLiteral("USD")}}}}}};
        QCOMPARE(ProService::priceTextFrom(account, QStringLiteral("monthly"), QStringLiteral("$3")),
                 QStringLiteral("$4"));
        QCOMPARE(ProService::priceTextFrom(account, QStringLiteral("yearly"), QStringLiteral("$24")),
                 QStringLiteral("$36"));
        QCOMPARE(ProService::priceTextFrom({}, QStringLiteral("monthly"), QStringLiteral("$3")), QStringLiteral("$3"));
        const QJsonObject hostile{
            {QStringLiteral("pricing"),
             QJsonObject{{QStringLiteral("monthly"), QStringLiteral("<script>alert(1)</script>")}}}};
        QCOMPARE(ProService::priceTextFrom(hostile, QStringLiteral("monthly"), QStringLiteral("$3")),
                 QStringLiteral("$3"));
    }

    void envGateDevBuild()
    {
        // Production gating is compile-time; in this dev build the
        // override is readable, and productionBuild() is false.
        QVERIFY(!EnvGate::productionBuild());
        qputenv("LANGPLAYER_TEST_GATE", "1");
        QCOMPARE(EnvGate::devEnv("LANGPLAYER_TEST_GATE"), QStringLiteral("1"));
        qunsetenv("LANGPLAYER_TEST_GATE");
    }

    void backupSectionsPerProvider()
    {
        const QVariantList sections = BackupService::instance()->sections();
        QCOMPARE(sections.size(), 2);
        QCOMPARE(sections.at(0).toMap().value(QStringLiteral("authProvider")).toString(), QStringLiteral("google"));
        QCOMPARE(sections.at(1).toMap().value(QStringLiteral("authProvider")).toString(), QStringLiteral("webdav"));
    }
};

QTEST_MAIN(TestPluggable)
#include "tst_pluggable.moc"
