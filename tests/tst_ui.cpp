#include "addonhosts.h"
#include "appsettings.h"
#include "dictionarypacks.h"
#include "learning.h"
#include "plugins.h"
#include "proservice.h"
#include "session.h"
#include "wordstore.h"

#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFont>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QtQml/QQmlExtensionPlugin>

#include <clocale>
#include <functional>

Q_IMPORT_QML_PLUGIN(LangPlayerPlugin)

// Issue #150 (a free function: moc cannot parse this body inside the
// Q_OBJECT class): theme add-ons are colours and font only. Validation
// drops bad/unreadable colours and unsafe fonts, install refuses
// code/icon files, and choosing, switching variant, updating,
// disabling, or removing a theme applies without restarting.
void themePluginsCheck(QQuickWindow *m_window, const QList<QQmlError> &m_warnings)
{
    Plugins *plugins = Plugins::instance();
    AppSettings *settings = AppSettings::instance();
    const QString defaultFontFamily = QGuiApplication::font().family();
    settings->setThemeMode(QStringLiteral("dark"));
    settings->setActiveThemeId(QString());

    // --- Validation: bad colour, unknown token, low contrast ---
    const QJsonObject mixed = Plugins::validatedTheme(
        QJsonDocument::fromJson(
            R"JSON({"variants":[{"id":"night","label":"Night","mode":"dark","colors":{)JSON"
            R"JSON("bg":"#1a1b26","panel":"#24283b","text":"#c0caf5","muted":"#565f89",)JSON"
            R"JSON("accent":"not-a-colour","translation":"#ff9e64","radius":"99","icon":"evil.svg",)JSON"
            R"JSON("overlayText":"#222222","tooltipBg":"#c0caf5"}}]})JSON")
            .object(),
        QString());
    QVERIFY(!mixed.isEmpty());
    const QJsonObject mixedColors =
        mixed.value(QStringLiteral("variants")).toArray().first().toObject().value(QStringLiteral("colors")).toObject();
    QCOMPARE(mixedColors.value(QStringLiteral("bg")).toString(), QStringLiteral("#1a1b26"));
    QVERIFY(!mixedColors.contains(QStringLiteral("muted")));       // 2.35:1 on panel: falls back
    QVERIFY(!mixedColors.contains(QStringLiteral("accent")));      // malformed: falls back
    QVERIFY(!mixedColors.contains(QStringLiteral("radius")));      // unknown token dropped
    QVERIFY(!mixedColors.contains(QStringLiteral("icon")));        // no icon replacement, ever
    QVERIFY(!mixedColors.contains(QStringLiteral("overlayText"))); // unreadable over video
    QVERIFY(!mixedColors.contains(QStringLiteral("tooltipBg")));   // incomplete pair dropped
    QVERIFY(mixedColors.contains(QStringLiteral("translation")));
    QVERIFY(Plugins::contrastRatio(QStringLiteral("#ffffff"), QStringLiteral("#000000")) > 20.0);
    // Main text unreadable on its own background rejects the variant.
    QVERIFY(
        Plugins::validatedTheme(QJsonDocument::fromJson(R"JSON({"variants":[{"id":"bad","mode":"dark","colors":)JSON"
                                                        R"JSON({"bg":"#1a1b26","text":"#24283b"}}]})JSON")
                                    .object(),
                                QString())
            .isEmpty());
    // A light background declared dark would clash with fallbacks.
    QVERIFY(
        Plugins::validatedTheme(QJsonDocument::fromJson(R"JSON({"variants":[{"id":"bad","mode":"dark","colors":)JSON"
                                                        R"JSON({"bg":"#ffffff","text":"#111111"}}]})JSON")
                                    .object(),
                                QString())
            .isEmpty());

    // --- Glass variant: translucent surfaces, readable composited ---
    const QJsonObject glassTheme = Plugins::validatedTheme(
        QJsonDocument::fromJson(
            R"JSON({"variants":[{"id":"glass","label":"Glass","mode":"dark","glass":true,"colors":{)JSON"
            R"JSON("bg":"#14151f","panel":"#66242a3f","panel2":"#59292e42","activeRow":"#802f3a5c",)JSON"
            R"JSON("text":"#e8ecff","muted":"#b8c2e8","accent":"#8ab4ff","cinemaPill":"#b3242a3f"}}]})JSON")
            .object(),
        QString());
    QVERIFY(!glassTheme.isEmpty());
    const QJsonObject glassVariant = glassTheme.value(QStringLiteral("variants")).toArray().first().toObject();
    QVERIFY(glassVariant.value(QStringLiteral("glass")).toBool());
    QCOMPARE(glassVariant.value(QStringLiteral("colors")).toObject().value(QStringLiteral("panel")).toString(),
             QStringLiteral("#66242a3f"));
    // A surface clearer than 35% alpha, an alpha surface without the
    // glass flag, and a cinema pill unreadable over a white frame are
    // each dropped on their own; the variant itself survives.
    const QJsonObject tooClear = Plugins::validatedTheme(
        QJsonDocument::fromJson(
            R"JSON({"variants":[{"id":"glass","mode":"dark","glass":true,"colors":{)JSON"
            R"JSON("bg":"#14151f","panel":"#24242a3f","text":"#e8ecff","cinemaPill":"#66242a3f"}}]})JSON")
            .object(),
        QString());
    const QJsonObject tooClearColors = tooClear.value(QStringLiteral("variants"))
                                           .toArray()
                                           .first()
                                           .toObject()
                                           .value(QStringLiteral("colors"))
                                           .toObject();
    QVERIFY(!tooClearColors.contains(QStringLiteral("panel")));
    QVERIFY(!tooClearColors.contains(QStringLiteral("cinemaPill")));
    const QJsonObject alphaNoGlass = Plugins::validatedTheme(
        QJsonDocument::fromJson(R"JSON({"variants":[{"id":"night","mode":"dark","colors":)JSON"
                                R"JSON({"bg":"#14151f","panel":"#66242a3f","text":"#e8ecff"}}]})JSON")
            .object(),
        QString());
    QVERIFY(!alphaNoGlass.value(QStringLiteral("variants"))
                 .toArray()
                 .first()
                 .toObject()
                 .value(QStringLiteral("colors"))
                 .toObject()
                 .contains(QStringLiteral("panel")));

    // --- Font path safety: traversal and symlink escape dropped ---
    QTemporaryDir fontDir;
    QVERIFY(fontDir.isValid());
    const QString themeDir = fontDir.filePath(QStringLiteral("theme"));
    QVERIFY(QDir().mkpath(themeDir + QStringLiteral("/fonts")));
    const auto writeFile = [](const QString &path, const QByteArray &bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    QVERIFY(writeFile(fontDir.filePath(QStringLiteral("outside.ttf")),
                      QByteArray("\x00\x01\x00\x00", 4) + QByteArray(2044, 'x')));
    const auto themeWithFont = [](const QString &file) {
        return QJsonObject{
            {QStringLiteral("variants"),
             QJsonArray{QJsonObject{
                 {QStringLiteral("id"), QStringLiteral("night")},
                 {QStringLiteral("mode"), QStringLiteral("dark")},
                 {QStringLiteral("colors"), QJsonObject{{QStringLiteral("bg"), QStringLiteral("#1a1b26")},
                                                        {QStringLiteral("text"), QStringLiteral("#c0caf5")}}}}}},
            {QStringLiteral("font"),
             QJsonObject{{QStringLiteral("family"), QStringLiteral("Fixture")}, {QStringLiteral("file"), file}}}};
    };
    QVERIFY(!Plugins::validatedTheme(themeWithFont(QStringLiteral("../outside.ttf")), themeDir)
                 .contains(QStringLiteral("font")));
    QVERIFY(!Plugins::validatedTheme(themeWithFont(QStringLiteral("fonts/evil.py")), themeDir)
                 .contains(QStringLiteral("font")));
    if (QFile::link(fontDir.filePath(QStringLiteral("outside.ttf")), themeDir + QStringLiteral("/fonts/link.ttf")))
        QVERIFY(!Plugins::validatedTheme(themeWithFont(QStringLiteral("fonts/link.ttf")), themeDir)
                     .contains(QStringLiteral("font")));
    QVERIFY(writeFile(themeDir + QStringLiteral("/fonts/Fixture.ttf"),
                      QByteArray("\x00\x01\x00\x00", 4) + QByteArray(2044, 'x')));
    QVERIFY(Plugins::validatedTheme(themeWithFont(QStringLiteral("fonts/Fixture.ttf")), themeDir)
                .contains(QStringLiteral("font")));

    // --- Install a real theme package and use it ---
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
    plugins->refresh();
    QVERIFY(!plugins->themeAvailable());
    QVERIFY(plugins->activeTheme().isEmpty());
    QCOMPARE(m_window->property("color").value<QColor>(), QColor(QStringLiteral("#101010")));

    // A real font file from this system, so loading can be proved.
    QString systemFont;
    const QStringList fontCandidates = {QStringLiteral("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"),
                                        QStringLiteral("/usr/share/fonts/TTF/DejaVuSans.ttf"),
                                        QStringLiteral("/System/Library/Fonts/Supplemental/Arial.ttf"),
                                        QStringLiteral("C:/Windows/Fonts/arial.ttf")};
    for (const QString &candidate : fontCandidates)
        if (QFileInfo::exists(candidate))
            systemFont = candidate;
    if (systemFont.isEmpty()) {
        QDirIterator fonts(QStringLiteral("/usr/share/fonts"), {QStringLiteral("*.ttf")}, QDir::Files,
                           QDirIterator::Subdirectories);
        if (fonts.hasNext())
            systemFont = fonts.next();
    }
    QByteArray fontBytes = QByteArray("\x00\x01\x00\x00", 4) + QByteArray(4092, 'x');
    if (!systemFont.isEmpty()) {
        QFile fontFile(systemFont);
        QVERIFY(fontFile.open(QIODevice::ReadOnly));
        fontBytes = fontFile.readAll();
    }

    const QByteArray manifest =
        R"JSON({"id":"test.theme","name":"Test Theme","version":"1.0.0","apiVersion":1,"type":"theme",)JSON"
        R"JSON("hosts":[],"permissions":[],"settings":[{"key":"variant","label":"Variant","type":"choice",)JSON"
        R"JSON("default":"night","options":[{"value":"night","label":"Night"},{"value":"light","label":"Light"}]}],)JSON"
        R"JSON("theme":{"font":{"family":"Fixture","file":"fonts/Fixture.ttf"},"variants":[)JSON"
        R"JSON({"id":"night","label":"Night","mode":"dark","colors":{"bg":"#1a1b26","panel":"#24283b",)JSON"
        R"JSON("text":"#c0caf5","muted":"#9aa5ce","accent":"#7aa2f7","translation":"#ff9e64"}},)JSON"
        R"JSON({"id":"light","label":"Light","mode":"light","colors":{"bg":"#e1e2e7","panel":"#eceef4",)JSON"
        R"JSON("text":"#3760bf","muted":"#6172b0","accent":"#2e7de9","translation":"#b15c00"}}]}})JSON";
    const auto makeZip = [](const QMap<QString, QByteArray> &files) {
        QByteArray zip;
        const auto le16 = [&zip](quint16 v) {
            zip.append(char(v & 0xff));
            zip.append(char((v >> 8) & 0xff));
        };
        const auto le32 = [&zip](quint32 v) {
            for (int i = 0; i < 4; ++i)
                zip.append(char((v >> (8 * i)) & 0xff));
        };
        for (auto it = files.cbegin(); it != files.cend(); ++it) {
            const QByteArray name = it.key().toUtf8();
            le32(0x04034b50);
            le16(20);
            le16(0);
            le16(0); // stored
            le16(0);
            le16(0);
            le32(0); // crc (core zip reader does not check it)
            le32(quint32(it.value().size()));
            le32(quint32(it.value().size()));
            le16(quint16(name.size()));
            le16(0);
            zip += name;
            zip += it.value();
        }
        return zip;
    };
    const auto installZip = [&](const QString &fileName, const QMap<QString, QByteArray> &files) {
        const QString path = dir.filePath(fileName);
        if (!writeFile(path, makeZip(files)))
            return false;
        return plugins->installFromFileForTesting(QUrl::fromLocalFile(path));
    };

    QVERIFY(installZip(QStringLiteral("theme.zip"), {{QStringLiteral("plugin.json"), manifest},
                                                     {QStringLiteral("fonts/Fixture.ttf"), fontBytes},
                                                     {QStringLiteral("LICENSE"), QByteArray("MIT\n")}}));
    plugins->setEnabled(QStringLiteral("test.theme"), true);
    QVERIFY(plugins->themeAvailable());
    QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("appearance"))));
    QObject *settingsDialog = m_window->findChild<QObject *>(QStringLiteral("settingsDialog"));
    QVERIFY(settingsDialog);
    // Dialog content lives under the overlay, so walk the visual tree.
    const std::function<QQuickItem *(QQuickItem *)> findPicker = [&findPicker](QQuickItem *root) -> QQuickItem * {
        if (!root)
            return nullptr;
        if (root->objectName() == QStringLiteral("themeAddonPicker"))
            return root;
        for (QQuickItem *child : root->childItems())
            if (QQuickItem *found = findPicker(child))
                return found;
        return nullptr;
    };
    QQuickItem *picker = nullptr;
    QTRY_VERIFY((picker = findPicker(m_window->contentItem())) != nullptr);
    QTRY_VERIFY(picker->property("visible").toBool());

    settings->setActiveThemeId(QStringLiteral("test.theme"));
    // Issue #159: the picker must show the active theme, not Default —
    // including after the plugin list (and so the picker's model) is
    // replaced by a refresh, which resets ComboBox currentIndex.
    QTRY_COMPARE(picker->property("currentIndex").toInt(), 1);
    QTRY_COMPARE(picker->property("displayText").toString(), QStringLiteral("Test Theme"));
    plugins->refresh();
    QTRY_COMPARE(picker->property("currentIndex").toInt(), 1);
    QTRY_COMPARE(picker->property("displayText").toString(), QStringLiteral("Test Theme"));
    QCOMPARE(plugins->activeTheme().value(QStringLiteral("variantId")).toString(), QStringLiteral("night"));
    QCOMPARE(plugins->activeTheme().value(QStringLiteral("mode")).toString(), QStringLiteral("dark"));
    QTRY_COMPARE(m_window->property("color").value<QColor>(), QColor(QStringLiteral("#1a1b26")));
    if (!systemFont.isEmpty()) {
        const QString family = plugins->activeTheme().value(QStringLiteral("fontFamily")).toString();
        QVERIFY(!family.isEmpty());
        QCOMPARE(QGuiApplication::font().family(), family);
    }

    // Variant switch applies at once and decides light/dark. The
    // variant picker shows the chosen variant across a refresh too.
    plugins->setPluginSetting(QStringLiteral("test.theme"), QStringLiteral("variant"), QStringLiteral("light"));
    QCOMPARE(plugins->activeTheme().value(QStringLiteral("mode")).toString(), QStringLiteral("light"));
    QTRY_COMPARE(m_window->property("color").value<QColor>(), QColor(QStringLiteral("#e1e2e7")));
    const std::function<QQuickItem *(QQuickItem *)> findVariantPicker =
        [&findVariantPicker](QQuickItem *root) -> QQuickItem * {
        if (!root)
            return nullptr;
        if (root->objectName() == QStringLiteral("themeVariantPicker"))
            return root;
        for (QQuickItem *child : root->childItems())
            if (QQuickItem *found = findVariantPicker(child))
                return found;
        return nullptr;
    };
    QQuickItem *variantPicker = nullptr;
    QTRY_VERIFY((variantPicker = findVariantPicker(m_window->contentItem())) != nullptr);
    QTRY_COMPARE(variantPicker->property("currentIndex").toInt(), 1);
    plugins->refresh();
    QTRY_COMPARE(variantPicker->property("currentIndex").toInt(), 1);
    QTRY_COMPARE(picker->property("displayText").toString(), QStringLiteral("Test Theme"));

    // An updated theme (new colours on disk + refresh) applies too.
    plugins->setPluginSetting(QStringLiteral("test.theme"), QStringLiteral("variant"), QStringLiteral("night"));
    QByteArray updated = manifest;
    updated.replace("#1a1b26", "#10131f");
    updated.replace("\"1.0.0\"", "\"1.0.1\"");
    QVERIFY(writeFile(dir.filePath(QStringLiteral("test.theme/plugin.json")), updated));
    plugins->refresh();
    QTRY_COMPARE(m_window->property("color").value<QColor>(), QColor(QStringLiteral("#10131f")));

    // Switching the active theme off returns to Default, font included.
    plugins->setEnabled(QStringLiteral("test.theme"), false);
    QVERIFY(plugins->activeTheme().isEmpty());
    QVERIFY(!plugins->themeAvailable());
    QTRY_COMPARE(m_window->property("color").value<QColor>(), QColor(QStringLiteral("#101010")));
    QCOMPARE(QGuiApplication::font().family(), defaultFontFamily);
    QTRY_VERIFY(!picker->property("visible").toBool());

    // Removing it does the same, even though the choice is stored.
    plugins->setEnabled(QStringLiteral("test.theme"), true);
    QVERIFY(!plugins->activeTheme().isEmpty());
    plugins->removePlugin(QStringLiteral("test.theme"));
    QVERIFY(plugins->activeTheme().isEmpty());
    QTRY_COMPARE(m_window->property("color").value<QColor>(), QColor(QStringLiteral("#101010")));

    QVERIFY(QMetaObject::invokeMethod(settingsDialog, "close"));
    QTest::qWait(300);

    // --- Install refuses code, icons, and an entry declaration ---
    QVERIFY(!installZip(QStringLiteral("code.zip"), {{QStringLiteral("plugin.json"), manifest},
                                                     {QStringLiteral("fonts/Fixture.ttf"), fontBytes},
                                                     {QStringLiteral("main.py"), QByteArray("print('hi')\n")}}));
    QVERIFY(!installZip(QStringLiteral("icon.zip"), {{QStringLiteral("plugin.json"), manifest},
                                                     {QStringLiteral("fonts/Fixture.ttf"), fontBytes},
                                                     {QStringLiteral("icons/play.svg"), QByteArray("<svg/>\n")}}));
    QByteArray withEntry = manifest;
    withEntry.replace(R"JSON("type":"theme")JSON",
                      R"JSON("type":"theme","entry":{"type":"python","file":"main.py"})JSON");
    QVERIFY(!installZip(QStringLiteral("entry.zip"), {{QStringLiteral("plugin.json"), withEntry},
                                                      {QStringLiteral("fonts/Fixture.ttf"), fontBytes}}));
    QVERIFY(!plugins->themeAvailable());

    settings->setActiveThemeId(QString());
    settings->setThemeMode(QStringLiteral("system"));
    qunsetenv("LANGPLAYER_PLUGIN_DIR");
    plugins->refresh();
    QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
}

// Loads the real window with the Software renderer: every QML file must load without warnings,
// and the main flows must work through the keyboard.
class TestUi : public QObject
{
    Q_OBJECT

private:
    QQmlApplicationEngine *m_engine = nullptr;
    QQuickWindow *m_window = nullptr;
    Session *m_session = nullptr;
    QList<QQmlError> m_warnings;

    void key(int k, Qt::KeyboardModifiers mods = Qt::NoModifier) { QTest::keyClick(m_window, Qt::Key(k), mods); }

    void collectItems(QQuickItem *root, const QString &name, QList<QQuickItem *> &out) const
    {
        if (!root)
            return;
        if (root->objectName() == name)
            out << root;
        for (QQuickItem *child : root->childItems())
            collectItems(child, name, out);
    }

    QList<QQuickItem *> visualChildren(QObject *root, const QString &name) const
    {
        QList<QQuickItem *> out;
        collectItems(root ? root->property("contentItem").value<QQuickItem *>() : nullptr, name, out);
        return out;
    }

    QStringList openPopups() const
    {
        QStringList out;
        for (QObject *o : m_window->findChildren<QObject *>()) {
            // "visible" rather than "opened": a closing popup stays modal until its exit transition ends.
            if (o->inherits("QQuickPopup") && o->property("visible").toBool())
                out << QString::fromLatin1(o->metaObject()->className());
        }
        return out;
    }

    void installUiGamePlugins(QTemporaryDir &dir)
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
                    R"("entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("org.langplayer.game.context-recall"),
                    R"({"id":"org.langplayer.game.context-recall","name":"Context Recall","version":"1.0.0",)"
                    R"("apiVersion":1,"type":"word-game","hosts":[],)"
                    R"("game":{"kind":"recall","tab":"Context Recall"},)"
                    R"("entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("org.langplayer.game.example"),
                    R"({"id":"org.langplayer.game.example","name":"Example Game","version":"1.0.0","apiVersion":1,)"
                    R"("type":"word-game","hosts":[],"game":{"kind":"choices","tab":"Example Game"},)"
                    R"("entry":{"type":"python","file":"main.py"}})");
        Plugins::instance()->refresh();
        Plugins::instance()->setEnabled(QStringLiteral("org.langplayer.game.match"), true);
        Plugins::instance()->setEnabled(QStringLiteral("org.langplayer.game.context-recall"), true);
        Plugins::instance()->setEnabled(QStringLiteral("org.langplayer.game.example"), true);
    }

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("LangPlayer"));
        QCoreApplication::setApplicationName(QStringLiteral("LangPlayerTestUi"));
        QStandardPaths::setTestModeEnabled(true);
        std::setlocale(LC_NUMERIC, "C");
        ProService::instance()->setActiveForTesting(true);
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
        QQuickStyle::setStyle(QStringLiteral("Material"));

        m_engine = new QQmlApplicationEngine(this);
        connect(m_engine, &QQmlEngine::warnings, this, [this](const QList<QQmlError> &w) { m_warnings += w; });
        m_engine->loadFromModule("LangPlayer", "Main");
        QCOMPARE(m_engine->rootObjects().size(), 1);
        m_window = qobject_cast<QQuickWindow *>(m_engine->rootObjects().first());
        QVERIFY(m_window);
        m_session = m_window->findChild<Session *>();
        QVERIFY(m_session);
        // QML and C++ must share the same Settings/DictionaryPacks singletons,
        // or a switch flipped in Settings would not reach the C++ side.
        QCOMPARE(m_engine->singletonInstance<AppSettings *>(QStringLiteral("LangPlayer"), QStringLiteral("Settings")),
                 AppSettings::instance());
        QCOMPARE(m_engine->singletonInstance<DictionaryPacks *>(QStringLiteral("LangPlayer"),
                                                                QStringLiteral("DictionaryPacks")),
                 DictionaryPacks::instance());
        m_window->resize(1280, 800);
        m_window->show();
        m_window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(m_window));
    }

    // Issue #226 screenshot (opt-in): LANGPLAYER_TINYASR_SCREENSHOT_DIR
    // + LANGPLAYER_TINYASR_PLUGIN (built helper). Saves the Generate
    // dialog with the engine picker + 94-language list, test profile.
    void tinyAsrPickerScreenshot()
    {
        const QString outDir = qEnvironmentVariable("LANGPLAYER_TINYASR_SCREENSHOT_DIR");
        const QString helper = qEnvironmentVariable("LANGPLAYER_TINYASR_PLUGIN");
        if (outDir.isEmpty() || helper.isEmpty() || !QFileInfo::exists(helper))
            QSKIP("Set LANGPLAYER_TINYASR_SCREENSHOT_DIR and LANGPLAYER_TINYASR_PLUGIN");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const auto writeSpeech = [&](const QString &folder, const QByteArray &manifest, const QString &entry) {
            const QString pluginDir = dir.filePath(folder);
            QVERIFY(QDir().mkpath(pluginDir));
            QFile mf(pluginDir + QStringLiteral("/plugin.json"));
            QVERIFY(mf.open(QIODevice::WriteOnly));
            mf.write(manifest);
            mf.close();
            QFile ef(pluginDir + u'/' + entry);
            QVERIFY(ef.open(QIODevice::WriteOnly));
            ef.write("# fixture\n");
            ef.close();
        };
        writeSpeech(
            QStringLiteral("whisper"),
            QByteArray(
                R"JSON({"id":"whisper","name":"Speech add-on (Whisper)","version":"1.0.0","apiVersion":1,)JSON"
                R"("type":"speech","hosts":[],"entry":{"type":"executable","file":"langplayer-whisper-plugin"}})"),
            QStringLiteral("langplayer-whisper-plugin"));
        writeSpeech(
            QStringLiteral("tinyasr"),
            QByteArray(R"JSON({"id":"tinyasr","name":"Make subtitles (TinyASR)","version":"1.0.0","apiVersion":1,)JSON"
                       R"("type":"speech","speechEngine":"tinyasr","hosts":[],)"
                       R"("entry":{"type":"executable","file":"langplayer-tinyasr-plugin"}})"),
            QStringLiteral("langplayer-tinyasr-plugin"));
        Plugins::instance()->refresh();
        Plugins::instance()->setEnabled(QStringLiteral("whisper"), true);
        Plugins::instance()->setEnabled(QStringLiteral("tinyasr"), true);
        ProService::instance()->setActiveForTesting(true);
        QCOMPARE(m_session->asr()->engines().size(), 2);
        m_session->asr()->setCurrentEngine(QStringLiteral("tinyasr"));
        QTRY_VERIFY_WITH_TIMEOUT(m_session->asr()->languages().size() >= 3, 30000);
        // #250: select a downloaded language so Selected state shows.
        for (const QVariant &v : m_session->asr()->languages()) {
            if (v.toMap().value(QStringLiteral("downloaded")).toBool()) {
                m_session->asr()->setSelectedLanguage(v.toMap().value(QStringLiteral("code")).toString());
                break;
            }
        }
        QVERIFY(QMetaObject::invokeMethod(m_window, "openAsrDialog"));
        QObject *dialog = nullptr;
        QTRY_VERIFY((dialog = m_window->findChild<QObject *>(QStringLiteral("asrDialog"))) != nullptr);
        QTest::qWait(800);
        QVERIFY(QDir().mkpath(outDir));
        QVERIFY(m_window->grabWindow().save(outDir + QStringLiteral("/06-language-selected.png")));
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("asr"))));
        QTest::qWait(800);
        QVERIFY(m_window->grabWindow().save(outDir + QStringLiteral("/07-settings-language-selected.png")));
        AppSettings::instance()->setAsrPluginId({});
        AppSettings::instance()->setAsrLanguage({});
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    void pluggablePickerScreenshot()
    {
        const QString outDir = qEnvironmentVariable("LANGPLAYER_PLUGGABLE_SCREENSHOT_DIR");
        if (outDir.isEmpty())
            QSKIP("Set LANGPLAYER_PLUGGABLE_SCREENSHOT_DIR");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const auto writePlugin = [&](const QString &id, const QByteArray &manifest) {
            const QString pluginDir = dir.filePath(id);
            QVERIFY(QDir().mkpath(pluginDir));
            QFile mf(pluginDir + QStringLiteral("/plugin.json"));
            QVERIFY(mf.open(QIODevice::WriteOnly));
            mf.write(manifest);
            mf.close();
            QFile ef(pluginDir + QStringLiteral("/main.py"));
            QVERIFY(ef.open(QIODevice::WriteOnly));
            ef.write("import json,sys\nprint(json.dumps({'ok':True,'languages':[]}))\n");
            ef.close();
            QFile marker(pluginDir + QStringLiteral("/.langplayer-signed.json"));
            QVERIFY(marker.open(QIODevice::WriteOnly));
            marker.write("{}");
            marker.close();
        };
        const QList<QPair<QString, QString>> fixtures = {
            {"translate-one", "Online translation"}, {"translate-two", "Offline translation"},
            {"voice-one", "Piper voices"},           {"voice-two", "Studio voices"},
            {"context-one", "Context AI"},           {"context-two", "Word helper"},
            {"backup-one", "Local backup"},          {"backup-two", "Google backup"}};
        for (const auto &[id, name] : fixtures) {
            const QString type = id.section(u'-', 0, 0);
            writePlugin(
                id, QStringLiteral(R"({"id":"%1","name":"%2","version":"1.0.0","apiVersion":1,)"
                                   R"("type":"%3","hosts":[],"languages":["en","bn"],)"
                                   R"("capabilities":["setup","downloadableVoices"],)"
                                   R"("settings":[{"key":"apiKey","label":"API key","type":"password"},)"
                                   R"({"key":"speed","label":"Speed","type":"slider","min":1,"max":10,"default":5},)"
                                   R"({"key":"folder","label":"Folder","type":"folder"}],)"
                                   R"("entry":{"type":"python","file":"main.py"}})")
                        .arg(id, name, type)
                        .toUtf8());
        }
        Plugins::instance()->refresh();
        for (const auto &[id, name] : fixtures)
            Plugins::instance()->setEnabled(id, true);
        ProService::instance()->setActiveForTesting(true);
        QVERIFY(Plugins::instance()->providerGroups().size() >= 4);
        QVERIFY(QDir().mkpath(outDir));
        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("installed"))));
        QTest::qWait(1000);
        QVERIFY(m_window->grabWindow().save(outDir + QStringLiteral("/01-preferred-picker.png")));
        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("languages"))));
        QTest::qWait(800);
        QVERIFY(m_window->grabWindow().save(outDir + QStringLiteral("/02-languages.png")));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    // Issue #243 screenshot (opt-in): LANGPLAYER_PODCAST_SCREENSHOT_DIR.
    // Same fixture episodes, channels left, episodes right.
    void podcastUiScreenshot()
    {
        const QString outDir = qEnvironmentVariable("LANGPLAYER_PODCAST_SCREENSHOT_DIR");
        if (outDir.isEmpty())
            QSKIP("Set LANGPLAYER_PODCAST_SCREENSHOT_DIR");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const QString pluginDir = dir.filePath(QStringLiteral("podcast-fixture"));
        QVERIFY(QDir().mkpath(pluginDir));
        QFile mf(pluginDir + QStringLiteral("/plugin.json"));
        QVERIFY(mf.open(QIODevice::WriteOnly));
        mf.write(QByteArrayLiteral(
            "{\"id\": \"podcast-fixture\", \"name\": \"Podcast (RSS feed)\", \"version\": \"1.0.3\", \"apiVersion\": "
            "1, \"type\": \"podcast\", \"hosts\": [], \"capabilities\": [\"podcast-source"
            "\"], \"settingsSchemaVersion\": 2, \"settings\": [{\"key\": \"feedUrl\", \"label\": \"Podcast feed "
            "address\", \"type\": \"text\", \"placeholder\": \"https://example.com/podcast.xml"
            "\", \"help\": \"Your own podcast feed address.\"}], \"entry\": {\"type\": \"python\", \"file\": "
            "\"main.py\"}}"));
        mf.close();
        QFile ef(pluginDir + QStringLiteral("/main.py"));
        QVERIFY(ef.open(QIODevice::WriteOnly));
        ef.write(QByteArrayList{
            "import json,sys",
            "req=json.load(sys.stdin)",
            "data=[('Learning English with the morning news','Headlines in clear simple English, hard words explained "
            "slowly.',420,'2027-01-01'),('How to talk about your day','Everyday sentences for work, family and "
            "friends.',1500,'2026-12-31'),('The history of tea, part two','How one drink travelled the whole "
            "world.',3723,'2026-12-30'),('Coffee, conversation and small talk','Natural phrases for meeting "
            "people.',750,'2026-12-29'),('Stories for a quiet evening','A short story read slowly, then at natural "
            "speed.',1080,'2026-12-28')]",
            "eps=[{'id':str(i),'title':t,'description':d,'audioUrl':'https://example.com/"
            "%d.mp3'%i,'subtitleUrl':('https://example.com/%d.vtt'%i if i==0 else ''),'duration':dur,'published':pub} "
            "for i,(t,d,dur,pub) in enumerate(data)]",
            "feeds=[{'id':'found-1','name':'Crime Junkie','description':'audiochuck','language':'en',"
            "'category':'True Crime','feedUrl':'https://example.com/1.xml'},{'id':'found-2','name':'The "
            "Daily','description':'The New York Times','language':'en','category':'Daily News','feedUrl':"
            "'https://example.com/2.xml'},{'id':'found-3','name':'Up First from NPR','description':'NPR',"
            "'language':'en','category':'Daily News','feedUrl':'https://example.com/3.xml'},{'id':'found-4',"
            "'name':'Dateline NBC','description':'NBC News','language':'en','category':'True Crime',"
            "'feedUrl':'https://example.com/4.xml'}]",
            "found=[{'id':'found-tea','name':'Tea Talk Daily','description':'Tea, travel and slow "
            "conversation','language':'en','category':'Food','feedUrl':'https://example.com/"
            "tea.xml'},{'id':'found-stories','name':'Stories in Slow English','description':'Short stories, read "
            "slowly','language':'en','category':'Learn English','feedUrl':'https://example.com/stories.xml'}]",
            "print(json.dumps({'ok':True,'feeds':feeds} if req.get('action')=='feeds' else {'ok':True,'feeds':found} "
            "if req.get('action')=='searchFeeds' else {'ok':True,'episodes':eps}))",
        }
                     .join("\n"));
        ef.close();
        QFile marker(pluginDir + QStringLiteral("/.langplayer-signed.json"));
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.write("{}");
        marker.close();
        Plugins::instance()->refresh();
        Plugins::instance()->setEnabled(QStringLiteral("podcast-fixture"), true);
        ProService::instance()->setActiveForTesting(true);
        QVERIFY(Plugins::instance()->podcastAvailable());
        QVERIFY(QDir().mkpath(outDir));
        QVERIFY(QMetaObject::invokeMethod(m_window, "openPodcasts"));
        QObject *dialog = nullptr;
        QTRY_VERIFY((dialog = m_window->findChild<QObject *>(QStringLiteral("podcastDialog"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        AddonHosts::instance()->loadPodcastFeeds();
        QTest::qWait(500);
        QTRY_VERIFY_WITH_TIMEOUT(
            !AddonHosts::instance()->episodes().isEmpty() || !AddonHosts::instance()->podcastError().isEmpty(), 10000);
        QVERIFY2(!AddonHosts::instance()->episodes().isEmpty(), qPrintable(AddonHosts::instance()->podcastError()));
        // "My own feed" stays visible, pinned first (#249).
        QVERIFY(!AddonHosts::instance()->podcastFeeds().isEmpty());
        QCOMPARE(AddonHosts::instance()->podcastFeeds().first().toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("My own feed"));
        QTest::qWait(800);
        QTest::qWait(500);
        QVERIFY(m_window->grabWindow().save(outDir + QStringLiteral("/apple-top-podcasts.png")));
        QVERIFY(QMetaObject::invokeMethod(dialog, "searchChannels", Q_ARG(QVariant, QStringLiteral("tea"))));
        auto *channelList = m_window->findChild<QQuickItem *>(QStringLiteral("podcastChannelList"));
        QVERIFY(channelList);
        QTRY_VERIFY_WITH_TIMEOUT(channelList->childItems().size() == 3, 10000);
        QTest::qWait(800);
        QVERIFY(m_window->grabWindow().save(outDir + QStringLiteral("/podcast-search-apple.png")));
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));

        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    void homeLoadsCleanly()
    {
        // Issue #178: Practice, Settings and dialogs are not built at
        // startup; they load on first use (covered by the tests below).
        QVERIFY(!m_window->findChild<QQuickItem *>(QStringLiteral("learningRoot")));
        QVERIFY(!m_window->findChild<QObject *>(QStringLiteral("settingsDialog")));
        QVERIFY(!m_window->findChild<QObject *>(QStringLiteral("historyDialog")));
        QVERIFY(!m_window->property("learningLoaded").toBool());
        QVERIFY(!m_window->grabWindow().isNull());
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void playerWithSubtitles()
    {
        CueList cues;
        cues << Cue{1, 1000, 2500, "Hello there"} << Cue{2, 4000, 6000, "How are you?"};
        m_session->setCuesForTesting(cues);
        m_session->updateTime(1.2);
        QTRY_COMPARE(m_session->activeText(), QStringLiteral("Hello there"));
        QVERIFY(!m_window->grabWindow().isNull());

        QSignalSpy seeks(m_session, &Session::seekRequested);
        QVERIFY(m_window->property("playerKeys").toBool());
        key(Qt::Key_D);
        QCOMPARE(m_session->activeIndex(), 1);
        key(Qt::Key_A);
        QCOMPARE(m_session->activeIndex(), 0);
        QCOMPARE(seeks.count(), 2);

        key(Qt::Key_Q);
        QVERIFY(m_session->autoRepeat());
        key(Qt::Key_Q);
        QVERIFY(!m_session->autoRepeat());

        key(Qt::Key_X);
        QCOMPARE(m_session->syncOffsetMs(), 100);
        key(Qt::Key_Z);
        key(Qt::Key_Z);
        QCOMPARE(m_session->syncOffsetMs(), -100);
        m_session->setSyncOffsetMs(0);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void longSubtitlesKeepPanelHeight()
    {
        QQuickItem *panel = nullptr;
        for (QQuickItem *item : m_window->findChildren<QQuickItem *>()) {
            if (QByteArray(item->metaObject()->className()).startsWith("SubtitlePanel"))
                panel = item;
        }
        QVERIFY(panel);
        QTRY_VERIFY(panel->height() > 0);
        const qreal height = panel->height();

        CueList cues;
        cues << Cue{1, 1000, 2500, "Short"}
             << Cue{2, 4000, 6000, "One line\nanother line\na third line\nand a fourth line that keeps going on"};
        m_session->setCuesForTesting(cues);
        m_session->updateTime(5);
        QTRY_VERIFY(m_session->activeText().contains("fourth"));
        QVERIFY(!m_window->grabWindow().isNull());
        QCOMPARE(panel->height(), height);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void layoutsRender()
    {
        const QString start = m_window->property("layouts").toStringList().value(0);
        QVERIFY(!start.isEmpty());
        for (int i = 0; i < 3; ++i) {
            key(Qt::Key_L);
            QVERIFY(!m_window->grabWindow().isNull());
        }
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void popupsOpen()
    {
        key(Qt::Key_F1);
        QTRY_COMPARE(openPopups().size(), 1);
        QVERIFY(!m_window->grabWindow().isNull());
        key(Qt::Key_Escape);
        QTRY_COMPARE(openPopups(), QStringList());
        key(Qt::Key_Comma, Qt::ControlModifier);
        QTRY_COMPARE(openPopups().size(), 1);
        QVERIFY(!m_window->grabWindow().isNull());
        key(Qt::Key_Escape);
        QTRY_COMPARE(openPopups(), QStringList());
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void dictionaryOpensAsPopup()
    {
        CueList cues;
        cues << Cue{1, 1000, 2500, "Hello there"} << Cue{2, 4000, 6000, "How are you?"};
        m_session->setCuesForTesting(cues);
        m_session->updateTime(1.2);
        QMetaObject::invokeMethod(m_window, "openWord", Q_ARG(QVariant, QStringLiteral("Hello")),
                                  Q_ARG(QVariant, QPointF(400, 400)), Q_ARG(QVariant, -1));
        QTRY_VERIFY(m_session->dictionaryOpen());
        QTRY_COMPARE(openPopups().size(), 1);
        QCOMPARE(m_session->contextLines().size(), 5);
        QCOMPARE(m_session->contextLines().at(2), QStringLiteral("Hello there"));
        // Space closes the popup and resumes, the same as before it was docked.
        key(Qt::Key_Space);
        QTRY_VERIFY(!m_session->dictionaryOpen());
        QTRY_COMPARE(openPopups(), QStringList());
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void touchpadGestures()
    {
        CueList cues;
        cues << Cue{1, 1000, 2500, "Hello there"} << Cue{2, 4000, 6000, "How are you?"}
             << Cue{3, 7000, 9000, "Fine thanks"};
        m_session->setCuesForTesting(cues);
        m_session->updateTime(1.2);
        QTRY_COMPARE(m_session->activeIndex(), 0);
        QVERIFY(AppSettings::instance()->touchpadGestures());
        QQuickItem *area = m_window->findChild<QQuickItem *>(QStringLiteral("gestureArea"));
        QVERIFY(area);
        const QPoint centre = area->mapToScene(QPointF(area->width() / 2, area->height() / 3)).toPoint();

        // Mouse click pauses, and clicking again resumes.
        QObject *player = m_window->property("player").value<QObject *>();
        QVERIFY(player);
        const bool pausedBefore = player->property("paused").toBool();
        QTest::mouseClick(m_window, Qt::LeftButton, Qt::NoModifier, centre);
        QTRY_COMPARE(player->property("paused").toBool(), !pausedBefore);
        QTest::mouseClick(m_window, Qt::LeftButton, Qt::NoModifier, centre);
        QTRY_COMPARE(player->property("paused").toBool(), pausedBefore);

        // One shared DragHandler serves mouse drag and touchpad swipe
        // (#129): left goes to the next subtitle, right to the previous.
        QObject *dragHandler = m_window->findChild<QObject *>(QStringLiteral("subtitleDragHandler"));
        QVERIFY(dragHandler);
        QVERIFY(dragHandler->property("acceptedDevices").toInt() != 0);
        QTest::mousePress(m_window, Qt::LeftButton, Qt::NoModifier, centre);
        for (int i = 1; i <= 6; ++i) {
            QTest::mouseMove(m_window, centre - QPoint(i * 20, 0));
            QTest::qWait(30);
        }
        QTest::mouseRelease(m_window, Qt::LeftButton, Qt::NoModifier, centre - QPoint(120, 0));
        QTRY_COMPARE(m_session->activeIndex(), 1);
        QTest::mousePress(m_window, Qt::LeftButton, Qt::NoModifier, centre);
        for (int i = 1; i <= 6; ++i) {
            QTest::mouseMove(m_window, centre + QPoint(i * 20, 0));
            QTest::qWait(30);
        }
        QTest::mouseRelease(m_window, Qt::LeftButton, Qt::NoModifier, centre + QPoint(120, 0));
        QTRY_COMPARE(m_session->activeIndex(), 0);

        // Touch swipe uses the same handler and direction.
        QPointingDevice *touch = QTest::createTouchDevice();
        QTest::touchEvent(m_window, touch).press(0, centre, m_window).commit();
        for (int i = 1; i <= 6; ++i) {
            QTest::touchEvent(m_window, touch).move(0, centre - QPoint(i * 20, 0), m_window).commit();
            QTest::qWait(30);
        }
        QTest::touchEvent(m_window, touch).release(0, centre - QPoint(120, 0), m_window).commit();
        QTRY_COMPARE(m_session->activeIndex(), 1);
        QTest::touchEvent(m_window, touch).press(0, centre, m_window).commit();
        for (int i = 1; i <= 6; ++i) {
            QTest::touchEvent(m_window, touch).move(0, centre + QPoint(i * 20, 0), m_window).commit();
            QTest::qWait(30);
        }
        QTest::touchEvent(m_window, touch).release(0, centre + QPoint(120, 0), m_window).commit();
        QTRY_COMPARE(m_session->activeIndex(), 0);

        // Mouse right click does not repeat the subtitle.
        QSignalSpy seeks(m_session, &Session::seekRequested);
        QTest::mouseClick(m_window, Qt::RightButton, Qt::NoModifier, centre);
        QTest::qWait(100);
        QCOMPARE(seeks.count(), 0);

        // Mouse wheel does not change the volume.
        const double volumeBefore = player->property("volume").toDouble();
        QWheelEvent wheel(QPointF(centre), m_window->mapToGlobal(centre), QPoint(), QPoint(0, 120), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(m_window, &wheel);
        QTest::qWait(100);
        QCOMPARE(player->property("volume").toDouble(), volumeBefore);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void closeReturnsHome()
    {
        QMetaObject::invokeMethod(m_window, "dismissStudyPopups");
        key(Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(!m_session->hasMedia());
        QVERIFY(!m_window->grabWindow().isNull());
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void openingFromLinkFieldKeepsShortcuts()
    {
        QMetaObject::invokeMethod(m_window, "dismissStudyPopups");
        if (m_session->hasMedia())
            key(Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(!m_session->hasMedia());
        QTRY_VERIFY(m_window->property("typing").toBool());
        CueList cues;
        cues << Cue{1, 1000, 2500, "Hello there"};
        m_session->setCuesForTesting(cues);
        QTRY_VERIFY(m_window->property("playerKeys").toBool());
        const bool before = m_session->autoRepeat();
        key(Qt::Key_Q);
        QCOMPARE(m_session->autoRepeat(), !before);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void historyPlayKeepsShortcuts()
    {
        // Two history entries backed by playable silent WAV files. An
        // empty fake .mp4 fails to load on macOS/Windows and the session
        // closes before the focus assertions run.
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
        const QString first = dir + QStringLiteral("/langplayer-history-one.wav");
        const QString second = dir + QStringLiteral("/langplayer-history-two.wav");
        for (const QString &path : {first, second}) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            const int sampleRate = 8000;
            const int dataBytes = sampleRate * 30 * 2; // 30 s, mono 16-bit
            QByteArray wav;
            QDataStream out(&wav, QIODevice::WriteOnly);
            out.setByteOrder(QDataStream::LittleEndian);
            out.writeRawData("RIFF", 4);
            out << quint32(36 + dataBytes);
            out.writeRawData("WAVEfmt ", 8);
            out << quint32(16) << quint16(1) << quint16(1) << quint32(sampleRate) << quint32(sampleRate * 2)
                << quint16(2) << quint16(16);
            out.writeRawData("data", 4);
            out << quint32(dataBytes);
            wav.append(QByteArray(dataBytes, '\0'));
            QCOMPARE(file.write(wav), wav.size());
        }
        AppSettings::instance()->addRecent(first);
        AppSettings::instance()->addRecent(second);

        QMetaObject::invokeMethod(m_window, "dismissStudyPopups");
        if (m_session->hasMedia())
            key(Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(!m_session->hasMedia());
        QTRY_VERIFY(m_window->property("typing").toBool());

        // From home the link field has focus, so history opens from its
        // top-bar button (H is for when not typing). The dialog itself
        // loads on this first open (#178).
        QQuickItem *historyButton = m_window->findChild<QQuickItem *>(QStringLiteral("historyButton"));
        QVERIFY(historyButton);
        QVERIFY(QMetaObject::invokeMethod(historyButton, "clicked"));
        QObject *dialog = m_window->findChild<QObject *>(QStringLiteral("historyDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("visible").toBool());

        // Search typing still works while the popup is open.
        QQuickItem *search = m_window->findChild<QQuickItem *>(QStringLiteral("historySearchField"));
        QVERIFY(search);
        const QPoint searchCentre = search->mapToScene(QPointF(search->width() / 2, search->height() / 2)).toPoint();
        QTest::mouseClick(m_window, Qt::LeftButton, Qt::NoModifier, searchCentre);
        for (const QChar c : QStringLiteral("history"))
            QTest::keyClick(m_window, c.toLatin1());
        key(Qt::Key_Minus);
        for (const QChar c : QStringLiteral("one"))
            QTest::keyClick(m_window, c.toLatin1());
        QTRY_COMPARE(dialog->property("query").toString(), QStringLiteral("history-one"));

        QQuickItem *entry = nullptr;
        QTRY_VERIFY([&] {
            for (QQuickItem *item : visualChildren(dialog, QStringLiteral("historyEntry"))) {
                if (item->isVisible() && item->width() > 0)
                    entry = item;
            }
            return entry != nullptr;
        }());
        const QPoint entryCentre = entry->mapToScene(QPointF(entry->width() / 2, entry->height() / 2)).toPoint();
        QTest::mouseClick(m_window, Qt::LeftButton, Qt::NoModifier, entryCentre);

        // The dialog-close focus restore must not hand keys back to the
        // home link box (#125).
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTRY_VERIFY(m_session->hasMedia());
        QTRY_VERIFY(m_window->property("playerKeys").toBool());
        QVERIFY(!m_window->property("typing").toBool());
        const bool before = m_session->autoRepeat();
        key(Qt::Key_Q);
        QCOMPARE(m_session->autoRepeat(), !before);

        // Same while another video is already playing.
        key(Qt::Key_H);
        QTRY_VERIFY(dialog->property("visible").toBool());
        entry = nullptr;
        QTRY_VERIFY([&] {
            for (QQuickItem *item : visualChildren(dialog, QStringLiteral("historyEntry"))) {
                if (item->isVisible() && item->width() > 0 && item->property("modelData").toString() == second)
                    entry = item;
            }
            return entry != nullptr;
        }());
        const QPoint secondCentre = entry->mapToScene(QPointF(entry->width() / 2, entry->height() / 2)).toPoint();
        QTest::mouseClick(m_window, Qt::LeftButton, Qt::NoModifier, secondCentre);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTRY_COMPARE(m_session->location(), second);
        QTRY_VERIFY(m_window->property("playerKeys").toBool());
        QVERIFY(!m_window->property("typing").toBool());
        key(Qt::Key_Q);
        QCOMPARE(m_session->autoRepeat(), before);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void videoFitButtonCycles()
    {
        if (!m_session->hasMedia()) {
            CueList cues;
            cues << Cue{1, 1000, 2500, "Hello there"};
            m_session->setCuesForTesting(cues);
        }
        QVERIFY(m_session->hasMedia());
        QQuickItem *button = m_window->findChild<QQuickItem *>(QStringLiteral("videoFitButton"));
        QVERIFY(button);
        QVERIFY(m_window->findChild<QQuickItem *>(QStringLiteral("volumeSlider")));
        AppSettings::instance()->setVideoFit(QStringLiteral("fit"));
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QCOMPARE(AppSettings::instance()->videoFit(), QStringLiteral("fill"));
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QCOMPARE(AppSettings::instance()->videoFit(), QStringLiteral("unscaled"));
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QCOMPARE(AppSettings::instance()->videoFit(), QStringLiteral("fit"));
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void cinemaTopBarPills()
    {
        if (!m_session->hasMedia()) {
            CueList cues;
            cues << Cue{1, 1000, 2500, "Hello there"};
            m_session->setCuesForTesting(cues);
        }
        QVERIFY(m_session->hasMedia());
        m_window->setProperty("learningOpen", false);
        m_window->resize(1280, 800);

        AppSettings::instance()->setLayout(QStringLiteral("cinema"));
        QVERIFY(!m_window->grabWindow().isNull());
        QQuickItem *left = m_window->findChild<QQuickItem *>(QStringLiteral("cinemaLeftPill"));
        QQuickItem *centre = m_window->findChild<QQuickItem *>(QStringLiteral("cinemaCentrePill"));
        QQuickItem *right = m_window->findChild<QQuickItem *>(QStringLiteral("cinemaRightPill"));
        QVERIFY(left && centre && right);
        for (QQuickItem *pill : {left, centre, right}) {
            QVERIFY(pill->isVisible());
            QVERIFY(pill->width() > 0);
            const QColor color = pill->property("color").value<QColor>();
            QVERIFY2(color.alphaF() > 0.4 && color.alphaF() < 0.85, qPrintable(color.name(QColor::HexArgb)));
        }
        const auto sceneRect = [](QQuickItem *item) {
            return QRectF(item->mapToScene(QPointF(0, 0)), QSizeF(item->width(), item->height()));
        };
        QVERIFY(sceneRect(left).right() < sceneRect(centre).left());
        QVERIFY(sceneRect(centre).right() < sceneRect(right).left());

        // Smaller Cinema window: the three groups still do not overlap.
        m_window->resize(760, 520);
        QVERIFY(!m_window->grabWindow().isNull());
        QVERIFY(sceneRect(left).right() < sceneRect(centre).left());
        QVERIFY(sceneRect(centre).right() < sceneRect(right).left());
        m_window->resize(1280, 800);

        // Fullscreen has no top bar at all, even in Cinema.
        QQuickItem *topBar = m_window->findChild<QQuickItem *>(QStringLiteral("topBar"));
        QVERIFY(topBar);
        m_window->showFullScreen();
        QTRY_VERIFY(m_window->property("fullscreen").toBool());
        QVERIFY(!topBar->isVisible());
        m_window->showNormal();
        QTRY_VERIFY(!m_window->property("fullscreen").toBool());
        QVERIFY(topBar->isVisible());
        m_window->resize(1280, 800);

        // Clean keeps the normal header: no left/right pill backgrounds.
        AppSettings::instance()->setLayout(QStringLiteral("clean"));
        QVERIFY(!m_window->grabWindow().isNull());
        QCOMPARE(left->property("color").value<QColor>().alpha(), 0);
        QCOMPARE(right->property("color").value<QColor>().alpha(), 0);
        QVERIFY(centre->property("color").value<QColor>().alphaF() < 0.2);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void learningScreenRenders()
    {
        QTemporaryDir pluginDir;
        QVERIFY(pluginDir.isValid());
        installUiGamePlugins(pluginDir);
        WordStore *store = WordStore::instance();
        for (int i = 0; i < 4; ++i) {
            const QString word = QStringLiteral("uiword%1").arg(i);
            const QStringList cues{QStringLiteral("before two"), QStringLiteral("before one"),
                                   QStringLiteral("the %1 is here").arg(word), QStringLiteral("after one"),
                                   QStringLiteral("after two")};
            QVERIFY(store->save(word, cues, QStringLiteral("dict %1").arg(word), QStringLiteral("ai %1").arg(word)) >=
                    0);
        }
        // Practice loads on first open (#178).
        m_window->setProperty("learningOpen", true);
        QQuickItem *learning = m_window->findChild<QQuickItem *>(QStringLiteral("learningRoot"));
        QVERIFY(learning);
        LearningGame *game = learning->findChild<LearningGame *>();
        QVERIFY(game);
        QTRY_VERIFY(game->games().size() == 3);
        QVERIFY(learning->setProperty("tab", QStringLiteral("game:org.langplayer.game.match")));
        QTRY_VERIFY(game->roundActive());
        QCOMPARE(game->words().size(), 4);
        QTRY_VERIFY(!visualChildren(m_window, QStringLiteral("gameTab_org.langplayer.game.match")).isEmpty());
        QVERIFY(!visualChildren(m_window, QStringLiteral("gameTab_org.langplayer.game.example")).isEmpty());
        QVERIFY(!m_window->grabWindow().isNull());
        QQuickItem *copyright = m_window->findChild<QQuickItem *>(QStringLiteral("practiceCopyright"));
        QVERIFY(copyright);
        QVERIFY(copyright->isVisible());
        QVERIFY(copyright->property("text").toString().contains(QStringLiteral("LangPlayer. Md Palash Hossain.")));
        // The Saved-time filter stays visible on every Practice tab.
        QQuickItem *rangeBox = m_window->findChild<QQuickItem *>(QStringLiteral("savedRangeBox"));
        QVERIFY(rangeBox);
        const QStringList tabs{QStringLiteral("recall"), QStringLiteral("game:org.langplayer.game.example"),
                               QStringLiteral("list"), QStringLiteral("stats"), QStringLiteral("match")};
        for (const QString &tab : tabs) {
            QVERIFY(learning->setProperty("tab", tab));
            QVERIFY(rangeBox->isVisible());
            if (tab.startsWith(QStringLiteral("game:"))) {
                QTRY_VERIFY2_WITH_TIMEOUT(game->genericActive(), qPrintable(game->gameError()), 20000);
                const QList<QQuickItem *> cards = visualChildren(m_window, QStringLiteral("genericGameCard"));
                QCOMPARE(cards.size(), 1);
                QVERIFY(cards.first()->isVisible());
                QTRY_VERIFY2_WITH_TIMEOUT(cards.first()->height() > 100,
                                          qPrintable(QString::number(cards.first()->height())), 10000);
            }
            QVERIFY(!m_window->grabWindow().isNull());
        }
        // Narrowing Saved to Today keeps today's words; the games and the
        // list read the same filtered library.
        game->setRange(QStringLiteral("day"));
        QTRY_VERIFY(game->library().size() >= 4);
        QVERIFY(game->matchReady());
        game->setRange(QStringLiteral("week"));
        QTRY_VERIFY(learning->property("shownRows").toList().size() >= 4);
        QVERIFY(learning->setProperty("detailRow", learning->property("shownRows").toList().constFirst()));
        QVERIFY(learning->setProperty("page", QStringLiteral("detail")));
        QVERIFY(!m_window->grabWindow().isNull());
        QVERIFY(learning->setProperty("page", QStringLiteral("main")));
        QTRY_VERIFY(!game->gameBusy());
        // Removing a game hides its tab without restarting (#135).
        Plugins::instance()->setEnabled(QStringLiteral("org.langplayer.game.example"), false);
        QTRY_VERIFY(game->games().size() == 2);
        QTRY_VERIFY(visualChildren(m_window, QStringLiteral("gameTab_org.langplayer.game.example")).isEmpty());
        Plugins::instance()->setEnabled(QStringLiteral("org.langplayer.game.example"), true);
        m_window->setProperty("learningOpen", false);
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void wordListDeleteDialog()
    {
        QQuickItem *learning = m_window->findChild<QQuickItem *>(QStringLiteral("learningRoot"));
        QVERIFY(learning);
        LearningGame *game = learning->findChild<LearningGame *>();
        QVERIFY(game);
        m_window->setProperty("learningOpen", true);
        QVERIFY(learning->setProperty("tab", QStringLiteral("list")));
        QVERIFY(learning->setProperty("listQuery", QStringLiteral("uiword")));
        QTRY_COMPARE(learning->property("shownRows").toList().size(), 4);
        const int allBefore = game->allSavedCount();
        QVERIFY(allBefore >= 4);

        QQuickItem *deleteButton = m_window->findChild<QQuickItem *>(QStringLiteral("deleteWordsButton"));
        QVERIFY(deleteButton);
        QVERIFY(QMetaObject::invokeMethod(deleteButton, "clicked"));
        QObject *dialog = m_window->findChild<QObject *>(QStringLiteral("deleteDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("visible").toBool());
        QCOMPARE(learning->property("deleteFilteredIds").toList().size(), 4);
        QCOMPARE(learning->property("deleteAllIds").toList().size(), allBefore);
        QCOMPARE(learning->property("deleteChoice").toString(), QStringLiteral("filtered"));

        QObject *confirm = m_window->findChild<QObject *>(QStringLiteral("deleteConfirmButton"));
        QObject *field = m_window->findChild<QObject *>(QStringLiteral("deleteConfirmField"));
        QObject *cancel = m_window->findChild<QObject *>(QStringLiteral("deleteCancelButton"));
        QVERIFY(confirm && field && cancel);
        // Nothing typed yet: confirm stays disabled, and Cancel removes nothing.
        QVERIFY(!confirm->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(cancel, "clicked"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(game->allSavedCount(), allBefore);
        QCOMPARE(learning->property("shownRows").toList().size(), 4);

        // Reopen, type the confirmation, delete only the filtered words.
        QVERIFY(QMetaObject::invokeMethod(deleteButton, "clicked"));
        QTRY_VERIFY(dialog->property("visible").toBool());
        QVERIFY(field->setProperty("text", QStringLiteral("delete")));
        QTRY_VERIFY(confirm->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(game->allSavedCount(), allBefore - 4);
        QTRY_COMPARE(learning->property("shownRows").toList().size(), 0);
        QVERIFY(learning->property("deleteMessage").toString().contains(QStringLiteral("4")));
        QVERIFY(!m_window->grabWindow().isNull());
        QVERIFY(learning->setProperty("listQuery", QString()));
        m_window->setProperty("learningOpen", false);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    // Issue #200: Word List save/load stays available after Pro ends.
    void wordFileButtonsStayWhenProEnded()
    {
        m_window->setProperty("learningOpen", true);
        QTRY_VERIFY(m_window->findChild<QQuickItem *>(QStringLiteral("learningRoot")));
        QQuickItem *learning = m_window->findChild<QQuickItem *>(QStringLiteral("learningRoot"));
        QVERIFY(learning);
        QVERIFY(learning->setProperty("tab", QStringLiteral("list")));

        ProService::instance()->setActiveForTesting(false, true);
        QVERIFY(ProService::instance()->expired());
        QVERIFY(!Plugins::instance()->backupAvailable());

        QQuickItem *saveButton = m_window->findChild<QQuickItem *>(QStringLiteral("saveWordsFileButton"));
        QQuickItem *loadButton = m_window->findChild<QQuickItem *>(QStringLiteral("loadWordsFileButton"));
        QVERIFY(saveButton);
        QVERIFY(loadButton);
        QTRY_VERIFY(saveButton->isVisible());
        QVERIFY(loadButton->isVisible());
        QCOMPARE(saveButton->property("text").toString(), QStringLiteral("Save my words to a file"));
        QCOMPARE(loadButton->property("text").toString(), QStringLiteral("Load words from a file"));

        m_window->setProperty("learningOpen", false);
        ProService::instance()->setActiveForTesting(true);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    // Issue #133: add-on feature UI appears only while installed and
    // enabled; manual translation tracks/load file stay core.
    void installedOnlyFeatureUi()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins *plugins = Plugins::instance();
        plugins->refresh();
        QVERIFY(!plugins->translationAvailable() && !plugins->contextAvailable() && !plugins->speechAvailable() &&
                !plugins->subtitleSearchAvailable());

        QQuickItem *translateRow = m_window->findChild<QQuickItem *>(QStringLiteral("translateSwitchRow"));
        // Settings and the dictionary popup load on first use (#178).
        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettings"));
        QObject *settings = m_window->findChild<QObject *>(QStringLiteral("settingsDialog"));
        QVERIFY(settings);
        QVERIFY(QMetaObject::invokeMethod(settings, "close"));
        QTest::qWait(300);
        QObject *subtitleMenu = m_window->findChild<QObject *>(QStringLiteral("subtitleMenu"));
        QObject *translationMenu = m_window->findChild<QObject *>(QStringLiteral("translationMenu"));
        QVERIFY(QMetaObject::invokeMethod(m_window, "openWord", Q_ARG(QVariant, QStringLiteral("Hello")),
                                          Q_ARG(QVariant, QPointF(400, 400)), Q_ARG(QVariant, -1)));
        QTRY_VERIFY(m_session->dictionaryOpen());
        QQuickItem *contextSection = m_window->findChild<QQuickItem *>(QStringLiteral("dictionaryContext"));
        QVERIFY(translateRow && subtitleMenu && translationMenu && contextSection);
        key(Qt::Key_Escape);
        QTRY_VERIFY(!m_session->dictionaryOpen());
        const auto pageIds = [&] {
            QStringList ids;
            for (const QVariant &page : settings->property("pages").toList())
                ids << page.toMap().value(QStringLiteral("id")).toString();
            return ids;
        };
        QVERIFY(!translateRow->property("visible").toBool());
        QVERIFY(pageIds().contains(QStringLiteral("languages")));
        QVERIFY(pageIds().contains(QStringLiteral("words")));
        QVERIFY(pageIds().contains(QStringLiteral("subtitles")));
        // Backup is always one of the eight sections; with no backup
        // add-on it shows the "Add" or "See Pro" line instead.
        QVERIFY(pageIds().contains(QStringLiteral("backup")));
        for (const char *id : {"languages", "watching", "subtitles", "words", "practice", "look", "help"})
            QVERIFY2(pageIds().contains(QLatin1String(id)), id);
        QVERIFY(!pageIds().contains(QStringLiteral("installed")));
        QVERIFY(!subtitleMenu->property("footerLabels")
                     .toStringList()
                     .join(u' ')
                     .contains(QStringLiteral("Make subtitles")));
        // No subtitle-search add-on: no Find subtitles entry, but manual
        // Load subtitle file (core) always stays (#141).
        QVERIFY(!subtitleMenu->property("footerLabels")
                     .toStringList()
                     .join(u' ')
                     .contains(QStringLiteral("Find subtitles")));
        QVERIFY(subtitleMenu->property("footerLabels")
                    .toStringList()
                    .join(u' ')
                    .contains(QStringLiteral("Load subtitle file")));
        QVERIFY(translationMenu->property("footerLabels").toStringList().join(u' ').contains(QStringLiteral("Load")));
        for (const QVariant &option : translationMenu->property("options").toList())
            QVERIFY(option.toMap().value(QStringLiteral("key")).toString() != QStringLiteral("auto"));
        QVERIFY(!contextSection->property("visible").toBool());
        // Popup bindings wake when the card opens.
        QVERIFY(QMetaObject::invokeMethod(m_window, "openWord", Q_ARG(QVariant, QStringLiteral("Hello")),
                                          Q_ARG(QVariant, QPointF(400, 400)), Q_ARG(QVariant, -1)));
        QTRY_VERIFY(m_session->dictionaryOpen());
        QVERIFY(!contextSection->property("visible").toBool());
        key(Qt::Key_Escape);
        QTRY_VERIFY(!m_session->dictionaryOpen());

        const auto writePlugin = [&](const QString &folder, const QByteArray &manifest,
                                     const QString &entry = QStringLiteral("main.py")) {
            const QString pluginDir = dir.filePath(folder);
            QVERIFY(QDir().mkpath(pluginDir));
            QFile manifestFile(pluginDir + QStringLiteral("/plugin.json"));
            QVERIFY(manifestFile.open(QIODevice::WriteOnly));
            QCOMPARE(manifestFile.write(manifest), manifest.size());
            QFile entryFile(pluginDir + u'/' + entry);
            QVERIFY(entryFile.open(QIODevice::WriteOnly));
            entryFile.write(
                "import sys,json; sys.stdin.read(); print(json.dumps({\"ok\":True,\"text\":\"fixture\"}))\n");
        };
        writePlugin(QStringLiteral("test.translate"),
                    R"({"id":"test.translate","name":"Translator","version":"1.0.0","apiVersion":1,)"
                    R"("type":"translate","hosts":[],"entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("test.context"),
                    R"({"id":"test.context","name":"Context","version":"1.0.0","apiVersion":1,)"
                    R"("type":"context","hosts":[],"entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("test.subsearch"),
                    R"({"id":"test.subsearch","name":"Sub Search","version":"1.0.0","apiVersion":1,)"
                    R"("type":"subtitle-search","hosts":[],"entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("test.backup"),
                    R"({"id":"test.backup","name":"Backup","version":"1.0.0","apiVersion":1,)"
                    R"("type":"backup","hosts":[],"entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("whisper"),
                    R"({"id":"whisper","name":"Speech","version":"1.0.0","apiVersion":1,)"
                    R"("type":"speech","hosts":[],"entry":{"type":"executable","file":"langplayer-whisper-plugin"}})",
#ifdef Q_OS_WIN
                    QStringLiteral("langplayer-whisper-plugin.exe"));
#else
                    QStringLiteral("langplayer-whisper-plugin"));
#endif
        plugins->refresh();
        // A previous run of this test disabled these fixture ids.
        plugins->setEnabled(QStringLiteral("test.translate"), true);
        plugins->setEnabled(QStringLiteral("test.context"), true);
        plugins->setEnabled(QStringLiteral("whisper"), true);
        plugins->setEnabled(QStringLiteral("test.backup"), true);
        plugins->setEnabled(QStringLiteral("test.subsearch"), true);
        QTRY_VERIFY(translateRow->property("visible").toBool());
        // Old pages are now parts of the job sections, which always show.
        QVERIFY(pageIds().contains(QStringLiteral("languages")));
        QVERIFY(pageIds().contains(QStringLiteral("words")));
        QVERIFY(pageIds().contains(QStringLiteral("subtitles")));
        QVERIFY(pageIds().contains(QStringLiteral("backup")));
        QVERIFY(subtitleMenu->property("footerLabels")
                    .toStringList()
                    .join(u' ')
                    .contains(QStringLiteral("Make subtitles")));
        QVERIFY(subtitleMenu->property("footerLabels")
                    .toStringList()
                    .join(u' ')
                    .contains(QStringLiteral("Find subtitles")));
        bool hasAuto = false;
        for (const QVariant &option : translationMenu->property("options").toList())
            hasAuto = hasAuto || option.toMap().value(QStringLiteral("key")).toString() == QStringLiteral("auto");
        QVERIFY(hasAuto);
        QVERIFY(QMetaObject::invokeMethod(m_window, "openWord", Q_ARG(QVariant, QStringLiteral("Hello")),
                                          Q_ARG(QVariant, QPointF(400, 400)), Q_ARG(QVariant, -1)));
        QTRY_VERIFY(m_session->dictionaryOpen());
        QTRY_VERIFY(contextSection->property("visible").toBool());
        key(Qt::Key_Escape);
        QTRY_VERIFY(!m_session->dictionaryOpen());
        QVERIFY(!m_window->grabWindow().isNull());

        plugins->setEnabled(QStringLiteral("test.translate"), false);
        plugins->setEnabled(QStringLiteral("test.context"), false);
        plugins->setEnabled(QStringLiteral("whisper"), false);
        plugins->setEnabled(QStringLiteral("test.backup"), false);
        plugins->setEnabled(QStringLiteral("test.subsearch"), false);
        QTRY_VERIFY(!translateRow->isVisible());
        QVERIFY(pageIds().contains(QStringLiteral("languages")));
        QVERIFY(pageIds().contains(QStringLiteral("words")));
        QVERIFY(pageIds().contains(QStringLiteral("subtitles")));
        // Backup is always one of the eight sections; with no backup
        // add-on it shows the "Add" or "See Pro" line instead.
        QVERIFY(pageIds().contains(QStringLiteral("backup")));
        for (const char *id : {"languages", "watching", "subtitles", "words", "practice", "look", "help"})
            QVERIFY2(pageIds().contains(QLatin1String(id)), id);
        QVERIFY(!pageIds().contains(QStringLiteral("installed")));
        QVERIFY(!contextSection->property("visible").toBool());
        QVERIFY(!subtitleMenu->property("footerLabels")
                     .toStringList()
                     .join(u' ')
                     .contains(QStringLiteral("Find subtitles")));

        plugins->removePlugin(QStringLiteral("test.subsearch"));
        plugins->removePlugin(QStringLiteral("test.translate"));
        plugins->removePlugin(QStringLiteral("test.context"));
        plugins->removePlugin(QStringLiteral("whisper"));
        plugins->removePlugin(QStringLiteral("test.backup"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        plugins->refresh();
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void themePlugins() { themePluginsCheck(m_window, m_warnings); }

    // Issue #165: only a sane remaining-downloads counter is kept for
    // Settings; a missing or hostile quota object shows nothing.
    void subtitleQuotaValidation()
    {
        const QVariantMap quota = Plugins::validatedSubtitleQuota(
            QJsonDocument::fromJson(
                R"JSON({"quota":{"remaining":17,"used":3,"resetTimeUtc":"2026-12-31T23:59:59.999Z"}})JSON")
                .object(),
            QStringLiteral("org.langplayer.subtitles.opensubtitles"));
        QCOMPARE(quota.value(QStringLiteral("remaining")).toLongLong(), 17LL);
        QCOMPARE(quota.value(QStringLiteral("used")).toLongLong(), 3LL);
        QVERIFY(quota.value(QStringLiteral("known")).toBool());
        QVERIFY(Plugins::validatedSubtitleQuota(QJsonObject{}, QStringLiteral("x")).isEmpty());
        const QVariantMap clamped = Plugins::validatedSubtitleQuota(
            QJsonDocument::fromJson(R"JSON({"quota":{"remaining":-5,"used":99999999}})JSON").object(),
            QStringLiteral("x"));
        QCOMPARE(clamped.value(QStringLiteral("remaining")).toLongLong(), 0LL);
        QCOMPARE(clamped.value(QStringLiteral("used")).toLongLong(), 1000000LL);
    }

    // OpenSubtitles asks for no key: an own key stored by an older
    // version is deleted on refresh and never sent again, while the
    // add-on itself stays installed with no settings fields (its
    // downloads-left counter and Test connection live in Installed
    // plugins without a key field).
    void openSubtitlesStoredKeyRemoved()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const QString id = QStringLiteral("org.langplayer.subtitles.opensubtitles");
        const QString pluginDir = dir.filePath(id);
        QVERIFY(QDir().mkpath(pluginDir));
        QFile entry(pluginDir + QStringLiteral("/main.py"));
        QVERIFY(entry.open(QIODevice::WriteOnly));
        entry.write("print('{\"ok\": true}')\n");
        entry.close();
        QFile manifest(pluginDir + QStringLiteral("/plugin.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        const QJsonObject manifestObject{
            {QStringLiteral("id"), id},
            {QStringLiteral("name"), QStringLiteral("OpenSubtitles")},
            {QStringLiteral("version"), QStringLiteral("1.1.0")},
            {QStringLiteral("apiVersion"), 1},
            {QStringLiteral("type"), QStringLiteral("subtitle-search")},
            {QStringLiteral("hosts"), QJsonArray{}},
            {QStringLiteral("permissions"), QJsonArray{QStringLiteral("network")}},
            {QStringLiteral("settings"), QJsonArray{}},
            {QStringLiteral("entry"), QJsonObject{{QStringLiteral("type"), QStringLiteral("python")},
                                                  {QStringLiteral("file"), QStringLiteral("main.py")}}}};
        const QByteArray json = QJsonDocument(manifestObject).toJson();
        QCOMPARE(manifest.write(json), json.size());
        manifest.close();

        QSettings stored;
        stored.setValue(QStringLiteral("pluginSettings/%1/apiKey").arg(id), QStringLiteral("old-own-key"));
        stored.sync();
        Plugins *plugins = Plugins::instance();
        plugins->refresh();
        QVERIFY(!QSettings().contains(QStringLiteral("pluginSettings/%1/apiKey").arg(id)));
        bool found = false;
        for (const QVariant &item : plugins->plugins()) {
            const QVariantMap plugin = item.toMap();
            if (plugin.value(QStringLiteral("id")).toString() != id)
                continue;
            found = true;
            QVERIFY(plugin.value(QStringLiteral("settings")).toList().isEmpty());
            QVERIFY(!plugin.value(QStringLiteral("settingValues")).toMap().contains(QStringLiteral("apiKey")));
        }
        QVERIFY(found);
        plugins->removePlugin(id);
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        plugins->refresh();
    }

    // Issue #162: Tokyo Night / Catppuccin lost their Glass variant;
    // Glass is its own theme. A stored variant=glass on one of those
    // themes moves to the Glass theme when it is installed and enabled,
    // otherwise resets to the first variant of the theme. Dropdown popups
    // stay near-opaque over Glass.
    void glassVariantMigration()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins *plugins = Plugins::instance();
        AppSettings *settings = AppSettings::instance();
        const auto writeTheme = [&](const QString &id, const QString &name, const QByteArray &variants,
                                    const QByteArray &options, const QString &fallback) {
            const QString themeDir = dir.filePath(id);
            QVERIFY(QDir().mkpath(themeDir));
            QFile manifest(themeDir + QStringLiteral("/plugin.json"));
            QVERIFY(manifest.open(QIODevice::WriteOnly));
            const QJsonObject manifestObject{
                {QStringLiteral("id"), id},
                {QStringLiteral("name"), name},
                {QStringLiteral("version"), QStringLiteral("2.0.0")},
                {QStringLiteral("apiVersion"), 1},
                {QStringLiteral("type"), QStringLiteral("theme")},
                {QStringLiteral("hosts"), QJsonArray{}},
                {QStringLiteral("permissions"), QJsonArray{}},
                {QStringLiteral("settings"),
                 QJsonArray{QJsonObject{{QStringLiteral("key"), QStringLiteral("variant")},
                                        {QStringLiteral("label"), QStringLiteral("Variant")},
                                        {QStringLiteral("type"), QStringLiteral("choice")},
                                        {QStringLiteral("default"), fallback},
                                        {QStringLiteral("options"), QJsonDocument::fromJson(options).array()}}}},
                {QStringLiteral("theme"),
                 QJsonObject{{QStringLiteral("variants"), QJsonDocument::fromJson(variants).array()}}}};
            const QByteArray json = QJsonDocument(manifestObject).toJson();
            QCOMPARE(manifest.write(json), json.size());
        };
        const QByteArray dark =
            R"({"bg":"#1a1b26","panel":"#24283b","text":"#c0caf5","muted":"#9aa5ce","accent":"#7aa2f7"})";
        const QByteArray light =
            R"({"bg":"#e1e2e7","panel":"#eceef4","text":"#3760bf","muted":"#6172b0","accent":"#2e7de9"})";
        writeTheme(QStringLiteral("org.langplayer.theme.tokyo"), QStringLiteral("Tokyo Night"),
                   QByteArray(R"([{"id":"night","label":"Night","mode":"dark","colors":)") + dark +
                       R"(},{"id":"storm","label":"Storm","mode":"dark","colors":)" + dark + "}]",
                   R"([{"value":"night","label":"Night"},{"value":"storm","label":"Storm"}])", QStringLiteral("night"));
        writeTheme(QStringLiteral("org.langplayer.theme.catppuccin"), QStringLiteral("Catppuccin"),
                   QByteArray(R"([{"id":"mocha","label":"Mocha","mode":"dark","colors":)") + dark +
                       R"(},{"id":"latte","label":"Latte","mode":"light","colors":)" + light + "}]",
                   R"([{"value":"mocha","label":"Mocha"},{"value":"latte","label":"Latte"}])", QStringLiteral("mocha"));
        writeTheme(QStringLiteral("org.langplayer.theme.glass"), QStringLiteral("Glass"),
                   R"([{"id":"glass","label":"Glass","mode":"dark","glass":true,"colors":)"
                   R"({"bg":"#14151f","panel":"#66242a3f","panel2":"#59292e42","text":"#e8ecff",)"
                   R"("muted":"#b8c2e8","accent":"#8ab4ff"}}])",
                   R"([{"value":"glass","label":"Glass"}])", QStringLiteral("glass"));
        plugins->refresh();
        plugins->setEnabled(QStringLiteral("org.langplayer.theme.tokyo"), true);
        plugins->setEnabled(QStringLiteral("org.langplayer.theme.catppuccin"), true);
        plugins->setEnabled(QStringLiteral("org.langplayer.theme.glass"), true);

        // Tokyo + stored glass variant, Glass theme present: move to it,
        // and reset the Tokyo variant so it never migrates twice.
        QSettings stored;
        stored.setValue(QStringLiteral("pluginSettings/org.langplayer.theme.tokyo/variant"), QStringLiteral("glass"));
        stored.sync();
        settings->setActiveThemeId(QStringLiteral("org.langplayer.theme.tokyo"));
        plugins->refresh();
        QCOMPARE(settings->activeThemeId(), QStringLiteral("org.langplayer.theme.glass"));
        QCOMPARE(plugins->activeTheme().value(QStringLiteral("id")).toString(),
                 QStringLiteral("org.langplayer.theme.glass"));
        QVERIFY(plugins->activeTheme().value(QStringLiteral("glass")).toBool());
        QCOMPARE(QSettings().value(QStringLiteral("pluginSettings/org.langplayer.theme.tokyo/variant")).toString(),
                 QStringLiteral("night"));

        // Dropdown popup is near-opaque over Glass (#162).
        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("appearance"))));
        QList<QQuickItem *> pickers;
        collectItems(m_window->contentItem(), QStringLiteral("themeAddonPicker"), pickers);
        QVERIFY(!pickers.isEmpty());
        QObject *popup = pickers.first()->property("popup").value<QObject *>();
        QVERIFY(popup);
        QQuickItem *popupBg = qvariant_cast<QQuickItem *>(popup->property("background"));
        QVERIFY(popupBg);
        QVERIFY(popupBg->property("color").value<QColor>().alphaF() >= 0.96);
        QTRY_COMPARE(pickers.first()->property("displayText").toString(), QStringLiteral("Glass"));
        QObject *settingsDialog = m_window->findChild<QObject *>(QStringLiteral("settingsDialog"));
        QVERIFY(settingsDialog);
        QVERIFY(QMetaObject::invokeMethod(settingsDialog, "close"));
        QTest::qWait(300);

        // Glass theme switched off: variant resets to the first variant,
        // the active theme itself stays.
        plugins->setEnabled(QStringLiteral("org.langplayer.theme.glass"), false);
        stored.setValue(QStringLiteral("pluginSettings/org.langplayer.theme.catppuccin/variant"),
                        QStringLiteral("glass"));
        stored.sync();
        settings->setActiveThemeId(QStringLiteral("org.langplayer.theme.catppuccin"));
        plugins->refresh();
        QCOMPARE(settings->activeThemeId(), QStringLiteral("org.langplayer.theme.catppuccin"));
        QCOMPARE(QSettings().value(QStringLiteral("pluginSettings/org.langplayer.theme.catppuccin/variant")).toString(),
                 QStringLiteral("mocha"));
        QCOMPARE(plugins->activeTheme().value(QStringLiteral("variantId")).toString(), QStringLiteral("mocha"));

        // A still-valid variant is left alone.
        plugins->setPluginSetting(QStringLiteral("org.langplayer.theme.tokyo"), QStringLiteral("variant"),
                                  QStringLiteral("storm"));
        settings->setActiveThemeId(QStringLiteral("org.langplayer.theme.tokyo"));
        plugins->refresh();
        QCOMPARE(settings->activeThemeId(), QStringLiteral("org.langplayer.theme.tokyo"));
        QCOMPARE(plugins->activeTheme().value(QStringLiteral("variantId")).toString(), QStringLiteral("storm"));

        settings->setActiveThemeId(QString());
        plugins->removePlugin(QStringLiteral("org.langplayer.theme.tokyo"));
        plugins->removePlugin(QStringLiteral("org.langplayer.theme.catppuccin"));
        plugins->removePlugin(QStringLiteral("org.langplayer.theme.glass"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        plugins->refresh();
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    // Issue #161: Computer voice / Piper choice, per-language voice
    // download/remove, speak never auto-downloads, Piper removed falls
    // back to the computer voice.
    void voiceProviderAndLanguages()
    {
        // Status-answer validation: bad codes and duplicates dropped.
        const QVariantList validated = Plugins::validatedVoiceLanguages(
            {{QStringLiteral("ok"), true},
             {QStringLiteral("languages"),
              QJsonArray{QJsonObject{{QStringLiteral("code"), QStringLiteral("en")},
                                     {QStringLiteral("name"), QStringLiteral("English")},
                                     {QStringLiteral("sizeBytes"), 62914560},
                                     {QStringLiteral("downloaded"), false}},
                         QJsonObject{{QStringLiteral("code"), QStringLiteral("bad code!")},
                                     {QStringLiteral("name"), QStringLiteral("Bad")}},
                         QJsonObject{{QStringLiteral("code"), QStringLiteral("EN")},
                                     {QStringLiteral("name"), QStringLiteral("Duplicate")}}}}},
            QStringLiteral("test.voice"), QStringLiteral("Piper Voices"));
        QCOMPARE(validated.size(), 1);
        QCOMPARE(validated.first().toMap().value(QStringLiteral("sizeBytes")).toLongLong(), qint64(62914560));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins *plugins = Plugins::instance();
        AppSettings *settings = AppSettings::instance();
        settings->setSpeechProvider(QStringLiteral("system"));
        const QString pluginDir = dir.filePath(QStringLiteral("test.voice"));
        QVERIFY(QDir().mkpath(pluginDir));
        const auto write = [](const QString &path, const QByteArray &bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(write(pluginDir + QStringLiteral("/plugin.json"),
                      R"({"id":"test.voice","name":"Piper Voices","version":"1.0.0","apiVersion":1,)"
                      R"("type":"voice","hosts":[],"languages":["en","es"],)"
                      R"("entry":{"type":"python","file":"main.py"}})"));
        QVERIFY(write(pluginDir + QStringLiteral("/main.py"),
                      "import json, os, sys\n"
                      "req = json.loads(sys.stdin.read() or '{}')\n"
                      "action = req.get('action')\n"
                      "open('requests.log', 'a').write(action + ':' + (req.get('lang') or '') + '\\n')\n"
                      "state = json.load(open('state.json')) if os.path.exists('state.json') else {}\n"
                      "langs = [{'code': 'en', 'name': 'English', 'sizeBytes': 62914560,\n"
                      "          'downloaded': bool(state.get('en'))},\n"
                      "         {'code': 'es', 'name': 'Spanish', 'sizeBytes': 52428800,\n"
                      "          'downloaded': bool(state.get('es'))}]\n"
                      "if action == 'status':\n"
                      "    print(json.dumps({'ok': True, 'languages': langs}))\n"
                      "elif action in ('download', 'remove'):\n"
                      "    state[req['lang']] = action == 'download'\n"
                      "    json.dump(state, open('state.json', 'w'))\n"
                      "    print(json.dumps({'ok': True}))\n"
                      "elif action == 'speak':\n"
                      "    if state.get(req.get('lang')):\n"
                      "        print(json.dumps({'ok': True}))\n"
                      "    else:\n"
                      "        print(json.dumps({'error': 'speak',\n"
                      "                          'message': 'The voice is not downloaded yet.'}))\n"
                      "else:\n"
                      "    print(json.dumps({'ok': True}))\n"));
        QVERIFY(write(pluginDir + QStringLiteral("/state.json"), R"({"es": true})"));
        plugins->refresh();
        plugins->setEnabled(QStringLiteral("test.voice"), true);
        QVERIFY(plugins->voiceAvailable());

        const auto requests = [&] {
            QFile log(pluginDir + QStringLiteral("/requests.log"));
            return log.open(QIODevice::ReadOnly) ? QString::fromUtf8(log.readAll()) : QString();
        };
        const auto downloaded = [&](const QString &code) {
            for (const QVariant &row : plugins->voiceLanguages())
                if (row.toMap().value(QStringLiteral("code")).toString() == code)
                    return row.toMap().value(QStringLiteral("downloaded")).toBool();
            return false;
        };

        // Status: both languages with sizes, only Spanish downloaded.
        plugins->refreshVoiceLanguages();
        QTRY_VERIFY(!plugins->voiceBusy() && plugins->voiceLanguages().size() == 2);
        QVERIFY(!downloaded(QStringLiteral("en")));
        QVERIFY(downloaded(QStringLiteral("es")));
        QVERIFY(requests().contains(QStringLiteral("status:")));

        // An unlisted language is never asked for.
        plugins->downloadVoice(QStringLiteral("fr"));
        QVERIFY(!plugins->voiceBusy());
        QVERIFY(!requests().contains(QStringLiteral("download:fr")));

        // Download then remove English; the list refreshes each time.
        plugins->downloadVoice(QStringLiteral("en"));
        QTRY_VERIFY(!plugins->voiceBusy() && downloaded(QStringLiteral("en")));
        QVERIFY(plugins->voiceStatus().contains(QStringLiteral("ready")));
        plugins->removeVoice(QStringLiteral("en"));
        QTRY_VERIFY(!plugins->voiceBusy() && !downloaded(QStringLiteral("en")));
        QVERIFY(requests().contains(QStringLiteral("download:en")));
        QVERIFY(requests().contains(QStringLiteral("remove:en")));

        // Chooser: Computer voice and Piper voice while installed.
        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("dictionary"))));
        QList<QQuickItem *> choosers;
        collectItems(m_window->contentItem(), QStringLiteral("speechProviderPicker"), choosers);
        QVERIFY(!choosers.isEmpty());
        QQuickItem *chooser = choosers.first();
        QTRY_COMPARE(chooser->property("count").toInt(), 2);
        QTRY_COMPARE(chooser->property("displayText").toString(), QStringLiteral("Computer voice"));
        settings->setSpeechProvider(QStringLiteral("test.voice"));
        QTRY_COMPARE(chooser->property("currentIndex").toInt(), 1);
        QTRY_COMPARE(chooser->property("displayText").toString(), QStringLiteral("Piper Voices"));
        settings->setSpeechProvider(QStringLiteral("voice"));
        plugins->refresh();
        QTRY_COMPARE(settings->speechProvider(), QStringLiteral("test.voice"));
        QTRY_COMPARE(chooser->property("displayText").toString(), QStringLiteral("Piper Voices"));
        QObject *settingsDialog = m_window->findChild<QObject *>(QStringLiteral("settingsDialog"));
        QVERIFY(settingsDialog);
        // The voice add-on rows live in the Words section now.
        QStringList pageIds;
        for (const QVariant &page : settingsDialog->property("pages").toList())
            pageIds << page.toMap().value(QStringLiteral("id")).toString();
        QVERIFY(pageIds.contains(QStringLiteral("words")));
        QVERIFY(!pageIds.contains(QStringLiteral("installed")));
        QVERIFY(QMetaObject::invokeMethod(settingsDialog, "close"));
        QTest::qWait(300);

        WordLookup *lookup = m_session->lookup();
        // Computer voice chosen: the Piper add-on is never called.
        settings->setSpeechProvider(QStringLiteral("system"));
        lookup->speakWord(QStringLiteral("hola"), QStringLiteral("es"));
        QTest::qWait(400);
        QVERIFY(!requests().contains(QStringLiteral("speak:")));
        // Piper chosen and downloaded: the add-on speaks.
        settings->setSpeechProvider(QStringLiteral("test.voice"));
        lookup->speakWord(QStringLiteral("hola"), QStringLiteral("es"));
        QTRY_VERIFY(requests().contains(QStringLiteral("speak:es")));
        QTRY_VERIFY(lookup->speechError().isEmpty());
        // Piper chosen, English not downloaded: plain error pointing at
        // Settings → Words, and no download is started by speaking.
        const int downloadsBefore = requests().count(QStringLiteral("download:"));
        lookup->speakWord(QStringLiteral("hello"), QStringLiteral("en"));
        QTRY_VERIFY(lookup->speechError().contains(QStringLiteral("Settings → Words")));
        QVERIFY(lookup->speechError().contains(QStringLiteral("not downloaded")));
        QCOMPARE(requests().count(QStringLiteral("download:")), downloadsBefore);
        QVERIFY(!downloaded(QStringLiteral("en")));
        // Piper switched off: computer voice fallback, choice kept, and
        // the chooser offers Computer voice only.
        plugins->setEnabled(QStringLiteral("test.voice"), false);
        QVERIFY(!plugins->voiceAvailable());
        QCOMPARE(settings->speechProvider(), QStringLiteral("test.voice"));
        const int speaksBefore = requests().count(QStringLiteral("speak:"));
        lookup->speakWord(QStringLiteral("hola"), QStringLiteral("es"));
        QTest::qWait(400);
        QCOMPARE(requests().count(QStringLiteral("speak:")), speaksBefore);
        QVERIFY(!lookup->speechError().contains(QStringLiteral("Settings → Words")));
        // Disabling the add-on changes the Words section, so
        // Settings recreates its sections: find the chooser again
        // instead of trusting the earlier item pointer.
        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("dictionary"))));
        choosers.clear();
        collectItems(m_window->contentItem(), QStringLiteral("speechProviderPicker"), choosers);
        QVERIFY(!choosers.isEmpty());
        chooser = choosers.first();
        QTRY_COMPARE(chooser->property("count").toInt(), 1);
        QTRY_COMPARE(chooser->property("displayText").toString(), QStringLiteral("Computer voice"));
        QVERIFY(QMetaObject::invokeMethod(settingsDialog, "close"));
        QTest::qWait(300);

        settings->setSpeechProvider(QStringLiteral("system"));
        plugins->removePlugin(QStringLiteral("test.voice"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        plugins->refresh();
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    // Issue #253: the published Piper manifest beside a second voice
    // add-on. Each shows its own languages, and Download, Remove and
    // Refresh reach only the add-on whose row was pressed.
    void publishedVoiceManifestDownloads()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const auto write = [&](const QString &path, const QByteArray &bytes) {
            QDir().mkpath(QFileInfo(dir.filePath(path)).absolutePath());
            QFile file(dir.filePath(path));
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        // Answers like the real add-on, from the voices its own manifest
        // lists, without downloading anything.
        const QByteArray script = R"PY(import json, os, sys
req = json.loads(sys.stdin.read() or "{}")
action = req.get("action")
open("requests.log", "a").write(action + ":" + (req.get("lang") or "") + "\n")
have = json.load(open("have.json")) if os.path.exists("have.json") else []
if action == "download":
    have.append(req["lang"])
elif action == "remove":
    have.remove(req["lang"])
json.dump(have, open("have.json", "w"))
voices = json.load(open("plugin.json", encoding="utf-8"))["voiceCatalogue"]["voices"]
print(json.dumps({"ok": True, "languages": [
    {"code": v["language"], "name": v["label"], "sizeBytes": v["size"] + v["configSize"],
     "downloaded": v["language"] in have} for v in voices]}))
)PY";
        QFile published(QStringLiteral(LANGPLAYER_ADDON_MANIFESTS_DIR "/piper-1.1.1.json"));
        QVERIFY(published.open(QIODevice::ReadOnly));
        QVERIFY(write(QStringLiteral("piper/plugin.json"), published.readAll()));
        QVERIFY(write(QStringLiteral("piper/main.py"), script));
        QVERIFY(write(QStringLiteral("studio/plugin.json"),
                      R"({"id":"studio","name":"Studio voices","version":"1.0.0","apiVersion":1,"type":"voice",)"
                      R"("hosts":[],"capabilities":["downloadableVoices"],"voiceCatalogue":{"voices":[)"
                      R"({"language":"bn","label":"Bangla","size":4000000,"configSize":10},)"
                      R"({"language":"ja","label":"Japanese","size":5000000,"configSize":10}]},)"
                      R"("entry":{"type":"python","file":"main.py"}})"));
        QVERIFY(write(QStringLiteral("studio/main.py"), script));
        Plugins *plugins = Plugins::instance();
        plugins->refresh();
        plugins->setEnabled(QStringLiteral("piper"), true);
        plugins->setEnabled(QStringLiteral("studio"), true);

        const auto button = [&](const char *name) {
            QList<QQuickItem *> found;
            collectItems(m_window->contentItem(), QString::fromLatin1(name), found);
            return found.size() == 1 ? found.first() : nullptr;
        };
        const auto shown = [&](const char *name) {
            const QQuickItem *item = button(name);
            return item && item->isVisible() && item->height() > 0;
        };
        const auto ready = [&](const char *name) { return shown(name) && button(name)->isEnabled(); };
        const auto press = [&](const char *name) { return QMetaObject::invokeMethod(button(name), "click"); };
        const auto asked = [&](const char *id, const char *request) {
            QFile log(dir.filePath(QString::fromLatin1(id) + QStringLiteral("/requests.log")));
            return log.open(QIODevice::ReadOnly) ? log.readAll().count(request) : 0;
        };

        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("installed"))));
        for (const char *code : {"en", "es", "de", "fr", "bn", "ur"}) {
            QTRY_VERIFY2(shown((QByteArray("voiceDownload_piper_") + code).constData()), code);
            QVERIFY(!shown((QByteArray("voiceRemove_piper_") + code).constData()));
        }
        QTRY_VERIFY(shown("voiceDownload_studio_bn"));
        QVERIFY(shown("voiceDownload_studio_ja"));
        QVERIFY(!button("voiceDownload_studio_en"));

        QTRY_VERIFY(ready("voiceDownload_piper_bn"));
        QVERIFY(press("voiceDownload_piper_bn"));
        QTRY_VERIFY(shown("voiceRemove_piper_bn"));
        QVERIFY(!shown("voiceDownload_piper_bn"));
        QCOMPARE(asked("piper", "download:bn"), 1);
        QVERIFY(shown("voiceDownload_studio_bn"));
        QCOMPARE(asked("studio", "download:"), 0);

        QTRY_VERIFY(ready("voiceDownload_studio_bn"));
        QVERIFY(press("voiceDownload_studio_bn"));
        QTRY_VERIFY(shown("voiceRemove_studio_bn"));
        QCOMPARE(asked("studio", "download:bn"), 1);

        QTRY_VERIFY(ready("voiceRemove_piper_bn"));
        QVERIFY(press("voiceRemove_piper_bn"));
        QTRY_VERIFY(shown("voiceDownload_piper_bn"));
        QCOMPARE(asked("piper", "remove:bn"), 1);
        QVERIFY(shown("voiceRemove_studio_bn"));
        QCOMPARE(asked("studio", "remove:"), 0);

        QTRY_VERIFY(ready("voiceRefresh_piper") && ready("voiceRefresh_studio"));
        const auto piperChecks = asked("piper", "status:");
        const auto studioChecks = asked("studio", "status:");
        QVERIFY(press("voiceRefresh_studio"));
        QTRY_COMPARE(asked("studio", "status:"), studioChecks + 1);
        QTRY_VERIFY(ready("voiceRefresh_studio"));
        QCOMPARE(asked("piper", "status:"), piperChecks);

        QObject *settingsDialog = m_window->findChild<QObject *>(QStringLiteral("settingsDialog"));
        QVERIFY(settingsDialog);
        QVERIFY(QMetaObject::invokeMethod(settingsDialog, "close"));
        QTest::qWait(300);
        plugins->removePlugin(QStringLiteral("piper"));
        plugins->removePlugin(QStringLiteral("studio"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        plugins->refresh();
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    // The line of live messages beside Close, on its own: which message
    // shows, what clears itself and what waits for the user.
    void statusLineOrderAndClearing()
    {
        QQmlComponent component(m_engine);
        component.setData("import LangPlayer\nStatusLine { width: 560; clearAfter: 100 }", QUrl());
        QScopedPointer<QObject> line(component.create());
        QVERIFY2(line, qPrintable(component.errorString()));
        int serial = 0;
        const auto message = [&](const char *key, const QString &text, const char *kind, int percent = -1) {
            return QVariantMap{{QStringLiteral("key"), QString::fromLatin1(key)},
                               {QStringLiteral("text"), text},
                               {QStringLiteral("busy"), qstrcmp(kind, "busy") == 0},
                               {QStringLiteral("problem"), qstrcmp(kind, "problem") == 0},
                               {QStringLiteral("percent"), percent},
                               {QStringLiteral("serial"), ++serial}};
        };
        const auto text = [&] { return line->property("text").toString(); };
        const auto send = [&](const QVariantList &entries) { line->setProperty("entries", entries); };

        QVariantMap bangla = message("voice", QStringLiteral("Downloading Bangla"), "busy");
        send({bangla});
        QTRY_COMPARE(text(), QStringLiteral("Downloading Bangla"));
        bangla.insert(QStringLiteral("percent"), 42);
        send({bangla});
        QTRY_COMPARE(text(), QStringLiteral("Downloading Bangla 42%"));

        // A second job: its message shows, then the first one is back.
        QVariantMap pack = message("pack", QStringLiteral("Downloading pack"), "busy");
        send({bangla, pack});
        QTRY_COMPARE(text(), QStringLiteral("Downloading pack"));
        // More progress on the older job does not take the line over.
        bangla.insert(QStringLiteral("percent"), 50);
        send({bangla, pack});
        QTest::qWait(50);
        QCOMPARE(text(), QStringLiteral("Downloading pack"));
        pack = message("pack", QStringLiteral("Pack ready"), "done");
        send({bangla, pack});
        QTRY_COMPARE(text(), QStringLiteral("Pack ready"));
        QTRY_COMPARE(text(), QStringLiteral("Downloading Bangla 50%"));

        // A problem waits. A new job covers it for a while, never for good.
        bangla = message("voice", QStringLiteral("Bangla failed"), "problem");
        send({bangla, pack});
        QTRY_COMPARE(text(), QStringLiteral("Bangla failed"));
        QVERIFY(line->property("problem").toBool());
        QTest::qWait(1200);
        QCOMPARE(text(), QStringLiteral("Bangla failed"));
        pack = message("pack", QStringLiteral("Pack again"), "done");
        send({bangla, pack});
        QTRY_COMPARE(text(), QStringLiteral("Pack again"));
        QTRY_COMPARE(text(), QStringLiteral("Bangla failed"));
        // Dismissed: gone, also when another source changes later.
        QVERIFY(QMetaObject::invokeMethod(line.data(), "dismiss"));
        QCOMPARE(text(), QString());
        pack = message("pack", QString(), "done");
        send({bangla, pack});
        QTest::qWait(50);
        QCOMPARE(text(), QString());
        // The same words again are a new problem; a new try replaces it.
        bangla = message("voice", QStringLiteral("Bangla failed"), "problem");
        send({bangla, pack});
        QTRY_COMPARE(text(), QStringLiteral("Bangla failed"));
        bangla = message("voice", QStringLiteral("Downloading Bangla"), "busy");
        send({bangla, pack});
        QTRY_COMPARE(text(), QStringLiteral("Downloading Bangla"));
    }

    void partialDownloadSize()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QDateTime since = QDateTime::currentDateTime().addSecs(-5);
        QCOMPARE(Plugins::partialDownloadBytes(dir.path(), since), qint64(-1));
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("voices")));
        QFile part(dir.filePath(QStringLiteral("voices/bn.onnx.part.123")));
        QVERIFY(part.open(QIODevice::WriteOnly));
        part.write(QByteArray(500, 'x'));
        part.close();
        QCOMPARE(Plugins::partialDownloadBytes(dir.path(), since), qint64(500));
        // Left behind by an older, stopped download.
        QCOMPARE(Plugins::partialDownloadBytes(dir.path(), QDateTime::currentDateTime().addSecs(60)), qint64(-1));
    }

    // Live messages show beside Close on every tab, at the smallest
    // window too, and only there.
    void settingsStatusBesideClose()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        const auto write = [&](const QString &path, const QByteArray &bytes) {
            QDir().mkpath(QFileInfo(dir.filePath(path)).absolutePath());
            QFile file(dir.filePath(path));
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(write(QStringLiteral("plugins/studio/plugin.json"),
                      R"({"id":"studio","name":"Studio voices","version":"1.0.0","apiVersion":1,"type":"voice",)"
                      R"("hosts":[],"capabilities":["downloadableVoices"],)"
                      R"("entry":{"type":"python","file":"main.py"}})"));
        // Writes 42% of the voice, then waits until the test lets it fail.
        QVERIFY(write(QStringLiteral("plugins/studio/main.py"), R"PY(import json, os, sys, time
req = json.loads(sys.stdin.read() or "{}")
if req.get("action") == "download":
    data = os.path.join("..", "..", "plugin-data", "studio")
    os.makedirs(data, exist_ok=True)
    with open(os.path.join(data, "bn.part"), "wb") as f:
        f.write(b"x" * 4200)
    while not os.path.exists("go"):
        time.sleep(0.05)
    print(json.dumps({"error": "message", "message": "no"}))
else:
    print(json.dumps({"ok": True, "languages": [
        {"code": "bn", "name": "Bangla", "sizeBytes": 10000, "downloaded": False}]}))
)PY"));
        Plugins *plugins = Plugins::instance();
        plugins->refresh();
        plugins->setEnabled(QStringLiteral("studio"), true);
        const QSize before = m_window->size();
        m_window->resize(760, 520);
        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("installed"))));
        QObject *dialog = m_window->findChild<QObject *>(QStringLiteral("settingsDialog"));
        QVERIFY(dialog);
        const auto item = [&](const char *name) {
            QList<QQuickItem *> found;
            collectItems(m_window->contentItem(), QString::fromLatin1(name), found);
            return found.size() == 1 ? found.first() : nullptr;
        };
        const auto shownTexts = [&](const QString &text) {
            int count = 0;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *at) {
                if (at->isVisible() && at->inherits("QQuickText") && at->property("text").toString().contains(text))
                    ++count;
                for (QQuickItem *child : at->childItems())
                    walk(child);
            };
            walk(m_window->contentItem());
            return count;
        };
        QTRY_VERIFY(item("voiceDownload_studio_bn") && item("voiceDownload_studio_bn")->isEnabled());
        QQuickItem *bar = item("settingsBottomBar");
        QQuickItem *close = item("settingsCloseButton");
        QQuickItem *message = item("statusLineText");
        QVERIFY(bar && close && message);
        QCOMPARE(bar->height(), 60.0);
        const QRectF closeAt = close->mapRectToScene(close->boundingRect());

        QVERIFY(QMetaObject::invokeMethod(item("voiceDownload_studio_bn"), "click"));
        QTRY_COMPARE(message->property("text").toString(), QStringLiteral("Downloading the Bangla voice… 42%"));
        QCOMPARE(shownTexts(QStringLiteral("Downloading the Bangla voice")), 1);
        for (int tab = 0; tab < 3; ++tab) {
            dialog->setProperty("currentTab", tab);
            QTest::qWait(50);
            QVERIFY(message->isVisible());
            QVERIFY(message->property("text").toString().contains(QStringLiteral("Bangla")));
        }

        QVERIFY(write(QStringLiteral("plugins/studio/go"), "1"));
        QTRY_VERIFY(message->property("text").toString().startsWith(QStringLiteral("Could not download the Bangla")));
        QTRY_VERIFY(!plugins->voiceBusy());
        QTest::qWait(100);
        QVERIFY(item("statusLineDismiss") && item("statusLineDismiss")->isVisible());
        // Two lines, and Close is where it was with nothing over it.
        QCOMPARE(bar->height(), 60.0);
        QCOMPARE(close->mapRectToScene(close->boundingRect()), closeAt);
        QVERIFY(item("statusLineDismiss")->mapRectToScene(item("statusLineDismiss")->boundingRect()).right() <
                closeAt.left());
        QVERIFY(message->height() <= bar->height());
        QVERIFY(QMetaObject::invokeMethod(item("statusLineDismiss"), "click"));
        QTRY_VERIFY(message->property("text").toString().isEmpty());

        // Every service with live messages reaches the line.
        QStringList keys;
        for (const QVariant &entry : dialog->property("statusEntries").toList())
            keys << entry.toMap().value(QStringLiteral("key")).toString();
        for (const char *key :
             {"addons", "registry", "dictionaries", "backup", "google", "update", "account", "speech", "voice:studio"})
            QVERIFY2(keys.contains(QLatin1String(key)), key);

        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTest::qWait(300);
        m_window->resize(before);
        plugins->removePlugin(QStringLiteral("studio"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        plugins->refresh();
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    // Stage 2: old page ids open the new sections, search finds old and
    // new words, and saved settings survive opening every section.
    void plainSettingsStage2()
    {
        QObject *dialog = nullptr;
        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("languages"))));
        dialog = m_window->findChild<QObject *>(QStringLiteral("settingsDialog"));
        QVERIFY(dialog);
        const QList<QPair<QString, QString>> aliases = {{QStringLiteral("translation"), QStringLiteral("languages")},
                                                        {QStringLiteral("playback"), QStringLiteral("watching")},
                                                        {QStringLiteral("asr"), QStringLiteral("subtitles")},
                                                        {QStringLiteral("dictionary"), QStringLiteral("words")},
                                                        {QStringLiteral("context"), QStringLiteral("words")},
                                                        {QStringLiteral("installed"), QStringLiteral("words")},
                                                        {QStringLiteral("appearance"), QStringLiteral("look")},
                                                        {QStringLiteral("about"), QStringLiteral("help")}};
        for (const auto &[old, section] : aliases) {
            QVERIFY(QMetaObject::invokeMethod(dialog, "openPage", Q_ARG(QVariant, old)));
            QTRY_COMPARE(dialog->property("currentSection").toString(), section);
            QCOMPARE(dialog->property("currentTab").toInt(), 0);
        }
        QVERIFY(QMetaObject::invokeMethod(dialog, "openPage", Q_ARG(QVariant, QStringLiteral("plugins"))));
        QCOMPARE(dialog->property("currentTab").toInt(), 1);
        QVERIFY(QMetaObject::invokeMethod(dialog, "openPage", Q_ARG(QVariant, QStringLiteral("pro"))));
        QCOMPARE(dialog->property("currentTab").toInt(), 2);

        const auto sectionsFor = [&](const QString &query) {
            dialog->setProperty("searchText", query);
            QStringList out;
            for (const QVariant &r : dialog->property("searchResults").toList())
                out << r.toMap().value(QStringLiteral("section")).toString();
            return out;
        };
        for (const char *old : {"plugin", "piper", "hardware", "cache", "mkv", "restore"})
            QVERIFY2(!sectionsFor(QLatin1String(old)).isEmpty(), old);
        QVERIFY(sectionsFor(QStringLiteral("hardware")).contains(QStringLiteral("watching")));
        QVERIFY(sectionsFor(QStringLiteral("piper")).contains(QStringLiteral("words")));
        QVERIFY(sectionsFor(QStringLiteral("restore")).contains(QStringLiteral("backup")));
        QVERIFY(sectionsFor(QStringLiteral("billing")).contains(QStringLiteral("account")));
        QVERIFY(sectionsFor(QStringLiteral("code")).contains(QStringLiteral("account")));
        QVERIFY(sectionsFor(QStringLiteral("picture size")).contains(QStringLiteral("watching")));
        QVERIFY(sectionsFor(QStringLiteral("text size")).contains(QStringLiteral("subtitles")));
        dialog->setProperty("searchText", QString());

        AppSettings *settings = AppSettings::instance();
        settings->setStudyLang(QStringLiteral("ja"));
        settings->setSubtitleScale(1.3);
        settings->setVideoFit(QStringLiteral("fill"));
        settings->setThemeMode(QStringLiteral("light"));
        for (const char *id : {"languages", "watching", "subtitles", "words", "practice", "backup", "look", "help"})
            QVERIFY(QMetaObject::invokeMethod(dialog, "openPage", Q_ARG(QVariant, QString::fromLatin1(id))));
        QCOMPARE(settings->studyLang(), QStringLiteral("ja"));
        QCOMPARE(settings->subtitleScale(), 1.3);
        QCOMPARE(settings->videoFit(), QStringLiteral("fill"));
        QCOMPARE(settings->themeMode(), QStringLiteral("light"));
        settings->setStudyLang(QStringLiteral("en"));
        settings->setSubtitleScale(1.0);
        settings->setVideoFit(QStringLiteral("fit"));
        settings->setThemeMode(QStringLiteral("dark"));
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTest::qWait(300);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    // Add-on settings/downloads render in the section for their job,
    // presence is installed+enabled (not "has settings"), search
    // matches only its own section, and Free hides Other and cannot
    // pick an add-on voice. Screenshots when the dir env is set.
    void plainSettingsAddonPlacement()
    {
        ProService *pro = ProService::instance();
        pro->setActiveForTesting(true);
        const QString shotDir = qEnvironmentVariable("LANGPLAYER_PRO_SCREENSHOT_DIR");
        auto shot = [this, shotDir](const QString &name) {
            QTest::qWait(200);
            const QImage image = m_window->grabWindow();
            QVERIFY(!image.isNull());
            if (!shotDir.isEmpty()) {
                QVERIFY(QDir().mkpath(shotDir));
                QVERIFY(image.save(QDir(shotDir).filePath(name)));
            }
        };
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins *plugins = Plugins::instance();
        const auto writePlugin = [&](const QString &id, const QString &name, const QString &type,
                                     const QJsonArray &settings, bool catalogue, const QJsonObject &extra = {}) {
            const QString pluginDir = dir.filePath(id);
            QVERIFY(QDir().mkpath(pluginDir));
            QJsonObject manifest{
                {QStringLiteral("id"), id},
                {QStringLiteral("name"), name},
                {QStringLiteral("version"), QStringLiteral("1.0.0")},
                {QStringLiteral("apiVersion"), 1},
                {QStringLiteral("type"), type},
                {QStringLiteral("hosts"), QJsonArray{}},
                {QStringLiteral("capabilities"), QJsonArray{}},
                {QStringLiteral("settings"), settings},
                {QStringLiteral("entry"), type == QStringLiteral("theme")
                                              ? QJsonObject{}
                                              : QJsonObject{{QStringLiteral("type"), QStringLiteral("python")},
                                                            {QStringLiteral("file"), QStringLiteral("main.py")}}}};
            if (catalogue)
                manifest.insert(
                    QStringLiteral("modelCatalogue"),
                    QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("model1")},
                                           {QStringLiteral("label"), QStringLiteral("Model One")},
                                           {QStringLiteral("file"), QStringLiteral("model.bin")},
                                           {QStringLiteral("url"), QStringLiteral("https://example.com/model.bin")},
                                           {QStringLiteral("sha256"), QString(64, QLatin1Char('a'))},
                                           {QStringLiteral("sizeBytes"), 1048576}}});
            for (auto it = extra.begin(); it != extra.end(); ++it)
                manifest.insert(it.key(), it.value());
            QFile mf(pluginDir + QStringLiteral("/plugin.json"));
            QVERIFY(mf.open(QIODevice::WriteOnly));
            mf.write(QJsonDocument(manifest).toJson());
            if (type != QStringLiteral("theme")) {
                QFile entry(pluginDir + QStringLiteral("/main.py"));
                QVERIFY(entry.open(QIODevice::WriteOnly));
                entry.write("import json; print(json.dumps({'ok': True}))\n");
            }
        };
        const auto field = [](const QString &key, const QString &label) {
            return QJsonObject{{QStringLiteral("key"), key},
                               {QStringLiteral("label"), label},
                               {QStringLiteral("type"), QStringLiteral("text")}};
        };
        writePlugin(QStringLiteral("test.translate"), QStringLiteral("Test Translate"), QStringLiteral("translate"),
                    {field(QStringLiteral("key1"), QStringLiteral("Translation key"))}, true);
        writePlugin(QStringLiteral("test.dictionary"), QStringLiteral("Test Dictionary"), QStringLiteral("dictionary"),
                    {field(QStringLiteral("key1"), QStringLiteral("Dictionary key"))}, true);
        writePlugin(QStringLiteral("test.speech"), QStringLiteral("Test Speech"), QStringLiteral("speech"),
                    {field(QStringLiteral("key1"), QStringLiteral("Speech key"))}, true);
        writePlugin(QStringLiteral("test.voice"), QStringLiteral("Test Voice"), QStringLiteral("voice"), {}, false);
        writePlugin(QStringLiteral("test.game"), QStringLiteral("Test Game"), QStringLiteral("word-game"), {}, false);
        writePlugin(QStringLiteral("test.mystery"), QStringLiteral("Test Mystery"), QStringLiteral("mystery"), {},
                    false, {{QStringLiteral("category"), QStringLiteral("weird")}});
        QJsonObject themeExtra;
        themeExtra.insert(
            QStringLiteral("theme"),
            QJsonObject{{QStringLiteral("variants"),
                         QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("night")},
                                                {QStringLiteral("label"), QStringLiteral("Night")},
                                                {QStringLiteral("mode"), QStringLiteral("dark")},
                                                {QStringLiteral("colors"),
                                                 QJsonObject{{QStringLiteral("bg"), QStringLiteral("#1a1b26")},
                                                             {QStringLiteral("text"), QStringLiteral("#c0caf5")}}}}}}});
        writePlugin(QStringLiteral("test.theme"), QStringLiteral("Test Theme"), QStringLiteral("theme"),
                    {QJsonObject{{QStringLiteral("key"), QStringLiteral("variant")},
                                 {QStringLiteral("label"), QStringLiteral("Variant")},
                                 {QStringLiteral("type"), QStringLiteral("choice")},
                                 {QStringLiteral("default"), QStringLiteral("night")},
                                 {QStringLiteral("options"),
                                  QJsonArray{QJsonObject{{QStringLiteral("value"), QStringLiteral("night")},
                                                         {QStringLiteral("label"), QStringLiteral("Night")}}}}},
                     field(QStringLiteral("extra"), QStringLiteral("Theme extra"))},
                    true, themeExtra);
        plugins->refresh();
        for (const QString &id :
             {QStringLiteral("test.translate"), QStringLiteral("test.dictionary"), QStringLiteral("test.speech"),
              QStringLiteral("test.voice"), QStringLiteral("test.game"), QStringLiteral("test.mystery"),
              QStringLiteral("test.theme")})
            plugins->setEnabled(id, true);

        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("languages"))));
        QObject *dialog = m_window->findChild<QObject *>(QStringLiteral("settingsDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("visible").toBool());
        const auto found = [this](const QString &name) {
            QList<QQuickItem *> items;
            collectItems(m_window->contentItem(), name, items);
            return !items.isEmpty();
        };
        const auto openSection = [&](const QString &id) {
            QVERIFY(QMetaObject::invokeMethod(dialog, "openPage", Q_ARG(QVariant, id)));
            QTest::qWait(250);
        };
        QTRY_VERIFY(found(QStringLiteral("addonSetting_test.translate_key1")));
        QVERIFY(found(QStringLiteral("addonCatalogue_test.translate_model1")));
        shot(QStringLiteral("settings-languages.png"));
        openSection(QStringLiteral("words"));
        QTRY_VERIFY(found(QStringLiteral("addonSetting_test.dictionary_key1")));
        QVERIFY(found(QStringLiteral("addonCatalogue_test.dictionary_model1")));
        QQuickItem *voicePicker = m_window->findChild<QQuickItem *>(QStringLiteral("speechProviderPicker"));
        QVERIFY(voicePicker);
        QCOMPARE(voicePicker->property("choices").toList().size(), 2); // computer + Test Voice
        shot(QStringLiteral("settings-words.png"));
        openSection(QStringLiteral("look"));
        QTRY_VERIFY(found(QStringLiteral("addonSetting_test.theme_extra")));
        QVERIFY(found(QStringLiteral("addonCatalogue_test.theme_model1")));
        QVERIFY(!found(QStringLiteral("addonSetting_test.theme_variant"))); // Style row only
        shot(QStringLiteral("settings-look.png"));
        openSection(QStringLiteral("subtitles"));
        QTRY_VERIFY(found(QStringLiteral("addonSetting_test.speech_key1")));
        QVERIFY(!found(QStringLiteral("addonCatalogue_test.speech_model1"))); // Quality, not repeated
        shot(QStringLiteral("settings-subtitles.png"));
        // Other: present with Pro even though the add-on has no settings.
        QStringList sectionIds;
        for (const QVariant &row : dialog->property("sections").toList())
            sectionIds << row.toMap().value(QStringLiteral("id")).toString();
        QVERIFY(sectionIds.contains(QStringLiteral("other")));
        openSection(QStringLiteral("other"));
        QCOMPARE(dialog->property("currentSection").toString(), QStringLiteral("other"));
        shot(QStringLiteral("settings-other.png"));
        // Search matches only its own section.
        const auto matches = [&](const QString &query, const QString &id, const QString &title) {
            dialog->setProperty("searchText", query);
            QVariant result;
            const QVariantMap section{
                {QStringLiteral("id"), id}, {QStringLiteral("title"), title}, {QStringLiteral("info"), QString()}};
            if (!QMetaObject::invokeMethod(dialog, "sectionMatches", Q_RETURN_ARG(QVariant, result),
                                           Q_ARG(QVariant, QVariant(section))))
                return false;
            return result.toBool();
        };
        QVERIFY(matches(QStringLiteral("hardware"), QStringLiteral("watching"), QStringLiteral("Watching")));
        QVERIFY(!matches(QStringLiteral("hardware"), QStringLiteral("languages"), QStringLiteral("Languages")));
        QVERIFY(matches(QStringLiteral("test translate"), QStringLiteral("languages"), QStringLiteral("Languages")));
        QVERIFY(!matches(QStringLiteral("test translate"), QStringLiteral("words"), QStringLiteral("Words")));
        dialog->setProperty("searchText", QString());

        // Free: Other hidden, voice picker offers the computer voice only.
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        sectionIds.clear();
        for (const QVariant &row : dialog->property("sections").toList())
            sectionIds << row.toMap().value(QStringLiteral("id")).toString();
        QVERIFY(!sectionIds.contains(QStringLiteral("other")));
        openSection(QStringLiteral("words"));
        voicePicker = m_window->findChild<QQuickItem *>(QStringLiteral("speechProviderPicker"));
        QVERIFY(voicePicker);
        QTRY_COMPARE(voicePicker->property("choices").toList().size(), 1);
        QVERIFY(QMetaObject::invokeMethod(dialog, "openPage", Q_ARG(QVariant, QStringLiteral("plugins"))));
        QTest::qWait(250);
        shot(QStringLiteral("settings-addons-free.png"));

        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTest::qWait(300);
        pro->setActiveForTesting(true);
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        plugins->refresh();
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    // Add-ons browsing groups merge related types under one plain
    // filter chip and heading; internal types stay separate. Subtitle:
    // speech (Make subtitles from speech), subtitle-search
    // (OpenSubtitles/example) and any other subtitle-related type. AI:
    // Context AI, AI Tutor and the Piper voice. Dictionary: the online
    // dictionary add-on and offline dictionary packs. Video sources:
    // video sources and podcasts.
    void addonFilterGroups()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins *plugins = Plugins::instance();
        const auto writePlugin = [&](const QString &id, const QString &name, const QString &type) {
            const QString pluginDir = dir.filePath(id);
            QVERIFY(QDir().mkpath(pluginDir));
            QFile manifest(pluginDir + QStringLiteral("/plugin.json"));
            QVERIFY(manifest.open(QIODevice::WriteOnly));
            const QByteArray json =
                QJsonDocument(
                    QJsonObject{
                        {QStringLiteral("id"), id},
                        {QStringLiteral("name"), name},
                        {QStringLiteral("version"), QStringLiteral("1.0.0")},
                        {QStringLiteral("apiVersion"), 1},
                        {QStringLiteral("type"), type},
                        {QStringLiteral("hosts"), QJsonArray{}},
                        {QStringLiteral("entry"), QJsonObject{{QStringLiteral("type"), QStringLiteral("python")},
                                                              {QStringLiteral("file"), QStringLiteral("main.py")}}},
                    })
                    .toJson();
            QCOMPARE(manifest.write(json), json.size());
            QFile entry(pluginDir + QStringLiteral("/main.py"));
            QVERIFY(entry.open(QIODevice::WriteOnly));
            entry.write("import json; print(json.dumps({'ok': True}))\n");
        };
        writePlugin(QStringLiteral("test.whisper"), QStringLiteral("Make subtitles from speech"),
                    QStringLiteral("speech"));
        writePlugin(QStringLiteral("test.opensubtitles"), QStringLiteral("OpenSubtitles"),
                    QStringLiteral("subtitle-search"));
        writePlugin(QStringLiteral("test.context"), QStringLiteral("Context AI"), QStringLiteral("context"));
        writePlugin(QStringLiteral("test.tutor"), QStringLiteral("AI Tutor"), QStringLiteral("ai-tutor"));
        writePlugin(QStringLiteral("test.piper"), QStringLiteral("Piper Voices"), QStringLiteral("voice"));
        writePlugin(QStringLiteral("test.dictionary"), QStringLiteral("Online Dictionary"),
                    QStringLiteral("dictionary"));
        writePlugin(QStringLiteral("test.podcast"), QStringLiteral("Podcasts"), QStringLiteral("podcast"));
        plugins->refresh();
        for (const QString &id :
             {QStringLiteral("test.whisper"), QStringLiteral("test.opensubtitles"), QStringLiteral("test.context"),
              QStringLiteral("test.tutor"), QStringLiteral("test.piper"), QStringLiteral("test.dictionary"),
              QStringLiteral("test.podcast")})
            plugins->setEnabled(id, true);

        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("plugins"))));
        QList<QQuickItem *> pages;
        collectItems(m_window->contentItem(), QStringLiteral("addonsPage"), pages);
        QVERIFY(!pages.isEmpty());
        QQuickItem *addonsPage = pages.first();
        const auto groupOf = [&](const QVariantMap &entry) -> QString {
            QVariant group;
            if (!QMetaObject::invokeMethod(addonsPage, "groupOf", Q_RETURN_ARG(QVariant, group),
                                           Q_ARG(QVariant, QVariant(entry))))
                return QStringLiteral("<groupOf call failed>");
            return group.toString();
        };
        // Stage 2 groups: same names as Settings jobs.
        QCOMPARE(groupOf({{QStringLiteral("kind"), QStringLiteral("speech")},
                          {QStringLiteral("name"), QStringLiteral("Make subtitles from speech")}}),
                 QStringLiteral("Subtitles"));
        QCOMPARE(groupOf({{QStringLiteral("type"), QStringLiteral("speech")}}), QStringLiteral("Subtitles"));
        QCOMPARE(groupOf({{QStringLiteral("type"), QStringLiteral("subtitle-search")},
                          {QStringLiteral("name"), QStringLiteral("OpenSubtitles")}}),
                 QStringLiteral("Subtitles"));
        QCOMPARE(groupOf({{QStringLiteral("type"), QStringLiteral("subtitle-provider")}}), QStringLiteral("Subtitles"));
        QCOMPARE(groupOf({{QStringLiteral("kind"), QStringLiteral("subtitle-source")}}), QStringLiteral("Subtitles"));
        // Other kinds keep their own group even when their words mention
        // subtitles; the merge is by subtitle-related type, not text.
        QCOMPARE(groupOf({{QStringLiteral("type"), QStringLiteral("translate")},
                          {QStringLiteral("name"), QStringLiteral("Translator")},
                          {QStringLiteral("help"), QStringLiteral("Translate subtitles")}}),
                 QStringLiteral("Translation"));
        QCOMPARE(groupOf({{QStringLiteral("type"), QStringLiteral("voice")},
                          {QStringLiteral("name"), QStringLiteral("Piper Voices")}}),
                 QStringLiteral("Words & voices"));
        QCOMPARE(groupOf({{QStringLiteral("type"), QStringLiteral("context")},
                          {QStringLiteral("name"), QStringLiteral("Context AI")}}),
                 QStringLiteral("Words & voices"));
        QCOMPARE(groupOf({{QStringLiteral("type"), QStringLiteral("ai-tutor")},
                          {QStringLiteral("name"), QStringLiteral("AI Tutor")}}),
                 QStringLiteral("Practice"));
        QCOMPARE(groupOf({{QStringLiteral("kind"), QStringLiteral("dictionary")},
                          {QStringLiteral("name"), QStringLiteral("English dictionary pack")}}),
                 QStringLiteral("Words & voices"));
        QCOMPARE(groupOf({{QStringLiteral("kind"), QStringLiteral("plugin")},
                          {QStringLiteral("type"), QStringLiteral("dictionary")},
                          {QStringLiteral("name"), QStringLiteral("Online Dictionary")}}),
                 QStringLiteral("Words & voices"));
        QCOMPARE(groupOf({{QStringLiteral("type"), QStringLiteral("podcast")},
                          {QStringLiteral("name"), QStringLiteral("Podcasts")}}),
                 QStringLiteral("Videos & podcasts"));
        // Type wins over category: a voice add-on filed under "ai".
        QCOMPARE(groupOf({{QStringLiteral("type"), QStringLiteral("voice")},
                          {QStringLiteral("category"), QStringLiteral("ai")}}),
                 QStringLiteral("Words & voices"));
        // An unknown type uses its category; unknown both is Other.
        QCOMPARE(Plugins::instance()->settingsSectionFor(QStringLiteral("mystery"), QStringLiteral("games")),
                 QStringLiteral("practice"));
        QCOMPARE(Plugins::instance()->settingsSectionFor(QStringLiteral("mystery"), QStringLiteral("weird")),
                 QStringLiteral("other"));

        // One chip per merged group, none of the old separate names,
        // in group order.
        const QStringList filters = addonsPage->property("typeFilters").toStringList();
        QCOMPARE(filters.count(QStringLiteral("Subtitles")), 1);
        QCOMPARE(filters.count(QStringLiteral("Words & voices")), 1);
        QCOMPARE(filters.count(QStringLiteral("Videos & podcasts")), 1);
        for (const QString &old : {QStringLiteral("Speech"), QStringLiteral("Subtitle search"),
                                   QStringLiteral("Context AI"), QStringLiteral("AI Tutor"), QStringLiteral("Voices"),
                                   QStringLiteral("Podcasts"), QStringLiteral("Dictionaries (offline)"),
                                   QStringLiteral("AI"), QStringLiteral("Dictionary"), QStringLiteral("Video sources")})
            QVERIFY2(!filters.contains(old), qPrintable(old));
        QVERIFY(filters.indexOf(QStringLiteral("Videos & podcasts")) < filters.indexOf(QStringLiteral("Subtitles")));
        QVERIFY(filters.indexOf(QStringLiteral("Subtitles")) < filters.indexOf(QStringLiteral("Words & voices")));
        QList<QQuickItem *> chips;
        collectItems(m_window->contentItem(), QStringLiteral("addonTypeFilter_Subtitles"), chips);
        QVERIFY(!chips.isEmpty());
        QList<QQuickItem *> speechChips;
        collectItems(m_window->contentItem(), QStringLiteral("addonTypeFilter_Speech"), speechChips);
        QVERIFY(speechChips.isEmpty());

        // The Subtitle filter keeps both installed add-ons together.
        QVERIFY(addonsPage->setProperty("typeFilter", QStringLiteral("Subtitles")));
        QStringList otherIds;
        for (const QVariant &row : addonsPage->property("otherPlugins").toList())
            otherIds << row.toMap().value(QStringLiteral("id")).toString();
        QVERIFY(otherIds.contains(QStringLiteral("test.whisper")));
        QVERIFY(otherIds.contains(QStringLiteral("test.opensubtitles")));
        const auto otherIdsFor = [&](const QString &filter) {
            addonsPage->setProperty("typeFilter", filter);
            QStringList ids;
            for (const QVariant &row : addonsPage->property("otherPlugins").toList())
                ids << row.toMap().value(QStringLiteral("id")).toString();
            return ids;
        };
        const QStringList aiIds = otherIdsFor(QStringLiteral("Words & voices"));
        QVERIFY(aiIds.contains(QStringLiteral("test.context")));
        QVERIFY(!aiIds.contains(QStringLiteral("test.tutor")));
        QVERIFY(aiIds.contains(QStringLiteral("test.piper")));
        QVERIFY(otherIdsFor(QStringLiteral("Practice")).contains(QStringLiteral("test.tutor")));
        QVERIFY(aiIds.contains(QStringLiteral("test.dictionary")));
        QVERIFY(otherIdsFor(QStringLiteral("Videos & podcasts")).contains(QStringLiteral("test.podcast")));
        // Registry groups, when loaded, use the same merged headings.
        for (const QVariant &group : addonsPage->property("groups").toList()) {
            const QString title = group.toMap().value(QStringLiteral("title")).toString();
            QVERIFY(title != QStringLiteral("Speech") && title != QStringLiteral("Subtitle search") &&
                    title != QStringLiteral("Context AI") && title != QStringLiteral("AI Tutor") &&
                    title != QStringLiteral("Voices") && title != QStringLiteral("Podcasts") &&
                    title != QStringLiteral("Dictionaries (offline)"));
        }

        // Searching "subtitle" matches the speech add-on too.
        QVERIFY(addonsPage->setProperty("typeFilter", QString()));
        QVERIFY(addonsPage->setProperty("query", QStringLiteral("subtitle")));
        QVariant matched;
        QVERIFY(QMetaObject::invokeMethod(
            addonsPage, "matches", Q_RETURN_ARG(QVariant, matched),
            Q_ARG(QVariant, QVariant(QVariantMap{{QStringLiteral("name"), QStringLiteral("Make subtitles from speech")},
                                                 {QStringLiteral("type"), QStringLiteral("speech")}}))));
        QVERIFY(matched.toBool());
        // Searching a merged group name finds its members too.
        const auto matchesQuery = [&](const QString &query, const QVariantMap &entry) {
            addonsPage->setProperty("query", query);
            QVariant result;
            if (!QMetaObject::invokeMethod(addonsPage, "matches", Q_RETURN_ARG(QVariant, result),
                                           Q_ARG(QVariant, QVariant(entry))))
                return false;
            return result.toBool();
        };
        QVERIFY(matchesQuery(QStringLiteral("dictionary"), {{QStringLiteral("kind"), QStringLiteral("dictionary")},
                                                            {QStringLiteral("name"), QStringLiteral("English pack")}}));
        QVERIFY(matchesQuery(QStringLiteral("voices"), {{QStringLiteral("type"), QStringLiteral("voice")},
                                                        {QStringLiteral("name"), QStringLiteral("Piper Voices")}}));
        QVERIFY(matchesQuery(QStringLiteral("video"), {{QStringLiteral("type"), QStringLiteral("podcast")},
                                                       {QStringLiteral("name"), QStringLiteral("Podcasts")}}));
        QVERIFY(addonsPage->setProperty("query", QString()));
        QObject *settingsDialog = m_window->findChild<QObject *>(QStringLiteral("settingsDialog"));
        QVERIFY(settingsDialog);
        QVERIFY(QMetaObject::invokeMethod(settingsDialog, "close"));
        QTest::qWait(300);

        for (const QString &id :
             {QStringLiteral("test.whisper"), QStringLiteral("test.opensubtitles"), QStringLiteral("test.context"),
              QStringLiteral("test.tutor"), QStringLiteral("test.piper"), QStringLiteral("test.dictionary"),
              QStringLiteral("test.podcast")})
            plugins->removePlugin(id);
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        plugins->refresh();
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void pluginBatchContracts()
    {
        // #145 source validation: only plain http/https streams and
        // allowlisted headers reach the player.
        QVERIFY(Plugins::safeStreamUrl(QStringLiteral("https://cdn.example.com/v.mp4?x=1")));
        QVERIFY(!Plugins::safeStreamUrl(QStringLiteral("file:///etc/passwd")));
        QVERIFY(!Plugins::safeStreamUrl(QStringLiteral("https://user:pass@example.com/v.mp4")));
        QVERIFY(!Plugins::safeStreamUrl(QStringLiteral("javascript:alert(1)")));
        const QStringList headers =
            Plugins::safeStreamHeaders({{QStringLiteral("referer"), QStringLiteral("https://example.com/")},
                                        {QStringLiteral("X-Evil"), QStringLiteral("1")},
                                        {QStringLiteral("Cookie"), QStringLiteral("a=b\r\nInjected: 1")}});
        QCOMPARE(headers, QStringList{QStringLiteral("Referer: https://example.com/")});
        // #148/#149 answer validation and caps.
        QCOMPARE(AddonHosts::validatedTutorText(
                     {{QStringLiteral("ok"), true}, {QStringLiteral("text"), QStringLiteral("  hi  ")}}),
                 QStringLiteral("hi"));
        QVERIFY(AddonHosts::validatedTutorText(
                    {{QStringLiteral("ok"), false}, {QStringLiteral("text"), QStringLiteral("hi")}})
                    .isEmpty());
        const QVariantList episodes = AddonHosts::validatedEpisodes(
            QJsonArray{QJsonObject{{QStringLiteral("title"), QStringLiteral("Good")},
                                   {QStringLiteral("audioUrl"), QStringLiteral("https://example.com/a.mp3")},
                                   {QStringLiteral("subtitleUrl"), QStringLiteral("https://example.com/a.vtt")},
                                   {QStringLiteral("duration"), 3723},
                                   {QStringLiteral("published"), QStringLiteral("2027-01-01")}},
                       QJsonObject{{QStringLiteral("title"), QStringLiteral("Bad")},
                                   {QStringLiteral("audioUrl"), QStringLiteral("file:///etc/passwd")}},
                       QJsonObject{{QStringLiteral("title"), QString()},
                                   {QStringLiteral("audioUrl"), QStringLiteral("https://example.com/b.mp3")}}});
        QCOMPARE(episodes.size(), 1);
        QCOMPARE(episodes.first().toMap().value(QStringLiteral("title")).toString(), QStringLiteral("Good"));
        // Duration arrives as a JSON number (seconds); it must not be
        // dropped by reading it as a string.
        QCOMPARE(episodes.first().toMap().value(QStringLiteral("duration")).toInt(), 3723);
        QCOMPARE(episodes.first().toMap().value(QStringLiteral("published")).toString(), QStringLiteral("2027-01-01"));
        QCOMPARE(episodes.first().toMap().value(QStringLiteral("subtitleUrl")).toString(),
                 QStringLiteral("https://example.com/a.vtt"));
        // Built-in podcast list validation: capped, de-duplicated,
        // nameless entries dropped.
        const QVariantList feeds = AddonHosts::validatedPodcastFeeds(QJsonArray{
            QJsonObject{{QStringLiteral("id"), QStringLiteral("send7")},
                        {QStringLiteral("name"), QStringLiteral("Simple English News Daily")},
                        {QStringLiteral("category"), QStringLiteral("Learn English")}},
            QJsonObject{{QStringLiteral("id"), QStringLiteral("send7")},
                        {QStringLiteral("name"), QStringLiteral("Duplicate")}},
            QJsonObject{{QStringLiteral("id"), QStringLiteral("noname")}, {QStringLiteral("name"), QString()}}});
        QCOMPARE(feeds.size(), 1);
        QCOMPARE(feeds.first().toMap().value(QStringLiteral("id")).toString(), QStringLiteral("send7"));
        // New types are installed-only: none installed in this profile.
        QVERIFY(!Plugins::instance()->dictionaryAvailable());
        QVERIFY(!Plugins::instance()->tutorAvailable());
        QVERIFY(!Plugins::instance()->podcastAvailable());
    }

    // Pro page subscription/account actions: cancel, keep Pro,
    // manage billing, download my data, delete account. States are
    // the server's plain summary via the test seam; screenshots are
    // saved when LANGPLAYER_PRO_SCREENSHOT_DIR is set.
    void proSubscriptionAndAccountUi()
    {
        ProService *pro = ProService::instance();
        const QString shotDir = qEnvironmentVariable("LANGPLAYER_PRO_SCREENSHOT_DIR");
        auto shot = [this, shotDir](const QString &name) {
            QTest::qWait(150);
            const QImage image = m_window->grabWindow();
            QVERIFY(!image.isNull());
            if (!shotDir.isEmpty()) {
                QVERIFY(QDir().mkpath(shotDir));
                QVERIFY(image.save(QDir(shotDir).filePath(name)));
            }
        };
        auto item = [this](const QString &name) { return m_window->findChild<QQuickItem *>(name); };
        auto scrollTo = [](QQuickItem *target) {
            QQuickItem *flick = target;
            while (flick && !flick->property("contentY").isValid())
                flick = flick->parentItem();
            // The ScrollView's Flickable is the ancestor carrying
            // contentY/contentHeight; its contentItem holds the page.
            while (flick && flick->property("contentHeight").toReal() <= 0)
                flick = flick->parentItem();
            QVERIFY(flick);
            auto *content = flick->property("contentItem").value<QQuickItem *>();
            QVERIFY(content);
            const qreal y = target->mapToItem(content, QPointF(0, 0)).y();
            const qreal maxY = qMax<qreal>(0, flick->property("contentHeight").toReal() - flick->height());
            flick->setProperty("contentY", qBound<qreal>(0, y - 16, maxY));
            QTest::qWait(100);
        };
        auto scrollTop = [scrollTo, item]() {
            scrollTo(item(QStringLiteral("proStatusBadge")));
            QQuickItem *flick = item(QStringLiteral("proStatusBadge"));
            while (flick && !(flick->property("contentY").isValid() && flick->property("contentHeight").toReal() > 0))
                flick = flick->parentItem();
            if (flick)
                flick->setProperty("contentY", 0);
            QTest::qWait(100);
        };
        auto click = [](QQuickItem *target) {
            QVERIFY(target);
            QVERIFY(target->isVisible());
            QVERIFY(target->property("enabled").toBool());
            // Emit clicked directly: a synthetic mouse click at
            // mapped coordinates flakes when the page layout shifts
            // under it in the full suite.
            QVERIFY(QMetaObject::invokeMethod(target, "clicked"));
            QTest::qWait(100);
        };

        const QString periodEnd = QDateTime::currentDateTimeUtc().addDays(180).toString(Qt::ISODate);
        QJsonObject activeSub{
            {QStringLiteral("has_subscription"), true},
            {QStringLiteral("status"), QStringLiteral("active")},
            {QStringLiteral("plan"), QStringLiteral("monthly")},
            {QStringLiteral("current_period_end"), periodEnd},
            {QStringLiteral("cancel_at_period_end"), false},
            {QStringLiteral("can_cancel"), true},
            {QStringLiteral("can_resume"), false},
            {QStringLiteral("manageable"), true},
            {QStringLiteral("note"), QStringLiteral("Subscription renews automatically. Cancel any time; "
                                                    "Pro stays on until the end of the paid period.")}};
        QJsonObject cancelledSub = activeSub;
        cancelledSub[QStringLiteral("cancel_at_period_end")] = true;
        cancelledSub[QStringLiteral("scheduled_cancel_at")] = periodEnd;
        cancelledSub[QStringLiteral("can_cancel")] = false;
        cancelledSub[QStringLiteral("can_resume")] = true;
        cancelledSub[QStringLiteral("note")] =
            QStringLiteral("Cancelled: Pro stays on until the end of the paid period, then stops. "
                           "You will not be charged again.");

        pro->setActiveForTesting(true);
        pro->setSubscriptionForTesting(activeSub);
        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("pro"))));
        QObject *dialog = m_window->findChild<QObject *>(QStringLiteral("settingsDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("visible").toBool());
        QQuickItem *card = item(QStringLiteral("proSubscriptionCard"));
        QVERIFY(card);
        QTRY_VERIFY(card->isVisible());
        QQuickItem *cancelButton = item(QStringLiteral("proCancelButton"));
        QQuickItem *manageButton = item(QStringLiteral("proManageButton"));
        QQuickItem *resumeButton = item(QStringLiteral("proResumeButton"));
        QVERIFY(cancelButton && manageButton && resumeButton);
        QVERIFY(cancelButton->isVisible() && cancelButton->property("enabled").toBool());
        QVERIFY(manageButton->isVisible() && manageButton->property("enabled").toBool());
        QVERIFY(!resumeButton->isVisible());
        scrollTo(card);
        shot(QStringLiteral("01-pro-subscription.png"));

        // Cancel asks first, in plain words; Keep Pro closes it.
        click(cancelButton);
        QObject *cancelDialog = m_window->findChild<QObject *>(QStringLiteral("proCancelDialog"));
        QVERIFY(cancelDialog);
        QTRY_VERIFY(cancelDialog->property("visible").toBool());
        shot(QStringLiteral("02-pro-cancel-dialog.png"));
        click(item(QStringLiteral("proCancelKeepButton")));
        QTRY_VERIFY(!cancelDialog->property("visible").toBool());
        QVERIFY(pro->canCancelSubscription()); // nothing was sent

        // Cancelled state: Keep Pro instead of Cancel.
        pro->setSubscriptionForTesting(cancelledSub);
        QTRY_VERIFY(resumeButton->isVisible());
        QVERIFY(!cancelButton->isVisible());
        QVERIFY(manageButton->isVisible());
        scrollTo(card);
        shot(QStringLiteral("03-pro-cancelled.png"));

        // Account card: download + delete, delete needs the email.
        QQuickItem *accountCard = item(QStringLiteral("proAccountCard"));
        QVERIFY(accountCard);
        QTRY_VERIFY(accountCard->isVisible());
        QQuickItem *exportButton = item(QStringLiteral("proExportButton"));
        QQuickItem *deleteButton = item(QStringLiteral("proDeleteButton"));
        QVERIFY(exportButton && deleteButton);
        QVERIFY(exportButton->isVisible() && exportButton->property("enabled").toBool());
        QVERIFY(m_window->findChild<QObject *>(QStringLiteral("proExportDialog")));
        scrollTo(accountCard);
        shot(QStringLiteral("04-pro-account.png"));
        click(deleteButton);
        QObject *deleteDialog = m_window->findChild<QObject *>(QStringLiteral("proDeleteDialog"));
        QVERIFY(deleteDialog);
        QTRY_VERIFY(deleteDialog->property("visible").toBool());
        QQuickItem *emailField = item(QStringLiteral("proDeleteEmailField"));
        QQuickItem *deleteConfirm = item(QStringLiteral("proDeleteConfirmButton"));
        QVERIFY(emailField && deleteConfirm);
        QVERIFY(!deleteConfirm->property("enabled").toBool());
        QVERIFY(emailField->setProperty("text", QStringLiteral("test@example.com")));
        QTRY_VERIFY(deleteConfirm->property("enabled").toBool());
        shot(QStringLiteral("05-pro-delete-dialog.png"));
        // A renewing subscription blocks delete in the dialog too.
        pro->setSubscriptionForTesting(activeSub);
        QTRY_VERIFY(!deleteConfirm->property("enabled").toBool());
        click(item(QStringLiteral("proDeleteKeepButton")));
        QTRY_VERIFY(!deleteDialog->property("visible").toBool());
        QVERIFY(pro->signedIn());

        // Subscription active but no verified licence on this
        // computer (the sandbox key mismatch): Pro is owned, so the
        // page says YOUR PRO, keeps Manage/Cancel, and hides pricing,
        // the payment note and the code card — never a duplicate
        // purchase invitation beside an active subscription. The
        // licence still gates add-ons (isActive stays false).
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        pro->setSubscriptionForTesting(activeSub);
        QVERIFY(pro->subscriptionActive());
        QVERIFY(!pro->isActive());
        QQuickItem *badge = item(QStringLiteral("proStatusBadge"));
        QQuickItem *heroTitle = item(QStringLiteral("proHeroTitle"));
        QQuickItem *heroNote = item(QStringLiteral("proHeroNote"));
        QQuickItem *pricing = item(QStringLiteral("proPricingRow"));
        QQuickItem *paymentNote = item(QStringLiteral("proPaymentNote"));
        QQuickItem *codeCard = item(QStringLiteral("proCodeCard"));
        QVERIFY(badge && heroTitle && heroNote && pricing && paymentNote && codeCard);
        QTRY_COMPARE(badge->property("text").toString(), QStringLiteral("YOUR PRO"));
        QTRY_COMPARE(heroTitle->property("text").toString(), QStringLiteral("Your Pro is ready"));
        QVERIFY(heroNote->property("text").toString().contains(QStringLiteral("subscription is active")));
        QVERIFY(heroNote->property("text").toString().contains(QStringLiteral("Refresh")));
        QTRY_VERIFY(card->isVisible());
        QVERIFY(cancelButton->isVisible() && manageButton->isVisible());
        QVERIFY(!pricing->isVisible());
        QVERIFY(!paymentNote->isVisible());
        QVERIFY(!codeCard->isVisible());
        QTest::qWait(250); // pricing/code cards resize the page first
        scrollTop();
        shot(QStringLiteral("06-pro-subscription-only.png"));
        scrollTo(card);
        shot(QStringLiteral("07-pro-subscription-only-card.png"));

        // Free account: no subscription card, account actions stay,
        // and pricing/code are offered again.
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        QVERIFY(!pro->subscriptionActive());
        QTRY_VERIFY(!card->isVisible());
        QTRY_VERIFY(accountCard->isVisible());
        QTRY_COMPARE(badge->property("text").toString(), QStringLiteral("FREE ACCOUNT"));
        QVERIFY(pricing->isVisible());
        QVERIFY(paymentNote->isVisible());
        QVERIFY(codeCard->isVisible());
        QTest::qWait(250); // prices/code cards resize the page first
        scrollTop();
        shot(QStringLiteral("08-pro-free-account.png"));
        scrollTo(accountCard);
        shot(QStringLiteral("09-pro-free-account-card.png"));

        // Cancel-scheduled, licence not verified here: still YOUR
        // PRO until the period ends, Keep Pro offered, no pricing.
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        pro->setSubscriptionForTesting(cancelledSub);
        QVERIFY(pro->subscriptionActive());
        QTRY_COMPARE(badge->property("text").toString(), QStringLiteral("YOUR PRO"));
        QVERIFY(!pricing->isVisible() && !codeCard->isVisible());
        QTRY_VERIFY(resumeButton->isVisible());
        QTest::qWait(250);
        scrollTo(card);
        shot(QStringLiteral("10-pro-cancel-scheduled.png"));

        // Past due: payment problem + Manage billing, never a second
        // checkout invitation.
        QJsonObject pastDueSub = activeSub;
        pastDueSub[QStringLiteral("status")] = QStringLiteral("past_due");
        pastDueSub[QStringLiteral("note")] = QString();
        pastDueSub[QStringLiteral("can_cancel")] = false;
        pro->setSubscriptionForTesting(pastDueSub);
        QVERIFY(pro->subscriptionActive());
        QQuickItem *subNote = item(QStringLiteral("proSubscriptionNote"));
        QVERIFY(subNote);
        QTRY_VERIFY(subNote->property("text").toString().contains(QStringLiteral("payment problem")));
        QVERIFY(!pricing->isVisible() && !codeCard->isVisible());
        QVERIFY(manageButton->isVisible());
        QTest::qWait(250);
        scrollTo(card);
        shot(QStringLiteral("11-pro-past-due.png"));

        // Paused with the licence ended: renew pricing returns.
        pro->setActiveForTesting(false, true);
        QJsonObject pausedSub = activeSub;
        pausedSub[QStringLiteral("status")] = QStringLiteral("paused");
        pausedSub[QStringLiteral("note")] = QString();
        pausedSub[QStringLiteral("can_cancel")] = false;
        pro->setSubscriptionForTesting(pausedSub);
        QVERIFY(!pro->subscriptionActive());
        QVERIFY(pro->expired());
        QTRY_COMPARE(badge->property("text").toString(), QStringLiteral("ENDED"));
        QTRY_VERIFY(pricing->isVisible());
        QVERIFY(codeCard->isVisible());
        QTest::qWait(250);
        scrollTop();
        shot(QStringLiteral("12-pro-paused-expired.png"));

        // Refunded: truly Free again, pricing back, data-safe note.
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        QJsonObject refundedSub = activeSub;
        refundedSub[QStringLiteral("status")] = QStringLiteral("refunded");
        refundedSub[QStringLiteral("note")] = QString();
        refundedSub[QStringLiteral("current_period_end")] =
            QDateTime::currentDateTimeUtc().addDays(-1).toString(Qt::ISODate);
        refundedSub[QStringLiteral("can_cancel")] = false;
        refundedSub[QStringLiteral("manageable")] = false;
        pro->setSubscriptionForTesting(refundedSub);
        QVERIFY(!pro->subscriptionActive() && !pro->isActive());
        QTRY_COMPARE(badge->property("text").toString(), QStringLiteral("FREE ACCOUNT"));
        QVERIFY(pricing->isVisible() && codeCard->isVisible());
        QVERIFY(heroNote->property("text").toString().contains(QStringLiteral("saved words and history are safe")));
        QTRY_VERIFY(subNote->property("text").toString().contains(QStringLiteral("refunded")));
        QTest::qWait(250);
        scrollTop();
        shot(QStringLiteral("13-pro-refunded.png"));

        // No device room: Pro page (not onboarding) lists the 3
        // computers with Remove; no pricing/code while pending.
        const QVariantList oldDevices{QVariantMap{{QStringLiteral("id"), QStringLiteral("dev1")},
                                                  {QStringLiteral("name"), QStringLiteral("PC 1")},
                                                  {QStringLiteral("platform"), QStringLiteral("Linux")},
                                                  {QStringLiteral("current"), false}},
                                      QVariantMap{{QStringLiteral("id"), QStringLiteral("dev2")},
                                                  {QStringLiteral("name"), QStringLiteral("PC 2")},
                                                  {QStringLiteral("platform"), QStringLiteral("Windows")},
                                                  {QStringLiteral("current"), false}},
                                      QVariantMap{{QStringLiteral("id"), QStringLiteral("dev3")},
                                                  {QStringLiteral("name"), QStringLiteral("PC 3")},
                                                  {QStringLiteral("platform"), QStringLiteral("macOS")},
                                                  {QStringLiteral("current"), false}}};
        pro->setOnboardingForTesting(QStringLiteral("pro"), true, true, false);
        pro->setSubscriptionForTesting(activeSub);
        pro->setDeviceLimitForTesting(oldDevices);
        QVERIFY(pro->deviceLimitReached() && !pro->isActive());
        QTRY_COMPARE(heroTitle->property("text").toString(), QStringLiteral("Remove an old computer"));
        QCOMPARE(badge->property("text").toString(), QStringLiteral("YOUR PRO"));
        QVERIFY(!pricing->isVisible() && !codeCard->isVisible() && !paymentNote->isVisible());
        QQuickItem *devicesCard = item(QStringLiteral("proDevicesCard"));
        QVERIFY(devicesCard);
        QTRY_VERIFY(devicesCard->isVisible());
        QTest::qWait(250);
        scrollTop();
        shot(QStringLiteral("14-pro-device-limit.png"));
        scrollTo(devicesCard);
        shot(QStringLiteral("15-pro-device-limit-computers.png"));

        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTest::qWait(300);

        // Onboarding #241: languages first (Bangla in popular grid),
        // then Google, then Pro-or-Free for a new/Free account, then
        // the A/S/D/Space guide.
        QQuickItem *onboarding = item(QStringLiteral("onboardingView"));
        QVERIFY(onboarding);
        pro->setOnboardingForTesting(QString(), false, false, false, false);
        QTRY_VERIFY(onboarding->isVisible());
        QTRY_COMPARE(onboarding->property("step").toString(), QStringLiteral("learn"));
        shot(QStringLiteral("16a-onboarding-learn-language.png"));
        QVERIFY(onboarding->setProperty("step", QStringLiteral("native")));
        QTest::qWait(150);
        shot(QStringLiteral("16b-onboarding-native-language.png"));
        QVERIFY(onboarding->setProperty("step", QStringLiteral("signin")));
        QTest::qWait(150);
        shot(QStringLiteral("16c-onboarding-google.png"));
        pro->setOnboardingForTesting(QString(), false, true, false);
        QTRY_COMPARE(onboarding->property("step").toString(), QStringLiteral("choose"));
        shot(QStringLiteral("16d-onboarding-choose-pro-free.png"));
        pro->chooseAccount(QStringLiteral("free"));
        QTRY_COMPARE(onboarding->property("step").toString(), QStringLiteral("guide"));
        shot(QStringLiteral("16e-onboarding-key-guide.png"));
        pro->finishGuide();
        QVERIFY(!pro->onboardingRequired());
        // Already Pro before any choice: direct main, no guide.
        pro->setOnboardingForTesting(QString(), false, true, true);
        QVERIFY(!pro->onboardingRequired() && !pro->guideRequired());
        QTRY_VERIFY(!onboarding->isVisible());

        // Onboarding, existing Pro with device room, clicked Free:
        // Pro is already on, only the guide remains.
        pro->setOnboardingForTesting(QStringLiteral("free"), false, true, true);
        QVERIFY(pro->isActive() && pro->guideRequired());
        QTRY_VERIFY(onboarding->isVisible());
        QTRY_COMPARE(onboarding->property("step").toString(), QStringLiteral("guide"));
        shot(QStringLiteral("16-onboarding-existing-pro-guide.png"));
        pro->finishGuide();
        QVERIFY(!pro->onboardingRequired());

        // Onboarding, existing Pro with no device room, clicked Pro:
        // guide, then the free core — not locked in onboarding.
        pro->setOnboardingForTesting(QStringLiteral("pro"), false, true, false);
        pro->setSubscriptionForTesting(activeSub);
        pro->setDeviceLimitForTesting(oldDevices);
        QVERIFY(pro->guideRequired());
        QTRY_COMPARE(onboarding->property("step").toString(), QStringLiteral("guide"));
        shot(QStringLiteral("17-onboarding-no-room-guide.png"));
        pro->finishGuide();
        QVERIFY(!pro->onboardingRequired());
        QTRY_VERIFY(!onboarding->isVisible());
        shot(QStringLiteral("18-free-core-device-limit.png"));

        // Onboarding, no live Pro (new Pro choice / existing Free
        // clicked Pro): the Pro step with pricing/code.
        pro->setOnboardingForTesting(QStringLiteral("pro"), false, true, false);
        QVERIFY(!pro->subscriptionActive() && !pro->guideRequired());
        QTRY_COMPARE(onboarding->property("step").toString(), QStringLiteral("pro"));
        shot(QStringLiteral("19-onboarding-pro-pricing.png"));

        // Add-ons Install after paying: subscription active but the
        // licence has not landed here. Install refreshes entitlement
        // first and installs in place — no jump to the Pro tab.
        pro->setActiveForTesting(true);
        QVERIFY(QMetaObject::invokeMethod(m_window, "openSettingsPage", Q_ARG(QVariant, QStringLiteral("plugins"))));
        QTRY_VERIFY(dialog->property("visible").toBool());
        QCOMPARE(dialog->property("currentTab").toInt(), 1);
        QQuickItem *addonsPage = item(QStringLiteral("addonsPage"));
        QVERIFY(addonsPage);
        const QVariantMap installEntry{{QStringLiteral("kind"), QStringLiteral("plugin")},
                                       {QStringLiteral("key"), QStringLiteral("test.install-flow")},
                                       {QStringLiteral("id"), QStringLiteral("test.install-flow")},
                                       {QStringLiteral("name"), QStringLiteral("Install flow test")}};
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        pro->setSubscriptionForTesting(activeSub);
        QVERIFY(pro->subscriptionActive() && !pro->isActive());
        pro->setRefreshFixtureForTesting(1); // refresh grants entitlement
        QVERIFY(QMetaObject::invokeMethod(addonsPage, "requestInstall", Q_ARG(QVariant, QVariant(installEntry))));
        QTRY_VERIFY(pro->isActive());
        QTest::qWait(150);
        QCOMPARE(dialog->property("currentTab").toInt(), 1); // stayed on Add-ons
        shot(QStringLiteral("20-addons-install-after-refresh.png"));

        // Refresh says device limit: Pro tab, computers to remove.
        QVERIFY(dialog->setProperty("currentTab", 1));
        pro->setOnboardingForTesting(QStringLiteral("pro"), true, true, false);
        pro->setSubscriptionForTesting(activeSub);
        pro->setRefreshFixtureForTesting(2);
        QVERIFY(QMetaObject::invokeMethod(addonsPage, "requestInstall", Q_ARG(QVariant, QVariant(installEntry))));
        QTRY_VERIFY(pro->deviceLimitReached());
        QTRY_COMPARE(dialog->property("currentTab").toInt(), 2);
        shot(QStringLiteral("21-addons-install-device-limit.png"));

        // Truly Free: refresh, still no Pro, Pro tab with pricing.
        QVERIFY(dialog->setProperty("currentTab", 1));
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        QVERIFY(!pro->subscriptionActive() && !pro->isActive());
        pro->setRefreshFixtureForTesting(3);
        QVERIFY(QMetaObject::invokeMethod(addonsPage, "requestInstall", Q_ARG(QVariant, QVariant(installEntry))));
        QTRY_COMPARE(dialog->property("currentTab").toInt(), 2);
        QVERIFY(Plugins::instance()->status().contains(QStringLiteral("Pro")));
        shot(QStringLiteral("22-addons-install-free-to-pro.png"));

        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTest::qWait(300);

        // Sign out while a video is playing (#222): the account gate
        // pauses playback, the welcome/guide after signing in again
        // has nothing playing behind it, and finishing the guide does
        // not auto-resume — the user presses play.
        QObject *player = m_window->property("player").value<QObject *>();
        QVERIFY(player);
        pro->setOnboardingForTesting(QStringLiteral("free"), true, true, false);
        QVERIFY(!pro->onboardingRequired());
        QVERIFY(player->setProperty("paused", false));
        QTRY_VERIFY(!player->property("paused").toBool());
        pro->setOnboardingForTesting(QStringLiteral("free"), true, false, false); // signed out
        QVERIFY(pro->onboardingRequired());
        QTRY_VERIFY(onboarding->isVisible());
        QTRY_VERIFY(player->property("paused").toBool());
        shot(QStringLiteral("23-signout-while-playing-paused.png"));
        pro->setOnboardingForTesting(QStringLiteral("free"), false, true, false); // signed in, guide
        QTRY_COMPARE(onboarding->property("step").toString(), QStringLiteral("guide"));
        QTest::qWait(400); // hover timers must not resume behind it
        QVERIFY(player->property("paused").toBool());
        shot(QStringLiteral("24-welcome-video-still-paused.png"));
        pro->finishGuide();
        QVERIFY(!pro->onboardingRequired());
        QTRY_VERIFY(!onboarding->isVisible());
        QTest::qWait(300);
        QVERIFY(player->property("paused").toBool()); // no auto-resume

        pro->setActiveForTesting(true);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void cleanupTestCase()
    {
        delete m_engine;
        m_engine = nullptr;
    }
};

QTEST_MAIN(TestUi)
#include "tst_ui.moc"
