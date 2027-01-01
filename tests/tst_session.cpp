#include "appsettings.h"
#include "asr.h"
#include "backup.h"
#include "contextai.h"
#include "cuemodel.h"
#include "plugins.h"
#include "proservice.h"
#include "secretstore.h"
#include "session.h"
#include "subtitlesearch.h"
#include "translation.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <clocale>

namespace {

CueList sampleCues()
{
    CueList cues;
    cues << Cue{1, 1000, 2500, "Hello there"} << Cue{2, 4000, 6000, "How are you?"}
         << Cue{3, 8000, 9000, "Fine, thanks"} << Cue{4, 12000, 13500, "Bye"};
    return cues;
}

quint32 crc32Of(const QByteArray &data)
{
    quint32 crc = 0xffffffff;
    for (const char ch : data) {
        crc ^= quint8(ch);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320 & quint32(-qint32(crc & 1)));
    }
    return crc ^ 0xffffffff;
}

// A stored (uncompressed) zip, the shape installFromFile accepts.
QByteArray makeZip(const QList<QPair<QString, QByteArray>> &files)
{
    QByteArray zip;
    QByteArray central;
    auto le16 = [](QByteArray &out, quint16 v) {
        out.append(char(v & 0xff));
        out.append(char((v >> 8) & 0xff));
    };
    auto le32 = [](QByteArray &out, quint32 v) {
        for (int i = 0; i < 4; ++i)
            out.append(char((v >> (8 * i)) & 0xff));
    };
    for (const auto &[name, contents] : files) {
        const QByteArray nameUtf8 = name.toUtf8();
        const quint32 crc = crc32Of(contents);
        const qsizetype localAt = zip.size();
        le32(zip, 0x04034b50);
        le16(zip, 20);
        le16(zip, 0);
        le16(zip, 0); // stored
        le16(zip, 0);
        le16(zip, 0);
        le32(zip, crc);
        le32(zip, quint32(contents.size()));
        le32(zip, quint32(contents.size()));
        le16(zip, quint16(nameUtf8.size()));
        le16(zip, 0);
        zip += nameUtf8;
        zip += contents;

        le32(central, 0x02014b50);
        le16(central, 20);
        le16(central, 20);
        le16(central, 0);
        le16(central, 0);
        le16(central, 0);
        le16(central, 0);
        le32(central, crc);
        le32(central, quint32(contents.size()));
        le32(central, quint32(contents.size()));
        le16(central, quint16(nameUtf8.size()));
        le16(central, 0);
        le16(central, 0);
        le16(central, 0);
        le16(central, 0);
        le32(central, 0);
        le32(central, quint32(localAt));
        central += nameUtf8;
    }
    const qsizetype centralAt = zip.size();
    zip += central;
    le32(zip, 0x06054b50);
    le16(zip, 0);
    le16(zip, 0);
    le16(zip, quint16(files.size()));
    le16(zip, quint16(files.size()));
    le32(zip, quint32(central.size()));
    le32(zip, quint32(centralAt));
    le16(zip, 0);
    return zip;
}

bool writeFile(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

QByteArray pluginManifest(const QString &id, const QString &name, const QString &version, const QString &host)
{
    return QStringLiteral(R"({"id":"%1","name":"%2","version":"%3","apiVersion":1,)"
                          R"("hosts":["%4"],"entry":{"type":"python","file":"main.py"}})")
        .arg(id, name, version, host)
        .toUtf8();
}

bool hasPython()
{
    return !QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty() ||
           !QStandardPaths::findExecutable(QStringLiteral("python")).isEmpty() ||
           !QStandardPaths::findExecutable(QStringLiteral("py")).isEmpty();
}

} // namespace

class TestSession : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("LangPlayer"));
        QCoreApplication::setApplicationName(QStringLiteral("LangPlayerTestSession"));
        QStandardPaths::setTestModeEnabled(true);
        std::setlocale(LC_NUMERIC, "C");
        // Add-on contract tests assume Pro; locking itself is tst_pro.
        ProService::instance()->setActiveForTesting(true);
    }

    // #170: a failed update write must keep the working add-on.
    void failedPluginUpdateKeepsWorkingInstall()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins plugins(nullptr);
        const QString zipPath = dir.filePath(QStringLiteral("good.zip"));
        QVERIFY(writeFile(zipPath, makeZip({{QStringLiteral("plugin.json"),
                                             pluginManifest(QStringLiteral("test.keep"), QStringLiteral("Keep"),
                                                            QStringLiteral("1.0.0"), QStringLiteral("example.com"))},
                                            {QStringLiteral("main.py"), QByteArray("print(1)")}})));
        QVERIFY(plugins.installFromFileForTesting(QUrl::fromLocalFile(zipPath)));
        QTRY_VERIFY_WITH_TIMEOUT(!plugins.busy(), 10000);
        // Same id, but a file/dir clash makes the write fail midway.
        const QString badPath = dir.filePath(QStringLiteral("bad.zip"));
        QVERIFY(writeFile(badPath, makeZip({{QStringLiteral("plugin.json"),
                                             pluginManifest(QStringLiteral("test.keep"), QStringLiteral("Keep"),
                                                            QStringLiteral("2.0.0"), QStringLiteral("example.com"))},
                                            {QStringLiteral("main.py"), QByteArray("print(2)")},
                                            {QStringLiteral("clash"), QByteArray("x")},
                                            {QStringLiteral("clash/inner.txt"), QByteArray("y")}})));
        QVERIFY(!plugins.installFromFileForTesting(QUrl::fromLocalFile(badPath)));
        QFile kept(dir.filePath(QStringLiteral("test.keep/main.py")));
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), QByteArray("print(1)"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    void pluginHostMatch()
    {
        QVERIFY(Plugins::hostMatches(QStringLiteral("youtube.com"), QStringLiteral("youtube.com")));
        QVERIFY(Plugins::hostMatches(QStringLiteral("*.youtube.com"), QStringLiteral("www.youtube.com")));
        QVERIFY(!Plugins::hostMatches(QStringLiteral("*.youtube.com"), QStringLiteral("youtube.com")));
        QVERIFY(!Plugins::hostMatches(QStringLiteral("youtube.com"), QStringLiteral("notyoutube.com")));
    }

    void pluginResolve()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty() &&
            QStandardPaths::findExecutable(QStringLiteral("python")).isEmpty() &&
            QStandardPaths::findExecutable(QStringLiteral("py")).isEmpty())
            QSKIP("No Python on this machine");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const QString pluginDir = dir.filePath(QStringLiteral("test.plugin"));
        QVERIFY(QDir().mkpath(pluginDir));
        QFile manifest(pluginDir + QStringLiteral("/plugin.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        manifest.write(R"({"id":"test.plugin","name":"TestSite","version":"1.0.0","apiVersion":1,)"
                       R"("hosts":["example.com"],"entry":{"type":"python","file":"main.py"}})");
        manifest.close();
        QFile main(pluginDir + QStringLiteral("/main.py"));
        QVERIFY(main.open(QIODevice::WriteOnly));
        main.write("import json,sys\n"
                   "req=json.load(sys.stdin)\n"
                   "print(json.dumps({'title':'Test Title','qualities':[{'label':'720p','height':720}],"
                   "'streams':[{'kind':'video+audio','url':'https://example.com/v.mp4'}],"
                   "'subtitles':[{'language':'en','label':'English','url':'https://example.com/en.srt',"
                   "'format':'srt','auto':False}]}))\n");
        main.close();

        Plugins plugins(nullptr);
        const Plugins::Plugin *matched = plugins.match(QUrl(QStringLiteral("https://example.com/watch?v=1")));
        QVERIFY(matched);
        QCOMPARE(matched->name, QStringLiteral("TestSite"));
#ifdef Q_OS_WIN
        // The MSYS2 CI image has no usable Python for subprocess plugins;
        // matching above is covered, resolve is covered on Linux/macOS.
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        QSKIP("Plugin resolve needs Python, unavailable in Windows CI");
#endif
        QJsonObject answer;
        QString error;
        bool done = false;
        plugins.resolve(*matched, QStringLiteral("https://example.com/watch?v=1"), 720,
                        [&](const QJsonObject &json, const QString &err) {
                            answer = json;
                            error = err;
                            done = true;
                        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(answer.value(QStringLiteral("title")).toString(), QStringLiteral("Test Title"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // The plugin may spend ~80 s across its resolve attempts plus a
    // first-use setup retry; setup after install gets its own five minutes.
    void pluginTimeoutBudget()
    {
        QVERIFY(Plugins::kResolveTimeoutMs >= 120000);
        QCOMPARE(Plugins::kSetupTimeoutMs, 300000);
        QVERIFY(Plugins::kSetupTimeoutMs > Plugins::kResolveTimeoutMs);
    }

    // Issue #113 option B: Python is downloaded on first add-on install
    // only when no usable system Python is installed. The Windows Store
    // stub is not a real Python, and the shipped download is the pinned
    // official python.org embeddable archive.
    void pythonStoreStubAndPinnedDownload()
    {
        QVERIFY(
            Plugins::isPythonStoreStub(QStringLiteral("C:/Users/x/AppData/Local/Microsoft/WindowsApps/python.exe")));
        QVERIFY(Plugins::isPythonStoreStub(
            QStringLiteral("C:\\Users\\x\\AppData\\Local\\Microsoft\\WindowsApps\\python3.exe")));
        QVERIFY(!Plugins::isPythonStoreStub(QStringLiteral("C:/Python313/python.exe")));
        QVERIFY(!Plugins::isPythonStoreStub(QStringLiteral("/usr/bin/python3")));
        qunsetenv("LANGPLAYER_PYTHON_DOWNLOAD_URL");
        qunsetenv("LANGPLAYER_PYTHON_DOWNLOAD_SHA256");
        QVERIFY(Plugins::pythonDownloadUrl().startsWith(QStringLiteral("https://www.python.org/ftp/python/")));
        QVERIFY(Plugins::pythonDownloadUrl().contains(QStringLiteral("-embed-amd64.zip")));
        QVERIFY(Plugins::pythonDownloadUrl().contains(Plugins::pythonVersion()));
        QCOMPARE(Plugins::pythonDownloadSha256().size(), 64);
    }

    void pythonDownloadedOnFirstAddonOnlyIfNotInstalled()
    {
        const QString realPython = QStandardPaths::findExecutable(QStringLiteral("python3"));
        if (realPython.isEmpty())
            QSKIP("No Python on this machine to stand in for the downloaded runtime");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        qputenv("LANGPLAYER_PYTHON_DIR", dir.filePath(QStringLiteral("python")).toUtf8());

        const QByteArray mainPy = "import json,os,sys\n"
                                  "req=json.load(sys.stdin)\n"
                                  "marker=os.path.join(os.path.dirname(os.getcwd()),'setup-actions.txt')\n"
                                  "open(marker,'a').write(req.get('action','')+'\\n')\n"
                                  "print(json.dumps({'ok':True}))\n";
        const QString zipPath = dir.filePath(QStringLiteral("testsite.zip"));
        QVERIFY(writeFile(zipPath, makeZip({{QStringLiteral("plugin.json"),
                                             pluginManifest(QStringLiteral("test.site"), QStringLiteral("TestSite"),
                                                            QStringLiteral("1.0.0"), QStringLiteral("example.com"))},
                                            {QStringLiteral("main.py"), mainPy}})));
        // A stand-in for the embeddable archive: python.exe that runs
        // the real interpreter, so setup really executes through it.
        const QByteArray fakePythonZip =
            makeZip({{QStringLiteral("python.exe"), QByteArray("#!/bin/sh\nexec python3 \"$@\"\n")}});
        const QString fakePythonPath = dir.filePath(QStringLiteral("fake-python.zip"));
        QVERIFY(writeFile(fakePythonPath, fakePythonZip));
        const QString fakeSha =
            QString::fromLatin1(QCryptographicHash::hash(fakePythonZip, QCryptographicHash::Sha256).toHex());

        Plugins plugins(nullptr);

        // Python already installed: used as-is, nothing downloaded, even
        // though the download address is unusable.
        qputenv("LANGPLAYER_SYSTEM_PYTHON", realPython.toUtf8());
        qputenv("LANGPLAYER_PYTHON_DOWNLOAD_URL", "file:///does-not-exist.zip");
        qputenv("LANGPLAYER_PYTHON_DOWNLOAD_SHA256", "00");
        QVERIFY(plugins.installFromFileForTesting(QUrl::fromLocalFile(zipPath)));
        QTRY_VERIFY_WITH_TIMEOUT(!plugins.busy(), 10000);
        QCOMPARE(plugins.status(), QStringLiteral("Installed TestSite 1.0.0."));
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("python"))));

        // No Python installed: first add-on install downloads it once,
        // verifies it, and setup runs through the downloaded runtime.
        qputenv("LANGPLAYER_SYSTEM_PYTHON", "none");
        qputenv("LANGPLAYER_PYTHON_DOWNLOAD_URL", QUrl::fromLocalFile(fakePythonPath).toString().toUtf8());
        qputenv("LANGPLAYER_PYTHON_DOWNLOAD_SHA256", fakeSha.toUtf8());
        QVERIFY(plugins.installFromFileForTesting(QUrl::fromLocalFile(zipPath)));
        QVERIFY(plugins.status().contains(QStringLiteral("Downloading Python")));
        QTRY_VERIFY_WITH_TIMEOUT(!plugins.busy(), 10000);
#ifndef Q_OS_WIN
        QCOMPARE(plugins.status(), QStringLiteral("Installed TestSite 1.0.0."));
#endif
        QVERIFY(!Plugins::downloadedPythonPath().isEmpty());

        // Already downloaded: reused, no second download.
        qputenv("LANGPLAYER_PYTHON_DOWNLOAD_URL", "file:///does-not-exist.zip");
        QVERIFY(plugins.installFromFileForTesting(QUrl::fromLocalFile(zipPath)));
        QVERIFY(!plugins.status().contains(QStringLiteral("Downloading Python")));
        QTRY_VERIFY_WITH_TIMEOUT(!plugins.busy(), 10000);
#ifndef Q_OS_WIN
        QCOMPARE(plugins.status(), QStringLiteral("Installed TestSite 1.0.0."));
        QFile marker(dir.filePath(QStringLiteral("plugins/setup-actions.txt")));
        QVERIFY(marker.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(marker.readAll()).count(QStringLiteral("setup")), 3);
#endif
        qunsetenv("LANGPLAYER_SYSTEM_PYTHON");
        qunsetenv("LANGPLAYER_PYTHON_DOWNLOAD_URL");
        qunsetenv("LANGPLAYER_PYTHON_DOWNLOAD_SHA256");
        qunsetenv("LANGPLAYER_PYTHON_DIR");
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // Installing (and updating) a source plugin runs {"action":"setup"}
    // right away, with a plain busy status, before first use.
    void pluginSetupAfterInstallAndUpdate()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Plugin setup needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        const QByteArray mainPy = "import json,os,sys,time\n"
                                  "req=json.load(sys.stdin)\n"
                                  "marker=os.path.join(os.path.dirname(os.getcwd()),'setup-actions.txt')\n"
                                  "open(marker,'a').write(req.get('action','')+'\\n')\n"
                                  "time.sleep(1)\n"
                                  "print(json.dumps({'ok':True}))\n";
        Plugins plugins(nullptr);
        for (const QString &version : {QStringLiteral("1.0.0"), QStringLiteral("2.0.0")}) {
            const QString zipPath = dir.filePath(QStringLiteral("test-%1.zip").arg(version));
            QVERIFY(
                writeFile(zipPath, makeZip({{QStringLiteral("plugin.json"),
                                             pluginManifest(QStringLiteral("test.plugin"), QStringLiteral("TestSite"),
                                                            version, QStringLiteral("example.com"))},
                                            {QStringLiteral("main.py"), mainPy}})));
            QVERIFY(plugins.installFromFileForTesting(QUrl::fromLocalFile(zipPath)));
            // Installed already, setup still running in the background.
            QVERIFY(plugins.busy());
            QCOMPARE(plugins.status(), QStringLiteral("Setting up TestSite…"));
            QTRY_VERIFY_WITH_TIMEOUT(!plugins.busy(), 10000);
            QCOMPARE(plugins.status(), QStringLiteral("Installed TestSite %1.").arg(version));
        }
        QFile marker(dir.filePath(QStringLiteral("plugins/setup-actions.txt")));
        QVERIFY(marker.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(marker.readAll()), QStringLiteral("setup\nsetup\n"));
        const Plugins::Plugin *matched = plugins.match(QUrl(QStringLiteral("https://example.com/watch?v=1")));
        QVERIFY(matched);
        QCOMPARE(matched->version, QStringLiteral("2.0.0"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // Setup failure (error answer or crash) never fails the install, and
    // the plugin's own words — tool names included — never reach the user.
    void pluginSetupFailureIsNotFatal()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Plugin setup needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        Plugins plugins(nullptr);
        const QList<QPair<QString, QByteArray>> cases = {
            {QStringLiteral("fail"), "import json,sys\n"
                                     "json.load(sys.stdin)\n"
                                     "print('yt-dlp deno exploded',file=sys.stderr)\n"
                                     "print(json.dumps({'error':'setup','message':'yt-dlp and deno exploded'}))\n"},
            {QStringLiteral("crash"), "import sys\n"
                                      "sys.stdin.read()\n"
                                      "print('yt-dlp deno exploded',file=sys.stderr)\n"
                                      "sys.exit(3)\n"},
        };
        for (const auto &[id, mainPy] : cases) {
            const QString zipPath = dir.filePath(id + QStringLiteral(".zip"));
            QVERIFY(
                writeFile(zipPath, makeZip({{QStringLiteral("plugin.json"),
                                             pluginManifest(QStringLiteral("test.") + id, QStringLiteral("TestSite"),
                                                            QStringLiteral("1.0.0"), id + QStringLiteral(".example"))},
                                            {QStringLiteral("main.py"), mainPy}})));
            QVERIFY(plugins.installFromFileForTesting(QUrl::fromLocalFile(zipPath)));
            QTRY_VERIFY_WITH_TIMEOUT(!plugins.busy(), 10000);
            QCOMPARE(plugins.status(),
                     QStringLiteral("Installed TestSite 1.0.0. Setup will finish when you first use it."));
            QVERIFY(!plugins.status().contains(QStringLiteral("yt-dlp")));
            QVERIFY(!plugins.status().contains(QStringLiteral("deno")));
            // Still installed and usable: first resolve retries setup.
            QVERIFY(plugins.match(QUrl(QStringLiteral("https://%1.example/watch").arg(id))));
        }
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // The speech add-on speaks a different protocol: no setup run for it.
    void pluginSpeechSkipsSetup()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        const QString zipPath = dir.filePath(QStringLiteral("speech.zip"));
        QVERIFY(writeFile(
            zipPath,
            makeZip(
                {{QStringLiteral("plugin.json"), QByteArray(R"({"id":"test.speech","name":"Speech","version":"1.0.0",)"
                                                            R"("apiVersion":1,"type":"speech","hosts":[],)"
                                                            R"("entry":{"type":"executable","file":"tool"}})")},
                 {QStringLiteral("tool"), QByteArray("#!/bin/sh\ntouch \"$(dirname \"$0\")/../setup-ran.txt\"\n")}})));
        Plugins plugins(nullptr);
        QVERIFY(plugins.installFromFileForTesting(QUrl::fromLocalFile(zipPath)));
        QVERIFY(!plugins.busy());
        QCOMPARE(plugins.status(), QStringLiteral("Installed Speech 1.0.0."));
        QTest::qWait(300);
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("plugins/setup-ran.txt"))));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // Issue #133: feature availability follows installed + enabled
    // state for every add-on type, with no restart.
    void pluginFeatureAvailability()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins plugins(nullptr);
        QVERIFY(!plugins.translationAvailable());
        QVERIFY(!plugins.contextAvailable());
        QVERIFY(!plugins.voiceAvailable());
        QVERIFY(!plugins.speechAvailable());
        QVERIFY(!plugins.backupAvailable());
        QVERIFY(!plugins.gameAvailable());
        QVERIFY(!plugins.subtitleSearchAvailable());

        const auto writePlugin = [&](const QString &folder, const QByteArray &manifest,
                                     const QString &entry = QStringLiteral("main.py")) {
            const QString pluginDir = dir.filePath(folder);
            QVERIFY(QDir().mkpath(pluginDir));
            QVERIFY(writeFile(pluginDir + QStringLiteral("/plugin.json"), manifest));
            QVERIFY(writeFile(pluginDir + u'/' + entry, QByteArray("# fixture\n")));
        };
        writePlugin(QStringLiteral("test.translate"),
                    R"({"id":"test.translate","name":"Translator","version":"1.0.0","apiVersion":1,)"
                    R"("type":"translate","hosts":[],"entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("test.context"),
                    R"({"id":"test.context","name":"Context","version":"1.0.0","apiVersion":1,)"
                    R"("type":"context","hosts":[],"entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("test.voice"),
                    R"({"id":"test.voice","name":"Voice","version":"1.0.0","apiVersion":1,)"
                    R"("type":"voice","hosts":[],"entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("whisper"),
                    R"({"id":"whisper","name":"Speech","version":"1.0.0","apiVersion":1,)"
                    R"("type":"speech","hosts":[],"entry":{"type":"executable","file":"langplayer-whisper-plugin"}})",
#ifdef Q_OS_WIN
                    QStringLiteral("langplayer-whisper-plugin.exe"));
#else
                    QStringLiteral("langplayer-whisper-plugin"));
#endif
        writePlugin(QStringLiteral("test.game"),
                    R"({"id":"test.game","name":"Game","version":"1.0.0","apiVersion":1,)"
                    R"("type":"word-game","hosts":[],"game":{"kind":"choices","tab":"Test Game"},)"
                    R"("entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("test.subsearch"),
                    R"({"id":"test.subsearch","name":"Sub Search","version":"1.0.0","apiVersion":1,)"
                    R"("type":"subtitle-search","hosts":[],"entry":{"type":"python","file":"main.py"}})");
        writePlugin(QStringLiteral("test.backup"),
                    R"({"id":"test.backup","name":"Backup","version":"1.0.0","apiVersion":1,)"
                    R"("type":"backup","hosts":[],"auth":"google","fileExport":true,)"
                    R"("entry":{"type":"python","file":"main.py"}})");
        plugins.refresh();
        // A previous run may have left these fixture ids disabled.
        plugins.setEnabled(QStringLiteral("test.backup"), true);
        plugins.setEnabled(QStringLiteral("test.game"), true);
        plugins.setEnabled(QStringLiteral("test.subsearch"), true);
        QVERIFY(plugins.subtitleSearchAvailable());
        QCOMPARE(plugins.subtitleSearchPlugins().size(), 1);
        QVERIFY(plugins.gameAvailable());
        QCOMPARE(plugins.gamePlugins().size(), 1);
        QCOMPARE(plugins.gamePlugins().first().gameKind, QStringLiteral("choices"));
        QCOMPARE(plugins.gamePlugins().first().gameTab, QStringLiteral("Test Game"));
        QVERIFY(plugins.backupAvailable());
        QCOMPARE(plugins.backupPlugins().size(), 1);
        QCOMPARE(plugins.backupPlugins().first().auth, QStringLiteral("google"));
        QVERIFY(plugins.backupPlugins().first().fileExport);
        QVERIFY(plugins.translationAvailable());
        QVERIFY(plugins.contextAvailable());
        QVERIFY(plugins.voiceAvailable());
        QVERIFY(plugins.speechAvailable());

        plugins.setEnabled(QStringLiteral("test.translate"), false);
        plugins.setEnabled(QStringLiteral("test.context"), false);
        plugins.setEnabled(QStringLiteral("test.voice"), false);
        plugins.setEnabled(QStringLiteral("whisper"), false);
        plugins.setEnabled(QStringLiteral("test.backup"), false);
        plugins.setEnabled(QStringLiteral("test.game"), false);
        plugins.setEnabled(QStringLiteral("test.subsearch"), false);
        QVERIFY(!plugins.subtitleSearchAvailable());
        QVERIFY(!plugins.gameAvailable());
        QVERIFY(!plugins.backupAvailable());
        QVERIFY(!plugins.translationAvailable());
        QVERIFY(!plugins.contextAvailable());
        QVERIFY(!plugins.voiceAvailable());
        QVERIFY(!plugins.speechAvailable());

        plugins.setEnabled(QStringLiteral("test.translate"), true);
        plugins.setEnabled(QStringLiteral("test.context"), true);
        plugins.setEnabled(QStringLiteral("test.voice"), true);
        plugins.setEnabled(QStringLiteral("whisper"), true);
        plugins.setEnabled(QStringLiteral("test.backup"), true);
        plugins.setEnabled(QStringLiteral("test.game"), true);
        QVERIFY(plugins.gameAvailable());
        QCOMPARE(plugins.gamePlugins().size(), 1);
        QCOMPARE(plugins.gamePlugins().first().gameKind, QStringLiteral("choices"));
        QCOMPARE(plugins.gamePlugins().first().gameTab, QStringLiteral("Test Game"));
        QVERIFY(plugins.backupAvailable());
        QVERIFY(plugins.translationAvailable() && plugins.contextAvailable() && plugins.voiceAvailable() &&
                plugins.speechAvailable());
        plugins.removePlugin(QStringLiteral("test.translate"));
        plugins.removePlugin(QStringLiteral("test.context"));
        plugins.removePlugin(QStringLiteral("test.voice"));
        plugins.removePlugin(QStringLiteral("whisper"));
        plugins.removePlugin(QStringLiteral("test.backup"));
        plugins.removePlugin(QStringLiteral("test.subsearch"));
        QVERIFY(!plugins.subtitleSearchAvailable());
        QVERIFY(!plugins.backupAvailable());
        QVERIFY(!plugins.translationAvailable());
        QVERIFY(!plugins.contextAvailable());
        QVERIFY(!plugins.voiceAvailable());
        QVERIFY(!plugins.speechAvailable());
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // Issue #253: Whisper's own model list is read now, so it has to
    // stay the same files the built-in list downloads and checks.
    void publishedWhisperModelsMatchBuiltIn()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile published(QStringLiteral(LANGPLAYER_ADDON_MANIFESTS_DIR "/whisper-1.0.2.json"));
        QVERIFY(published.open(QIODevice::ReadOnly));
        const QString pluginDir = dir.filePath(QStringLiteral("whisper"));
        QVERIFY(QDir().mkpath(pluginDir));
        ProService::instance()->setActiveForTesting(true);
        AppSettings::instance()->setAsrPluginId({});
        AppSettings::instance()->setPreferredProvider(QStringLiteral("speech"), {});
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins::instance()->refresh();
        AsrEngine asr;
        const QVariantList builtIn = asr.models();
        QVERIFY(writeFile(pluginDir + QStringLiteral("/plugin.json"), published.readAll()));
        QVERIFY(writeFile(pluginDir + QStringLiteral("/langplayer-whisper-plugin"), "# fixture\n"));
        Plugins::instance()->refresh();
        QCOMPARE(asr.currentEngine(), QStringLiteral("whisper"));
        const QVariantList own = asr.models();
        QCOMPARE(own.size(), builtIn.size());
        for (qsizetype i = 0; i < own.size(); ++i) {
            QCOMPARE(own.at(i).toMap().value(QStringLiteral("id")), builtIn.at(i).toMap().value(QStringLiteral("id")));
            QCOMPARE(own.at(i).toMap().value(QStringLiteral("bytes")),
                     builtIn.at(i).toMap().value(QStringLiteral("bytes")));
        }
        QCOMPARE(own.at(3).toMap().value(QStringLiteral("label")).toString(),
                 QStringLiteral("Medium (best accuracy here) · 514 MB"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    // Issue #226: Whisper + TinyASR both installed, user picks one,
    // choice persists, default stays Whisper for existing users.
    void speechEnginePicker()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        qunsetenv("LANGPLAYER_TINYASR_PLUGIN");
        qunsetenv("LANGPLAYER_WHISPER_PLUGIN");
        const auto writeSpeech = [&](const QString &folder, const QByteArray &manifest, const QString &entry) {
            const QString pluginDir = dir.filePath(folder);
            QVERIFY(QDir().mkpath(pluginDir));
            QVERIFY(writeFile(pluginDir + QStringLiteral("/plugin.json"), manifest));
            QVERIFY(writeFile(pluginDir + u'/' + entry, QByteArray("# fixture\n")));
        };
        writeSpeech(QStringLiteral("whisper"),
                    R"JSON({"id":"whisper","name":"Speech add-on (Whisper)","version":"1.0.0","apiVersion":1,)JSON"
                    R"("type":"speech","hosts":[],"entry":{"type":"executable","file":"langplayer-whisper-plugin"}})",
                    QStringLiteral("langplayer-whisper-plugin"));
        writeSpeech(QStringLiteral("tinyasr"),
                    R"JSON({"id":"tinyasr","name":"Make subtitles (TinyASR)","version":"1.0.0","apiVersion":1,)JSON"
                    R"("type":"speech","speechEngine":"tinyasr","hosts":[],)"
                    R"("entry":{"type":"executable","file":"langplayer-tinyasr-plugin"}})",
                    QStringLiteral("langplayer-tinyasr-plugin"));
        Plugins::instance()->refresh();
        ProService::instance()->setActiveForTesting(true);
        const auto speech = Plugins::instance()->speechPlugins();
        QCOMPARE(speech.size(), 2);
        AsrEngine asr;
        QCOMPARE(asr.engines().size(), 2);
        AppSettings::instance()->setAsrPluginId({});
        AppSettings::instance()->setPreferredProvider(QStringLiteral("speech"), {});
        QCOMPARE(asr.currentEngine(), QStringLiteral("whisper"));
        asr.setCurrentEngine(QStringLiteral("tinyasr"));
        QCOMPARE(asr.currentEngine(), QStringLiteral("tinyasr"));
        QCOMPARE(AppSettings::instance()->asrPluginId(), QStringLiteral("tinyasr"));
        // Disabled add-on leaves the picker; choice falls back plainly.
        Plugins::instance()->setEnabled(QStringLiteral("tinyasr"), false);
        QCOMPARE(asr.engines().size(), 1);
        QCOMPARE(asr.currentEngine(), QStringLiteral("whisper"));
        Plugins::instance()->setEnabled(QStringLiteral("tinyasr"), true);
        AppSettings::instance()->setAsrPluginId({});
        AppSettings::instance()->setPreferredProvider(QStringLiteral("speech"), {});
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    // Issues #248/#247: Whisper cues must reach the Generated track
    // whether or not TinyASR is also installed, and switching video
    // mid-generation must stop the old job at once with no stale cues.
    void whisperCuesAndSwitchVideoCancel()
    {
#ifdef Q_OS_WIN
        QSKIP("Fixture speech helpers are shell scripts");
#else
        const auto writeWav = [](const QString &path) {
            // 6 s of 16 kHz mono silence: enough for one ASR chunk.
            const int samples = 16000 * 6;
            QByteArray wav;
            auto u32 = [&wav](quint32 v) {
                for (int i = 0; i < 4; ++i)
                    wav.append(char((v >> (8 * i)) & 0xff));
            };
            auto u16 = [&wav](quint16 v) {
                wav.append(char(v & 0xff));
                wav.append(char((v >> 8) & 0xff));
            };
            wav += "RIFF";
            u32(quint32(36 + samples * 2));
            wav += "WAVEfmt ";
            u32(16);
            u16(1);
            u16(1);
            u32(16000);
            u32(32000);
            u16(2);
            u16(16);
            wav += "data";
            u32(quint32(samples * 2));
            wav += QByteArray(samples * 2, '\0');
            return writeFile(path, wav);
        };
        const auto installSpeech = [](const QString &root, const QString &id, const QString &engine,
                                      const QString &mode, const QByteArray &script) {
            const QString dir = QDir(root).filePath(id);
            if (!QDir().mkpath(dir))
                return false;
            const QByteArray manifest =
                QStringLiteral("{\"id\":\"%1\",\"name\":\"%1\",\"version\":\"1.0.0\",\"apiVersion\":1,"
                               "\"type\":\"speech\",\"speechEngine\":\"%2\",\"sessionMode\":\"%3\","
                               "\"entry\":{\"type\":\"executable\",\"file\":\"helper\"}}")
                    .arg(id, engine, mode)
                    .toUtf8();
            if (!writeFile(dir + QStringLiteral("/plugin.json"), manifest) ||
                !writeFile(dir + QStringLiteral("/helper"), script))
                return false;
            return QFile::setPermissions(dir + QStringLiteral("/helper"),
                                         QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        };
        const QByteArray whisperScript =
            "#!/usr/bin/env python3\n"
            "import json, sys, time\n"
            "if '--slow' in open(sys.argv[sys.argv.index('--model') + 1], 'rb').read(16).decode('latin1'):\n"
            "    time.sleep(3)\n"
            "print(json.dumps({'cues': [{'start': 0.5, 'end': 2.0, 'text': 'Whisper line'}]}))\n";
        const QByteArray tinyScript = "#!/usr/bin/env python3\n"
                                      "import json, sys\n"
                                      "print(json.dumps({'ok': True, 'languages': []}))\n"
                                      "sys.exit(9)\n";
        // Fake installed Whisper model (>1 MB passes the installed check).
        const QString modelPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                                  QStringLiteral("/plugin-data/whisper/models/ggml-base-q5_1.bin");
        QVERIFY(QDir().mkpath(QFileInfo(modelPath).absolutePath()));
        QVERIFY(writeFile(modelPath, QByteArray(1100000, '\0')));
        AppSettings::instance()->setAsrModel(QStringLiteral("base"));

        for (const bool withTiny : {false, true}) {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
            QVERIFY(installSpeech(dir.path(), QStringLiteral("whisper"), QStringLiteral("whisper"),
                                  QStringLiteral("chunk"), whisperScript));
            if (withTiny)
                QVERIFY(installSpeech(dir.path(), QStringLiteral("tinyasr"), QStringLiteral("tinyasr"),
                                      QStringLiteral("session"), tinyScript));
            Plugins::instance()->refresh();
            ProService::instance()->setActiveForTesting(true);
            Session session;
            const QString media = dir.filePath(QStringLiteral("video.wav"));
            QVERIFY(writeWav(media));
            session.open(media);
            session.asr()->setCurrentEngine(QStringLiteral("whisper"));
            QSignalSpy cuesSpy(session.asr(), &AsrEngine::cuesReady);
            QSignalSpy finishedSpy(session.asr(), &AsrEngine::finished);
            session.asr()->generate(media, 0, 6, QStringLiteral("en"), 0, false);
            QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.count() >= 1, 30000);
            QVERIFY(cuesSpy.count() >= 1);
            // Cues landed on the selected Generated track (player+transcript).
            QVERIFY(session.subtitleKey().startsWith(QStringLiteral("file:")));
            QCOMPARE(session.cues()->rowCount(), 1);
            QVERIFY(!session.asr()->busy());
        }

        // #247: switch video while a slow chunk is running.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        QVERIFY(installSpeech(dir.path(), QStringLiteral("whisper"), QStringLiteral("whisper"), QStringLiteral("chunk"),
                              whisperScript));
        QVERIFY(writeFile(modelPath, QByteArray("--slow") + QByteArray(1100000, '\0')));
        Plugins::instance()->refresh();
        Session session;
        const QString first = dir.filePath(QStringLiteral("first.wav"));
        const QString second = dir.filePath(QStringLiteral("second.wav"));
        QVERIFY(writeWav(first));
        QVERIFY(writeWav(second));
        session.open(first);
        session.asr()->setCurrentEngine(QStringLiteral("whisper"));
        QSignalSpy cuesSpy(session.asr(), &AsrEngine::cuesReady);
        session.asr()->generate(first, 0, 6, QStringLiteral("en"), 0, false);
        QTRY_VERIFY_WITH_TIMEOUT(session.asr()->busy(), 10000);
        QTest::qWait(500);    // chunk is inside the slow helper now
        session.open(second); // switch video: old generation stops
        QVERIFY(!session.asr()->busy());
        QCOMPARE(session.asr()->statusText(), QStringLiteral("Subtitle making stopped."));
        QTest::qWait(4000);           // old helper would have finished by now
        QCOMPARE(cuesSpy.count(), 0); // no stale cues in the new video
        QCOMPARE(session.cues()->rowCount(), 0);
        // New video is usable: generation works again (slow helper).
        QSignalSpy finishedSpy(session.asr(), &AsrEngine::finished);
        session.asr()->generate(second, 0, 6, QStringLiteral("en"), 0, false);
        QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.count() >= 1, 30000);
        QCOMPARE(session.cues()->rowCount(), 1);
        QFile::remove(modelPath);
        AppSettings::instance()->setAsrPluginId({});
        AppSettings::instance()->setPreferredProvider(QStringLiteral("speech"), {});
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
#endif
    }

    // Issue #250: tap downloaded TinyASR language to select, persist,
    // default learning language, fallback when pack removed, selected
    // language passed to the session.
    void tinyAsrLanguageSelection()
    {
#ifdef Q_OS_WIN
        QSKIP("Fixture speech helper is a shell script");
#else
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const QString pluginDir = dir.filePath(QStringLiteral("tinyasr"));
        QVERIFY(QDir().mkpath(pluginDir));
        QVERIFY(writeFile(
            pluginDir + QStringLiteral("/plugin.json"),
            QByteArray(R"JSON({"id":"tinyasr","name":"Make subtitles (TinyASR)","version":"1.0.0","apiVersion":1,)JSON"
                       R"("type":"speech","speechEngine":"tinyasr","sessionMode":"session",)"
                       R"("entry":{"type":"executable","file":"helper"}})")));
        const QByteArray helper =
            "#!/usr/bin/env python3\n"
            "import json, os, sys\n"
            "args = sys.argv[1:]\n"
            "def val(flag):\n"
            "    return args[args.index(flag) + 1] if flag in args else ''\n"
            "data = val('--data-dir')\n"
            "os.makedirs(data, exist_ok=True)\n"
            "state = os.path.join(data, 'downloaded.json')\n"
            "downloaded = json.load(open(state)) if os.path.exists(state) else ['en', 'bn']\n"
            "langs = [('en', 'English'), ('bn', 'Bangla'), ('de', 'German')]\n"
            "if '--session' in args:\n"
            "    open(os.path.join(data, 'session-language.txt'), 'w').write(val('--language'))\n"
            "    for line in sys.stdin:\n"
            "        cmd = json.loads(line)\n"
            "        if cmd.get('cmd') == 'done':\n"
            "            break\n"
            "        print(json.dumps({'event': 'cues', 'id': cmd.get('id'), 'cues': "
            "[{'start': 0.5, 'end': 2.0, 'text': 'Tiny line'}]}), flush=True)\n"
            "    sys.exit(0)\n"
            "action = val('--action')\n"
            "if action == 'download' and val('--lang') not in downloaded:\n"
            "    downloaded.append(val('--lang'))\n"
            "if action == 'remove' and val('--lang') in downloaded:\n"
            "    downloaded.remove(val('--lang'))\n"
            "json.dump(downloaded, open(state, 'w'))\n"
            "rows = [{'code': c, 'name': n, 'downloaded': c in downloaded, 'sizeBytes': 35000000} "
            "for c, n in langs]\n"
            "rows.sort(key=lambda r: (not r['downloaded'], r['name']))\n"
            "print(json.dumps({'ok': True, 'languages': rows}))\n";
        QVERIFY(writeFile(pluginDir + QStringLiteral("/helper"), helper));
        QVERIFY(QFile::setPermissions(pluginDir + QStringLiteral("/helper"),
                                      QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        Plugins::instance()->refresh();
        ProService::instance()->setActiveForTesting(true);
        AppSettings::instance()->setStudyLang(QStringLiteral("bn"));
        AppSettings::instance()->setAsrLanguage({});
        QFile::remove(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                      QStringLiteral("/plugin-data/tinyasr/downloaded.json"));
        AsrEngine asr;
        asr.setCurrentEngine(QStringLiteral("tinyasr"));
        QTRY_VERIFY_WITH_TIMEOUT(asr.languages().size() == 3, 10000);
        QCOMPARE(asr.selectedLanguage(), QStringLiteral("bn")); // learning default
        asr.setSelectedLanguage(QStringLiteral("de"));          // not downloaded: rejected
        QCOMPARE(asr.selectedLanguage(), QStringLiteral("bn"));
        asr.setSelectedLanguage(QStringLiteral("en"));
        QCOMPARE(asr.selectedLanguage(), QStringLiteral("en"));
        QCOMPARE(AppSettings::instance()->asrLanguage(), QStringLiteral("en")); // persisted
        bool enSelected = false;
        for (const QVariant &v : asr.languages())
            if (v.toMap().value(QStringLiteral("code")).toString() == QStringLiteral("en"))
                enSelected = v.toMap().value(QStringLiteral("selected")).toBool();
        QVERIFY(enSelected);
        // Removing the selected pack falls back to the learning language.
        asr.removeLanguage(QStringLiteral("en"));
        QTRY_VERIFY_WITH_TIMEOUT(asr.selectedLanguage() == QStringLiteral("bn"), 10000);
        // Selected language is passed to the session process.
        const QString media = dir.filePath(QStringLiteral("video.wav"));
        QByteArray wav;
        const int samples = 16000 * 6;
        auto u32 = [&wav](quint32 v) {
            for (int i = 0; i < 4; ++i)
                wav.append(char((v >> (8 * i)) & 0xff));
        };
        auto u16 = [&wav](quint16 v) {
            wav.append(char(v & 0xff));
            wav.append(char((v >> 8) & 0xff));
        };
        wav += "RIFF";
        u32(quint32(36 + samples * 2));
        wav += "WAVEfmt ";
        u32(16);
        u16(1);
        u16(1);
        u32(16000);
        u32(32000);
        u16(2);
        u16(16);
        wav += "data";
        u32(quint32(samples * 2));
        wav += QByteArray(samples * 2, '\0');
        QVERIFY(writeFile(media, wav));
        QTRY_VERIFY_WITH_TIMEOUT(!asr.languageBusy(), 10000);
        QSignalSpy cuesSpy(&asr, &AsrEngine::cuesReady);
        QSignalSpy finishedSpy(&asr, &AsrEngine::finished);
        asr.generate(media, 0, 6, QStringLiteral("en"), 0, false);
        QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.count() >= 1, 30000);
        QVERIFY(cuesSpy.count() >= 1);
        QFile langFile(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                       QStringLiteral("/plugin-data/tinyasr/session-language.txt"));
        QVERIFY(langFile.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(langFile.readAll()), QStringLiteral("bn"));
        AppSettings::instance()->setAsrLanguage({});
        AppSettings::instance()->setAsrPluginId({});
        AppSettings::instance()->setPreferredProvider(QStringLiteral("speech"), {});
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
#endif
    }

    // Issue #226 real contract (opt-in): LANGPLAYER_TINYASR_PLUGIN +
    // LANGPLAYER_TINYASR_TEST_MEDIA point at the built helper and a
    // speech video; packs must already be in the app data dir.
    // Proves: 94-language list, one session, chunk cues, finish.
    void tinyAsrSessionContract()
    {
        const QString plugin = qEnvironmentVariable("LANGPLAYER_TINYASR_PLUGIN");
        const QString media = qEnvironmentVariable("LANGPLAYER_TINYASR_TEST_MEDIA");
        if (plugin.isEmpty() || media.isEmpty() || !QFileInfo::exists(plugin) || !QFileInfo::exists(media))
            QSKIP("Set LANGPLAYER_TINYASR_PLUGIN and LANGPLAYER_TINYASR_TEST_MEDIA for the real TinyASR test");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const QString pluginDir = dir.filePath(QStringLiteral("tinyasr"));
        QVERIFY(QDir().mkpath(pluginDir));
        QVERIFY(writeFile(
            pluginDir + QStringLiteral("/plugin.json"),
            QByteArray(R"JSON({"id":"tinyasr","name":"Make subtitles (TinyASR)","version":"1.0.0","apiVersion":1,)JSON"
                       R"("type":"speech","speechEngine":"tinyasr","hosts":[],)"
                       R"("entry":{"type":"executable","file":"langplayer-tinyasr-plugin"}})")));
        QVERIFY(writeFile(pluginDir + QStringLiteral("/langplayer-tinyasr-plugin"), QByteArray("# fixture\n")));
        Plugins::instance()->refresh();
        ProService::instance()->setActiveForTesting(true);
        AsrEngine asr;
        asr.setCurrentEngine(QStringLiteral("tinyasr"));
        QTRY_VERIFY_WITH_TIMEOUT(asr.languages().size() == 94, 30000);
        QSignalSpy cuesSpy(&asr, &AsrEngine::cuesReady);
        QSignalSpy finishedSpy(&asr, &AsrEngine::finished);
        asr.generate(media, 0, 110, QStringLiteral("en"), 0, false);
        QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.count() >= 1, 120000);
        QVERIFY(cuesSpy.count() >= 2); // chunk by chunk, not one blob
        int lines = 0;
        for (const QList<QVariant> &args : cuesSpy)
            lines += args.first().toList().size();
        QVERIFY(lines >= 5);
        QVERIFY(!asr.busy());
        AppSettings::instance()->setAsrPluginId({});
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    // Issue #134: backup contract through a fixture add-on, updated
    // add-on used without restart, removed add-on fails plainly.
    void backupPluginContract()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Backup plugin fixture needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins *plugins = Plugins::instance();
        const QString pluginDir = dir.filePath(QStringLiteral("test.backup"));
        QVERIFY(QDir().mkpath(pluginDir));
        const auto writeManifest = [&](const QString &version) {
            return writeFile(pluginDir + QStringLiteral("/plugin.json"),
                             QStringLiteral("{\"id\":\"test.backup\",\"name\":\"Fixture Backup\","
                                            "\"version\":\"%1\",\"apiVersion\":1,\"type\":\"backup\","
                                            "\"hosts\":[],\"fileExport\":true,"
                                            "\"entry\":{\"type\":\"python\",\"file\":\"main.py\"}}")
                                 .arg(version)
                                 .toUtf8());
        };
        QVERIFY(writeManifest(QStringLiteral("1.0.0")));
        const QByteArray mainPy =
            "import json,os,shutil,sys\n"
            "req=json.load(sys.stdin)\n"
            "store=os.path.join(os.getcwd(),'store'); os.makedirs(store,exist_ok=True)\n"
            "a=req.get('action')\n"
            "if a=='backup':\n"
            "    dst=os.path.join(store,req['name']); shutil.copyfile(req['archivePath'],dst)\n"
            "    print(json.dumps({'ok':True,'id':req['name'],'name':req['name'],'size':os.path.getsize(dst)}))\n"
            "elif a=='list':\n"
            "    items=[{'id':n,'name':n,'size':os.path.getsize(os.path.join(store,n)),'when':'2026-12-30T00:00:00Z'} "
            "for n in sorted(os.listdir(store),reverse=True)]\n"
            "    print(json.dumps({'ok':True,'backups':items}))\n"
            "elif a=='download':\n"
            "    shutil.copyfile(os.path.join(store,req['id']),req['archivePath']); print(json.dumps({'ok':True}))\n"
            "elif a=='delete':\n"
            "    os.remove(os.path.join(store,req['id'])); print(json.dumps({'ok':True}))\n"
            "elif a=='export':\n"
            "    shutil.copyfile(req['archivePath'],req['path']); print(json.dumps({'ok':True,'size':1}))\n"
            "elif a=='import':\n"
            "    shutil.copyfile(req['path'],req['archivePath']); print(json.dumps({'ok':True,'size':1}))\n"
            "else:\n"
            "    print(json.dumps({'ok':True,'label':'fixture'}))\n";
        QVERIFY(writeFile(pluginDir + QStringLiteral("/main.py"), mainPy));
        plugins->refresh();
        plugins->setEnabled(QStringLiteral("test.backup"), true);
        QVERIFY(plugins->backupAvailable());
        BackupService *backup = BackupService::instance();
        QCOMPARE(backup->sections().size(), 1);

        backup->backupNow(QStringLiteral("test.backup"));
        QTRY_VERIFY_WITH_TIMEOUT(!backup->busy(), 30000);
        QVERIFY2(backup->error().isEmpty(), qPrintable(backup->error()));
        QTRY_VERIFY_WITH_TIMEOUT(
            !backup->busy() &&
                backup->sections().first().toMap().value(QStringLiteral("archives")).toList().size() == 1,
            30000);
        const QVariantMap section = backup->sections().first().toMap();
        QVERIFY(section.value(QStringLiteral("lastLabel")).toString() != QStringLiteral("—"));
        const QString archiveId =
            section.value(QStringLiteral("archives")).toList().first().toMap().value(QStringLiteral("id")).toString();
        QVERIFY(archiveId.startsWith(QStringLiteral("langplayer-backup-")));

        // Updated add-on (v2) is picked up without restarting.
        QVERIFY(writeManifest(QStringLiteral("2.0.0")));
        plugins->refresh();
        QCOMPARE(backup->sections().first().toMap().value(QStringLiteral("version")).toString(),
                 QStringLiteral("2.0.0"));

        const QString exportPath = dir.filePath(QStringLiteral("exported.tar"));
        backup->exportToFile(QStringLiteral("test.backup"), QUrl::fromLocalFile(exportPath));
        QTRY_VERIFY_WITH_TIMEOUT(!backup->busy(), 30000);
        QVERIFY(QFileInfo::exists(exportPath));
        backup->importFromFile(QStringLiteral("test.backup"), QUrl::fromLocalFile(exportPath));
        QTRY_VERIFY_WITH_TIMEOUT(!backup->busy(), 30000);
        QVERIFY2(backup->error().isEmpty(), qPrintable(backup->error()));
        backup->restoreArchive(QStringLiteral("test.backup"), archiveId);
        QTRY_VERIFY_WITH_TIMEOUT(!backup->busy(), 30000);
        QVERIFY2(backup->error().isEmpty(), qPrintable(backup->error()));
        backup->deleteArchive(QStringLiteral("test.backup"), archiveId);
        QTRY_VERIFY_WITH_TIMEOUT(!backup->busy(), 30000);

        plugins->setEnabled(QStringLiteral("test.backup"), false);
        QVERIFY(!plugins->backupAvailable());
        QVERIFY(backup->sections().isEmpty());
        backup->backupNow(QStringLiteral("test.backup"));
        QVERIFY(!backup->error().isEmpty());
        plugins->setEnabled(QStringLiteral("test.backup"), true);
        plugins->removePlugin(QStringLiteral("test.backup"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        plugins->refresh();
    }

    // Issue #141: subtitle-search contract through a fixture add-on.
    // Search/download go to the add-on only (no built-in provider),
    // settings ride along, bad rows are dropped, an updated add-on is
    // used without restarting, and disabled/removed fails plainly.
    void subtitleSearchPluginContract()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Subtitle-search plugin fixture needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        Plugins *plugins = Plugins::instance();
        const QString pluginDir = dir.filePath(QStringLiteral("test.subsearch"));
        QVERIFY(QDir().mkpath(pluginDir));
        const auto writeManifest = [&](const QString &version) {
            return writeFile(
                pluginDir + QStringLiteral("/plugin.json"),
                QStringLiteral("{\"id\":\"test.subsearch\",\"name\":\"Fixture Subtitles\",\"version\":\"%1\","
                               "\"apiVersion\":1,\"type\":\"subtitle-search\",\"hosts\":[],"
                               "\"entry\":{\"type\":\"python\",\"file\":\"main.py\"},"
                               "\"settings\":[{\"key\":\"apiKey\",\"label\":\"API key\",\"type\":\"password\","
                               "\"default\":\"\"}]}")
                    .arg(version)
                    .toUtf8());
        };
        QVERIFY(writeManifest(QStringLiteral("1.0.0")));
        const QByteArray mainPy =
            "import json,os,sys\n"
            "req=json.load(sys.stdin)\n"
            "open(os.path.join(os.getcwd(),'request.json'),'w').write(json.dumps(req))\n"
            "marker=open(os.path.join(os.getcwd(),'marker.txt')).read().strip() if "
            "os.path.exists(os.path.join(os.getcwd(),'marker.txt')) else 'v1'\n"
            "a=req.get('action')\n"
            "if a=='setup':\n"
            "    print(json.dumps({'ok':True}))\n"
            "elif a=='search' and req.get('query')=='quota':\n"
            "    print(json.dumps({'ok':False,'error':'quota','message':'Daily limit reached.'}))\n"
            "elif a=='search':\n"
            "    print(json.dumps({'ok':True,'results':["
            "{'id':'42','name':marker+' Movie "
            "2020.srt','language':req.get('language'),'downloads':1234,'trusted':True,'hd':True},"
            "{'id':'','name':'bad row'},"
            "{'name':'no id'}]}))\n"
            "elif a=='download' and req.get('id')=='42':\n"
            "    print(json.dumps({'ok':True,'name':'../evil.srt','text':'1\\n00:00:01,000 --> 00:00:02,500\\nHello "
            "from '+marker+'\\n'}))\n"
            "elif a=='download':\n"
            "    print(json.dumps({'ok':True,'name':'x.srt','text':'not subtitles'}))\n"
            "else:\n"
            "    print(json.dumps({'ok':False,'error':'bad','message':'Unknown action.'}))\n";
        QVERIFY(writeFile(pluginDir + QStringLiteral("/main.py"), mainPy));
        plugins->refresh();
        plugins->setEnabled(QStringLiteral("test.subsearch"), true);
        QVERIFY(plugins->subtitleSearchAvailable());

        SubtitleSearchClient client;
        QCOMPARE(client.providerName(), QStringLiteral("Fixture Subtitles"));
        client.search(QStringLiteral("Movie 2020"), QStringLiteral("en"));
        QTRY_VERIFY_WITH_TIMEOUT(!client.searching() && client.results().size() == 1, 15000);
        const QVariantMap row = client.results().first().toMap();
        QCOMPARE(row.value(QStringLiteral("id")).toString(), QStringLiteral("42"));
        QVERIFY(row.value(QStringLiteral("name")).toString().startsWith(QStringLiteral("v1 ")));
        QCOMPARE(row.value(QStringLiteral("downloads")).toLongLong(), 1234LL);
        QVERIFY(row.value(QStringLiteral("trusted")).toBool());
        QFile requestFile(pluginDir + QStringLiteral("/request.json"));
        QVERIFY(requestFile.open(QIODevice::ReadOnly));
        const QJsonObject sent = QJsonDocument::fromJson(requestFile.readAll()).object();
        QCOMPARE(sent.value(QStringLiteral("action")).toString(), QStringLiteral("search"));
        QVERIFY(sent.value(QStringLiteral("settings")).isObject());

        // Plain add-on failure (quota/key) reaches the dialog as-is.
        client.search(QStringLiteral("quota"), QStringLiteral("en"));
        QTRY_VERIFY_WITH_TIMEOUT(!client.searching() && !client.errorText().isEmpty(), 15000);
        QCOMPARE(client.errorText(), QStringLiteral("Daily limit reached."));

        QSignalSpy ready(&client, &SubtitleSearchClient::subtitleReady);
        client.download(QStringLiteral("42"), QStringLiteral("Movie 2020.srt"));
        QTRY_VERIFY_WITH_TIMEOUT(ready.size() == 1, 15000);
        QCOMPARE(ready.first().at(0).toString(), QStringLiteral("evil.srt"));
        QVERIFY(ready.first().at(1).toString().contains(QStringLiteral("Hello from v1")));

        // Downloaded text that is not subtitles is refused by core.
        client.download(QStringLiteral("99"), QStringLiteral("x.srt"));
        QTRY_VERIFY_WITH_TIMEOUT(!client.downloading() && !client.errorText().isEmpty(), 15000);
        QCOMPARE(ready.size(), 1);

        // Updated add-on (v2) is used for the next search, no restart.
        QVERIFY(writeManifest(QStringLiteral("2.0.0")));
        QVERIFY(writeFile(pluginDir + QStringLiteral("/marker.txt"), QByteArray("v2")));
        plugins->refresh();
        client.search(QStringLiteral("Movie 2020"), QStringLiteral("bn"));
        QTRY_VERIFY_WITH_TIMEOUT(!client.searching() && client.results().size() == 1, 15000);
        QVERIFY(client.results()
                    .first()
                    .toMap()
                    .value(QStringLiteral("name"))
                    .toString()
                    .startsWith(QStringLiteral("v2 ")));

        // Disabled: feature gone, search fails plainly, no fallback.
        plugins->setEnabled(QStringLiteral("test.subsearch"), false);
        QVERIFY(!plugins->subtitleSearchAvailable());
        QVERIFY(client.providerName().isEmpty());
        QVERIFY(client.results().isEmpty());
        client.search(QStringLiteral("Movie 2020"), QStringLiteral("en"));
        QVERIFY(!client.errorText().isEmpty());
        plugins->setEnabled(QStringLiteral("test.subsearch"), true);
        plugins->removePlugin(QStringLiteral("test.subsearch"));
        QVERIFY(!plugins->subtitleSearchAvailable());
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        plugins->refresh();
    }

    void voiceLanguageMatch()
    {
        QVERIFY(Plugins::languageMatches({QStringLiteral("en")}, QStringLiteral("en-US")));
        QVERIFY(Plugins::languageMatches({QStringLiteral("pt-BR")}, QStringLiteral("pt")));
        const QStringList esEn{QStringLiteral("es"), QStringLiteral("en")};
        QVERIFY(Plugins::languageMatches(esEn, QStringLiteral("es-MX")));
        QVERIFY(!Plugins::languageMatches({QStringLiteral("en")}, QStringLiteral("es")));
        QVERIFY(!Plugins::languageMatches({QStringLiteral("en")}, QString()));
        // No languages named (or "*") claims every language.
        QVERIFY(Plugins::languageMatches({}, QStringLiteral("fr")));
        QVERIFY(Plugins::languageMatches({QStringLiteral("*")}, QStringLiteral("fr")));
        QVERIFY(Plugins::kSpeakTimeoutMs > 0 && Plugins::kSpeakTimeoutMs < Plugins::kResolveTimeoutMs);
    }

    // Voice plugins claim no hosts; the one naming the language wins over a
    // claim-everything voice, a disabled voice is skipped, and speak sends
    // exactly {"action":"speak","text":...,"lang":base}.
    void voicePluginMatchAndSpeak()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Voice plugin speak needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const auto writePlugin = [&](const QString &id, const QByteArray &manifest, const QByteArray &mainPy) {
            const QString pluginDir = dir.filePath(id);
            QVERIFY(QDir().mkpath(pluginDir));
            QVERIFY(writeFile(pluginDir + QStringLiteral("/plugin.json"), manifest));
            QVERIFY(writeFile(pluginDir + QStringLiteral("/main.py"), mainPy));
        };
        writePlugin(QStringLiteral("a.generic"),
                    R"({"id":"a.generic","name":"Any Voice","version":"1.0.0","apiVersion":1,"type":"voice",)"
                    R"("hosts":[],"entry":{"type":"python","file":"main.py"}})",
                    "import json,sys\njson.load(sys.stdin)\nprint(json.dumps({'ok':True}))\n");
        writePlugin(QStringLiteral("z.spanish"),
                    R"({"id":"z.spanish","name":"Spanish Voice","version":"1.0.0","apiVersion":1,"type":"voice",)"
                    R"("hosts":[],"languages":["es"],"entry":{"type":"python","file":"main.py"}})",
                    "import json,os,sys\n"
                    "req=json.load(sys.stdin)\n"
                    "open(os.path.join(os.getcwd(),'request.json'),'w').write(json.dumps(req))\n"
                    "print(json.dumps({'ok':True}))\n");
        // A source plugin is never a voice, whatever it claims.
        writePlugin(QStringLiteral("m.source"),
                    R"({"id":"m.source","name":"Site","version":"1.0.0","apiVersion":1,"hosts":["example.com"],)"
                    R"("languages":["es"],"entry":{"type":"python","file":"main.py"}})",
                    "import json,sys\njson.load(sys.stdin)\nprint(json.dumps({'ok':True}))\n");

        Plugins plugins(nullptr);
        const Plugins::Plugin *spanish = plugins.voicePluginFor(QStringLiteral("es-MX"));
        QVERIFY(spanish);
        QCOMPARE(spanish->id, QStringLiteral("z.spanish"));
        QCOMPARE(spanish->languages, QStringList{QStringLiteral("es")});
        const Plugins::Plugin *french = plugins.voicePluginFor(QStringLiteral("fr"));
        QVERIFY(french);
        QCOMPARE(french->id, QStringLiteral("a.generic"));

        bool done = false;
        bool spoken = false;
        plugins.speak(*spanish, QStringLiteral("hola"), QStringLiteral("es-MX"), [&](bool ok, const QString &) {
            spoken = ok;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(spoken);
        QFile request(dir.filePath(QStringLiteral("z.spanish/request.json")));
        QVERIFY(request.open(QIODevice::ReadOnly));
        const QJsonObject sent = QJsonDocument::fromJson(request.readAll()).object();
        QCOMPARE(sent.value(QStringLiteral("action")).toString(), QStringLiteral("speak"));
        QCOMPARE(sent.value(QStringLiteral("text")).toString(), QStringLiteral("hola"));
        QCOMPARE(sent.value(QStringLiteral("lang")).toString(), QStringLiteral("es-MX"));

        // An error answer (or no ok) is a failure the caller falls back from.
        QVERIFY(writeFile(dir.filePath(QStringLiteral("z.spanish/main.py")),
                          "import json,sys\njson.load(sys.stdin)\n"
                          "print(json.dumps({'error':'speak','message':'no voice'}))\n"));
        done = spoken = false;
        plugins.speak(*spanish, QStringLiteral("hola"), QStringLiteral("es"), [&](bool ok, const QString &error) {
            spoken = ok;
            done = !error.isEmpty();
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(!spoken);

        // Disabled in Settings: the claim-everything voice takes over.
        plugins.setEnabled(QStringLiteral("z.spanish"), false);
        const Plugins::Plugin *fallback = plugins.voicePluginFor(QStringLiteral("es"));
        QVERIFY(fallback);
        QCOMPARE(fallback->id, QStringLiteral("a.generic"));
        plugins.setEnabled(QStringLiteral("z.spanish"), true);
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // Installing a voice add-on runs setup like a source plugin, and the
    // installed list carries its type and languages for Settings.
    void voicePluginInstallRunsSetup()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Voice plugin setup needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        const QString zipPath = dir.filePath(QStringLiteral("voice.zip"));
        QVERIFY(writeFile(
            zipPath, makeZip({{QStringLiteral("plugin.json"),
                               QByteArray(R"({"id":"test.voice","name":"Test Voice","version":"1.0.0","apiVersion":1,)"
                                          R"("type":"voice","hosts":[],"languages":["en","es"],)"
                                          R"("entry":{"type":"python","file":"main.py"}})")},
                              {QStringLiteral("main.py"),
                               QByteArray("import json,os,sys\n"
                                          "req=json.load(sys.stdin)\n"
                                          "marker=os.path.join(os.path.dirname(os.getcwd()),'voice-actions.txt')\n"
                                          "open(marker,'a').write(req.get('action','')+'\\n')\n"
                                          "print(json.dumps({'ok':True}))\n")}})));
        Plugins plugins(nullptr);
        QVERIFY(plugins.installFromFileForTesting(QUrl::fromLocalFile(zipPath)));
        QVERIFY(plugins.busy());
        QCOMPARE(plugins.status(), QStringLiteral("Setting up Test Voice…"));
        QTRY_VERIFY_WITH_TIMEOUT(!plugins.busy(), 10000);
        QCOMPARE(plugins.status(), QStringLiteral("Installed Test Voice 1.0.0."));
        QFile marker(dir.filePath(QStringLiteral("plugins/voice-actions.txt")));
        QVERIFY(marker.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(marker.readAll()), QStringLiteral("setup\n"));
        QCOMPARE(plugins.plugins().size(), 1);
        const QVariantMap installed = plugins.plugins().first().toMap();
        QCOMPARE(installed.value(QStringLiteral("type")).toString(), QStringLiteral("voice"));
        QCOMPARE(installed.value(QStringLiteral("languages")).toString(), QStringLiteral("en, es"));
        QVERIFY(plugins.voicePluginFor(QStringLiteral("es")));
        QVERIFY(!plugins.voicePluginFor(QStringLiteral("fr")));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // A registry voice entry is kind "plugin" with type "voice"; both the
    // type and its languages pass through so Settings can group it.
    void registryVoiceEntryPassesThrough()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        const QString registryPath = dir.filePath(QStringLiteral("registry.json"));
        const QByteArray registryJson = R"({"plugins":[{"id":"test.voice","name":"Test Voice","help":"Speaks words.",)"
                                        R"("author":"Tester","kind":"plugin","type":"voice","languages":["en","es"],)"
                                        R"("official":true,"latestUrl":"https://example.com/voice/latest.json"}]})";
        QVERIFY(writeFile(registryPath, registryJson));
        qputenv("LANGPLAYER_REGISTRY_URL", QUrl::fromLocalFile(registryPath).toString().toUtf8());
        Plugins plugins(nullptr);
        plugins.refreshRegistry();
        QTRY_VERIFY_WITH_TIMEOUT(plugins.registryLoaded(), 10000);
        QCOMPARE(plugins.registry().size(), 1);
        const QVariantMap entry = plugins.registry().first().toMap();
        QCOMPARE(entry.value(QStringLiteral("kind")).toString(), QStringLiteral("plugin"));
        QCOMPARE(entry.value(QStringLiteral("type")).toString(), QStringLiteral("voice"));
        QCOMPARE(entry.value(QStringLiteral("languages")).toString(), QStringLiteral("en, es"));
        qunsetenv("LANGPLAYER_REGISTRY_URL");
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // Translate plugins claim no hosts; the one naming both languages wins
    // over a claim-everything add-on, a disabled one is skipped, and
    // translate sends exactly
    // {"action":"translate","text":...,"source":...,"target":...} and only
    // accepts {"ok":true,"text":...}.
    void translatePluginMatchAndTranslate()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Translate plugin needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const auto writePlugin = [&](const QString &id, const QByteArray &manifest, const QByteArray &mainPy) {
            const QString pluginDir = dir.filePath(id);
            QVERIFY(QDir().mkpath(pluginDir));
            QVERIFY(writeFile(pluginDir + QStringLiteral("/plugin.json"), manifest));
            QVERIFY(writeFile(pluginDir + QStringLiteral("/main.py"), mainPy));
        };
        writePlugin(QStringLiteral("a.generic"),
                    R"({"id":"a.generic","name":"Any Translator","version":"1.0.0","apiVersion":1,)"
                    R"("type":"translate","hosts":[],"entry":{"type":"python","file":"main.py"}})",
                    "import json,sys\njson.load(sys.stdin)\nprint(json.dumps({'ok':True,'text':'generic'}))\n");
        writePlugin(QStringLiteral("z.spanish"),
                    R"({"id":"z.spanish","name":"Spanish Translator","version":"1.0.0","apiVersion":1,)"
                    R"("type":"translate","hosts":[],"languages":["en","es"],)"
                    R"("entry":{"type":"python","file":"main.py"}})",
                    "import json,os,sys\n"
                    "req=json.load(sys.stdin)\n"
                    "open(os.path.join(os.getcwd(),'request.json'),'w').write(json.dumps(req))\n"
                    "print(json.dumps({'ok':True,'text':'hola'}))\n");
        // A voice plugin is never a translator, whatever it claims.
        writePlugin(QStringLiteral("m.voice"),
                    R"({"id":"m.voice","name":"Voice","version":"1.0.0","apiVersion":1,"type":"voice",)"
                    R"("hosts":[],"languages":["en","es"],"entry":{"type":"python","file":"main.py"}})",
                    "import json,sys\njson.load(sys.stdin)\nprint(json.dumps({'ok':True,'text':'voice'}))\n");

        Plugins plugins(nullptr);
        const Plugins::Plugin *spanish = plugins.translatePluginFor(QStringLiteral("en"), QStringLiteral("es-MX"));
        QVERIFY(spanish);
        QCOMPARE(spanish->id, QStringLiteral("z.spanish"));
        const Plugins::Plugin *french = plugins.translatePluginFor(QStringLiteral("en"), QStringLiteral("fr"));
        QVERIFY(french);
        QCOMPARE(french->id, QStringLiteral("a.generic"));
        QVERIFY(Plugins::kTranslateTimeoutMs > 0 && Plugins::kTranslateTimeoutMs < Plugins::kResolveTimeoutMs);

        bool done = false;
        QString translated;
        QString error;
        plugins.translate(*spanish, QStringLiteral("hello"), QStringLiteral("en"), QStringLiteral("es"),
                          [&](const QString &text, const QString &err) {
                              translated = text;
                              error = err;
                              done = true;
                          });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(translated, QStringLiteral("hola"));
        QFile request(dir.filePath(QStringLiteral("z.spanish/request.json")));
        QVERIFY(request.open(QIODevice::ReadOnly));
        const QJsonObject sent = QJsonDocument::fromJson(request.readAll()).object();
        QCOMPARE(sent.value(QStringLiteral("action")).toString(), QStringLiteral("translate"));
        QCOMPARE(sent.value(QStringLiteral("text")).toString(), QStringLiteral("hello"));
        QCOMPARE(sent.value(QStringLiteral("source")).toString(), QStringLiteral("en"));
        QCOMPARE(sent.value(QStringLiteral("target")).toString(), QStringLiteral("es"));

        // An error answer, and ok with no text, are failures the caller
        // falls back from -- never an empty translation on screen.
        for (const QByteArray &mainPy :
             {QByteArray("import json,sys\njson.load(sys.stdin)\n"
                         "print(json.dumps({'error':'translate','message':'no provider'}))\n"),
              QByteArray("import json,sys\njson.load(sys.stdin)\nprint(json.dumps({'ok':True,'text':'  '}))\n")}) {
            QVERIFY(writeFile(dir.filePath(QStringLiteral("z.spanish/main.py")), mainPy));
            done = false;
            translated.clear();
            error.clear();
            plugins.translate(*spanish, QStringLiteral("hello"), QStringLiteral("en"), QStringLiteral("es"),
                              [&](const QString &text, const QString &err) {
                                  translated = text;
                                  error = err;
                                  done = true;
                              });
            QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
            QVERIFY(translated.isEmpty());
            QVERIFY(!error.isEmpty());
        }

        // Disabled in Settings: the claim-everything add-on takes over.
        plugins.setEnabled(QStringLiteral("z.spanish"), false);
        const Plugins::Plugin *fallback = plugins.translatePluginFor(QStringLiteral("en"), QStringLiteral("es"));
        QVERIFY(fallback);
        QCOMPARE(fallback->id, QStringLiteral("a.generic"));
        plugins.setEnabled(QStringLiteral("z.spanish"), true);
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // Installing a translate add-on runs setup like a voice add-on, the
    // installed list carries its type and languages for Settings, and the
    // translation service uses it first and caches the result as an
    // already-shown translation.
    void translatePluginInstallAndServiceFirst()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Translate plugin setup needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        const QString zipPath = dir.filePath(QStringLiteral("translate.zip"));
        QVERIFY(writeFile(
            zipPath, makeZip({{QStringLiteral("plugin.json"),
                               QByteArray(R"({"id":"test.translate","name":"Test Translator","version":"1.0.0",)"
                                          R"("apiVersion":1,"type":"translate","hosts":[],"languages":["en","bn"],)"
                                          R"("entry":{"type":"python","file":"main.py"}})")},
                              {QStringLiteral("main.py"),
                               QByteArray("import json,os,sys\n"
                                          "req=json.load(sys.stdin)\n"
                                          "marker=os.path.join(os.path.dirname(os.getcwd()),'translate-actions.txt')\n"
                                          "open(marker,'a').write(req.get('action','')+'\\n')\n"
                                          "if req.get('action')=='translate':\n"
                                          "    print(json.dumps({'ok':True,'text':'addon:'+req['text']}))\n"
                                          "else:\n"
                                          "    print(json.dumps({'ok':True}))\n")}})));
        Plugins plugins(nullptr);
        QVERIFY(plugins.installFromFileForTesting(QUrl::fromLocalFile(zipPath)));
        QVERIFY(plugins.busy());
        QCOMPARE(plugins.status(), QStringLiteral("Setting up Test Translator…"));
        QTRY_VERIFY_WITH_TIMEOUT(!plugins.busy(), 10000);
        QCOMPARE(plugins.status(), QStringLiteral("Installed Test Translator 1.0.0."));
        QCOMPARE(plugins.plugins().size(), 1);
        const QVariantMap installed = plugins.plugins().first().toMap();
        QCOMPARE(installed.value(QStringLiteral("type")).toString(), QStringLiteral("translate"));
        QCOMPARE(installed.value(QStringLiteral("languages")).toString(), QStringLiteral("en, bn"));

        // The service consults the shared Plugins instance.
        Plugins::instance()->refresh();
        TranslationService service;
        bool done = false;
        QStringList results;
        QString error;
        const QString line = QStringLiteral("a line only the add-on knows %1").arg(dir.path());
        const QString line2 = QStringLiteral("second line %1").arg(dir.path());
        service.translateMany({line, line2}, QStringLiteral("en"), QStringLiteral("bn"), &service,
                              [&](const QStringList &texts, const QString &err) {
                                  results = texts;
                                  error = err;
                                  done = true;
                              });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(results, QStringList({QStringLiteral("addon:") + line, QStringLiteral("addon:") + line2}));
        // Already shown: usable offline / when saving, no new request.
        QCOMPARE(service.cachedTranslation(line, QStringLiteral("en"), QStringLiteral("bn")),
                 QStringLiteral("addon:") + line);
        QFile marker(dir.filePath(QStringLiteral("plugins/translate-actions.txt")));
        QVERIFY(marker.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(marker.readAll()), QStringLiteral("setup\ntranslate\ntranslate\n"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    // Issue #167: a batch-capable translate add-on gets up to 10 lines
    // in one run; a mismatched batch answer falls back to one by one.
    void batchTranslatePluginOneRunAndFallback()
    {
        // Validation: exact count/order, non-empty, capped.
        QCOMPARE(Plugins::validatedBatchTranslations(
                     QJsonObject{{QStringLiteral("ok"), true},
                                 {QStringLiteral("texts"), QJsonArray{QStringLiteral("a"), QStringLiteral("b")}}},
                     2),
                 QStringList({QStringLiteral("a"), QStringLiteral("b")}));
        QVERIFY(
            Plugins::validatedBatchTranslations(
                QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("texts"), QJsonArray{QStringLiteral("a")}}},
                2)
                .isEmpty());
        QVERIFY(Plugins::validatedBatchTranslations(
                    QJsonObject{{QStringLiteral("ok"), true},
                                {QStringLiteral("texts"), QJsonArray{QStringLiteral("a"), QStringLiteral(" ")}}},
                    2)
                    .isEmpty());

        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Translate plugin setup needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        const QString zipPath = dir.filePath(QStringLiteral("batch-translate.zip"));
        QVERIFY(writeFile(
            zipPath, makeZip({{QStringLiteral("plugin.json"),
                               QByteArray(R"({"id":"test.batch","name":"Batch Translator","version":"1.0.0",)"
                                          R"("apiVersion":1,"type":"translate","hosts":[],"languages":["en","bn"],)"
                                          R"("batchTranslate":true,"entry":{"type":"python","file":"main.py"}})")},
                              {QStringLiteral("main.py"),
                               QByteArray("import json,os,sys\n"
                                          "req=json.load(sys.stdin)\n"
                                          "marker=os.path.join(os.path.dirname(os.getcwd()),'batch-actions.txt')\n"
                                          "open(marker,'a').write(req.get('action','')+'\\n')\n"
                                          "if req.get('action')=='translateMany':\n"
                                          "    texts=req['texts']\n"
                                          "    if any('mismatch' in t for t in texts):\n"
                                          "        print(json.dumps({'ok':True,'texts':['only one']}))\n"
                                          "    else:\n"
                                          "        print(json.dumps({'ok':True,'texts':['batch:'+t for t in texts]}))\n"
                                          "elif req.get('action')=='translate':\n"
                                          "    print(json.dumps({'ok':True,'text':'single:'+req['text']}))\n"
                                          "else:\n"
                                          "    print(json.dumps({'ok':True}))\n")}})));
        Plugins::instance()->refresh();
        QVERIFY(Plugins::instance()->installFromFileForTesting(QUrl::fromLocalFile(zipPath)));
        QTRY_VERIFY_WITH_TIMEOUT(!Plugins::instance()->busy(), 10000);

        TranslationService service;
        const auto run = [&](const QStringList &lines) {
            bool done = false;
            QStringList results;
            QString error;
            service.translateMany(lines, QStringLiteral("en"), QStringLiteral("bn"), &service,
                                  [&](const QStringList &texts, const QString &err) {
                                      results = texts;
                                      error = err;
                                      done = true;
                                  });
            if (!QTest::qWaitFor([&] { return done; }, 10000))
                return QStringList{QStringLiteral("<timeout>")};
            if (!error.isEmpty())
                return QStringList{QStringLiteral("<error>") + error};
            return results;
        };
        const QString a = QStringLiteral("batch alpha %1").arg(dir.path());
        const QString b = QStringLiteral("batch beta %1").arg(dir.path());
        QCOMPARE(run({a, b}), QStringList({QStringLiteral("batch:") + a, QStringLiteral("batch:") + b}));
        const QString c = QStringLiteral("mismatch gamma %1").arg(dir.path());
        const QString d = QStringLiteral("mismatch delta %1").arg(dir.path());
        QCOMPARE(run({c, d}), QStringList({QStringLiteral("single:") + c, QStringLiteral("single:") + d}));
        QFile marker(dir.filePath(QStringLiteral("plugins/batch-actions.txt")));
        QVERIFY(marker.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(marker.readAll()),
                 QStringLiteral("setup\ntranslateMany\ntranslateMany\ntranslate\ntranslate\n"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    // Issue #175: with a sequential (old) add-on, lookahead lines are
    // reported as each arrives, and a clicked word jumps ahead of the
    // queued lookahead lines instead of waiting for the whole batch.
    void translatedLinesArrivePerLineAndClickedWordFirst()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Translate plugin setup needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        const QString zipPath = dir.filePath(QStringLiteral("slow-translate.zip"));
        QVERIFY(writeFile(
            zipPath, makeZip({{QStringLiteral("plugin.json"),
                               QByteArray(R"({"id":"test.slow","name":"Slow Translator","version":"1.0.0",)"
                                          R"("apiVersion":1,"type":"translate","hosts":[],"languages":["en","bn"],)"
                                          R"("entry":{"type":"python","file":"main.py"}})")},
                              {QStringLiteral("main.py"),
                               QByteArray("import json,os,sys,time\n"
                                          "req=json.load(sys.stdin)\n"
                                          "if req.get('action')=='translate':\n"
                                          "    log=os.path.join(os.path.dirname(os.getcwd()),'slow-order.txt')\n"
                                          "    f=open(log,'a');f.write(req['text']+'\\n');f.close()\n"
                                          "    time.sleep(0.12)\n"
                                          "    print(json.dumps({'ok':True,'text':'bn:'+req['text']}))\n"
                                          "else:\n"
                                          "    print(json.dumps({'ok':True}))\n")}})));
        Plugins::instance()->refresh();
        QVERIFY(Plugins::instance()->installFromFileForTesting(QUrl::fromLocalFile(zipPath)));
        QTRY_VERIFY_WITH_TIMEOUT(!Plugins::instance()->busy(), 10000);

        TranslationService service;
        const QString tag = dir.path();
        QStringList lines;
        for (int i = 0; i < 5; ++i)
            lines << QStringLiteral("slow line %1 %2").arg(i).arg(tag);
        QList<QStringList> progress;
        bool manyDone = false;
        bool wordDone = false;
        bool wordBeforeMany = false;
        QStringList results;
        service.translateMany(
            lines, QStringLiteral("en"), QStringLiteral("bn"), &service,
            [&](const QStringList &texts, const QString &error) {
                QVERIFY(error.isEmpty());
                results = texts;
                manyDone = true;
            },
            [&](const QStringList &texts, const QString &) { progress << texts; });
        // Clicked word while the first lookahead line is still running.
        service.translate(
            QStringLiteral("clicked %1").arg(tag), QStringLiteral("en"), QStringLiteral("bn"), &service,
            [&](const QString &text, const QString &error) {
                QVERIFY(error.isEmpty());
                QCOMPARE(text, QStringLiteral("bn:clicked ") + tag);
                wordDone = true;
                wordBeforeMany = !manyDone;
            },
            true);
        QTRY_VERIFY_WITH_TIMEOUT(manyDone && wordDone, 15000);
        QVERIFY(wordBeforeMany);
        QCOMPARE(results.size(), 5);
        for (int i = 0; i < 5; ++i)
            QCOMPARE(results.at(i), QStringLiteral("bn:") + lines.at(i));
        // Per-line progress: first report has only line 0, later ones fill in.
        QVERIFY(progress.size() >= 5);
        QCOMPARE(progress.first().size(), 5);
        QCOMPARE(progress.first().at(0), QStringLiteral("bn:") + lines.at(0));
        QVERIFY(progress.first().at(1).isEmpty());
        QCOMPARE(progress.last(), results);
        // Add-on order: line 0, clicked word, then the rest of lookahead.
        QFile log(dir.filePath(QStringLiteral("plugins/slow-order.txt")));
        QVERIFY(log.open(QIODevice::ReadOnly));
        const QStringList order = QString::fromUtf8(log.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        QCOMPARE(order.size(), 6);
        QCOMPARE(order.at(0), lines.at(0));
        QCOMPARE(order.at(1), QStringLiteral("clicked ") + tag);
        QCOMPARE(order.at(2), lines.at(1));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    // Issues #130/#131: translation and Context are add-on only. No
    // add-on gives a plain install message (no built-in fallback), an
    // updated add-on is used for new lines/words without restarting
    // (same service instance throughout), and disabled, removed, or
    // broken add-ons give plain messages. Already-cached lines may stay
    // as first shown, even after the add-on is removed.
    void translationAndContextAddonOnlyUseUpdatedAddon()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Translate plugin setup needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        Plugins *plugins = Plugins::instance();
        plugins->refresh();
        QCOMPARE(plugins->plugins().size(), 0);

        AppSettings *settings = AppSettings::instance();
        const bool oldOffline = settings->offlineDictionary();
        settings->setOfflineDictionary(false);

        TranslationService service;
        const auto translateOne = [&](const QString &line) {
            bool done = false;
            QStringList results;
            QString error;
            service.translateMany({line}, QStringLiteral("en"), QStringLiteral("bn"), &service,
                                  [&](const QStringList &texts, const QString &err) {
                                      results = texts;
                                      error = err;
                                      done = true;
                                  });
            if (!QTest::qWaitFor([&] { return done; }, 15000))
                return QStringLiteral("<timeout>");
            if (!error.isEmpty())
                return QStringLiteral("<error:") + error + QStringLiteral(">");
            return results.value(0);
        };
        const auto installZip = [&](const QString &fileName, const QByteArray &manifest, const QByteArray &mainPy) {
            const QString zipPath = dir.filePath(fileName);
            if (!writeFile(zipPath,
                           makeZip({{QStringLiteral("plugin.json"), manifest}, {QStringLiteral("main.py"), mainPy}})))
                return false;
            if (!plugins->installFromFileForTesting(QUrl::fromLocalFile(zipPath)))
                return false;
            return QTest::qWaitFor([&] { return !plugins->busy(); }, 15000);
        };
        const auto translateManifest = [](const QString &version) {
            return QStringLiteral(R"({"id":"test.cascade","name":"Cascade Translator","version":"%1",)"
                                  R"("apiVersion":1,"type":"translate","hosts":[],"languages":["en","bn"],)"
                                  R"("entry":{"type":"python","file":"main.py"}})")
                .arg(version)
                .toUtf8();
        };
        const auto translateMain = [](const QString &marker) {
            return QStringLiteral("import json,os,sys\n"
                                  "req=json.load(sys.stdin)\n"
                                  "marker=os.path.join(os.path.dirname(os.getcwd()),'cascade-actions.txt')\n"
                                  "open(marker,'a').write('%1:'+req.get('action','')+'\\n')\n"
                                  "if req.get('action')=='translate':\n"
                                  "    print(json.dumps({'ok':True,'text':'%1:'+req['text']}))\n"
                                  "else:\n"
                                  "    print(json.dumps({'ok':True}))\n")
                .arg(marker)
                .toUtf8();
        };
        const QString tag = dir.path();
        const QString line1 = QStringLiteral("cascade one ") + tag;
        const QString line2 = QStringLiteral("cascade two ") + tag;
        const QString line3 = QStringLiteral("cascade three ") + tag;
        const QString line4 = QStringLiteral("cascade four ") + tag;
        const QString line5 = QStringLiteral("cascade five ") + tag;
        const QString line6 = QStringLiteral("cascade six ") + tag;

        const QString installMessage =
            QStringLiteral("<error:Install a translation add-on in Settings → Add-ons to translate new lines.>");
        // 1. No add-on: plain install message, no built-in fallback.
        QCOMPARE(translateOne(line1), installMessage);

        // 2. Install v1: next uncached line uses the add-on.
        QVERIFY(installZip(QStringLiteral("cascade-v1.zip"), translateManifest(QStringLiteral("1.0.0")),
                           translateMain(QStringLiteral("v1"))));
        QCOMPARE(plugins->status(), QStringLiteral("Installed Cascade Translator 1.0.0."));
        QCOMPARE(plugins->plugins().first().toMap().value(QStringLiteral("version")).toString(),
                 QStringLiteral("1.0.0"));
        QCOMPARE(translateOne(line2), QStringLiteral("v1:") + line2);

        // 3. Update to v2 in the same app instance: setup runs, version
        // shows, new line uses v2; the already-cached line stays v1.
        QVERIFY(installZip(QStringLiteral("cascade-v2.zip"), translateManifest(QStringLiteral("2.0.0")),
                           translateMain(QStringLiteral("v2"))));
        QCOMPARE(plugins->status(), QStringLiteral("Installed Cascade Translator 2.0.0."));
        QCOMPARE(plugins->plugins().first().toMap().value(QStringLiteral("version")).toString(),
                 QStringLiteral("2.0.0"));
        QCOMPARE(translateOne(line3), QStringLiteral("v2:") + line3);
        QCOMPARE(translateOne(line2), QStringLiteral("v1:") + line2); // cached, stated plainly

        // 4. Disabled, then removed: plain install message, no stuck
        // line, and the already-cached line still shows.
        plugins->setEnabled(QStringLiteral("test.cascade"), false);
        QCOMPARE(translateOne(line4), installMessage);
        plugins->setEnabled(QStringLiteral("test.cascade"), true);
        plugins->removePlugin(QStringLiteral("test.cascade"));
        QCOMPARE(plugins->plugins().size(), 0);
        QCOMPARE(translateOne(line5), installMessage);
        QCOMPARE(translateOne(line2), QStringLiteral("v1:") + line2); // cached

        // 5. Broken add-on: setup ok, translate fails, plain message.
        QVERIFY(installZip(QStringLiteral("cascade-v3.zip"), translateManifest(QStringLiteral("3.0.0")),
                           QByteArray("import json,sys\n"
                                      "req=json.load(sys.stdin)\n"
                                      "if req.get('action')=='translate':\n"
                                      "    print(json.dumps({'error':'translate','message':'broken'}))\n"
                                      "else:\n"
                                      "    print(json.dumps({'ok':True}))\n")));
        QCOMPARE(translateOne(line6),
                 QStringLiteral("<error:The translation add-on could not translate that. Check it in "
                                "Settings → Add-ons, or try again.>"));
        plugins->removePlugin(QStringLiteral("test.cascade"));

        QFile marker(dir.filePath(QStringLiteral("plugins/cascade-actions.txt")));
        QVERIFY(marker.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(marker.readAll()),
                 QStringLiteral("v1:setup\nv1:translate\nv2:setup\nv2:translate\n"));

        // Context AI add-on only: install message, add-on v1, updated
        // v2, disabled/removed/broken plain messages, no restarting.
        ContextAi context;
        const auto explainOne = [&](const QString &word) {
            context.explain(word, {QStringLiteral("line with ") + word}, QStringLiteral("en"), QStringLiteral("bn"));
            if (!QTest::qWaitFor([&] { return !context.busy(); }, 15000))
                return QStringLiteral("<timeout>");
            return context.error().isEmpty() ? context.text() : QStringLiteral("<error:") + context.error() + u'>';
        };
        QCOMPARE(explainOne(QStringLiteral("alpha")),
                 QStringLiteral("<error:Install a word help add-on in Settings → Add-ons for word help.>"));
        const auto contextManifest = [](const QString &version) {
            return QStringLiteral(
                       R"({"id":"test.context","name":"Cascade Context","version":"%1",)"
                       R"("apiVersion":1,"type":"context","hosts":[],"entry":{"type":"python","file":"main.py"},)"
                       R"("settings":[{"key":"provider","label":"AI service","type":"choice","default":"gemini",)"
                       R"("options":[{"value":"gemini","label":"Gemini"},{"value":"openai","label":"OpenAI"}]},)"
                       R"({"key":"apiKey","label":"API key","type":"password","default":""},)"
                       R"({"key":"prompt","label":"Prompt","type":"textarea","default":"Explain {word}"},)"
                       R"({"key":"bad key!","label":"Bad","type":"text"},)"
                       R"({"key":"evil","label":"Evil","type":"script"}]})")
                .arg(version)
                .toUtf8();
        };
        const auto contextMain = [](const QString &marker) {
            return QStringLiteral(
                       "import json,sys\n"
                       "req=json.load(sys.stdin)\n"
                       "if req.get('action')=='explain':\n"
                       "    st=req.get('settings',{ })\n"
                       "    print(json.dumps({'ok':True,'text':'%1:'+req['word']+':'+st.get('provider','')+':'+('key' "
                       "if st.get('apiKey') else 'nokey')}))\n"
                       "else:\n"
                       "    print(json.dumps({'ok':True}))\n")
                .arg(marker)
                .toUtf8();
        };
        QVERIFY(installZip(QStringLiteral("context-v1.zip"), contextManifest(QStringLiteral("1.0.0")),
                           contextMain(QStringLiteral("ctxv1"))));
        // Schema validated: bad key/type dropped; defaults applied.
        const QVariantMap ctxInstalled = plugins->plugins().first().toMap();
        QCOMPARE(ctxInstalled.value(QStringLiteral("settings")).toList().size(), 3);
        QCOMPARE(
            ctxInstalled.value(QStringLiteral("settingValues")).toMap().value(QStringLiteral("provider")).toString(),
            QStringLiteral("gemini"));
        QCOMPARE(explainOne(QStringLiteral("bravo")), QStringLiteral("ctxv1:bravo:gemini:nokey"));
        // Generic settings: core stores, masks in UI, passes to add-on.
        plugins->setPluginSetting(QStringLiteral("test.context"), QStringLiteral("provider"), QStringLiteral("openai"));
        plugins->setPluginSetting(QStringLiteral("test.context"), QStringLiteral("apiKey"),
                                  QStringLiteral("fixture-key"));
        QCOMPARE(explainOne(QStringLiteral("bravo2")), QStringLiteral("ctxv1:bravo2:openai:key"));
        QVERIFY(installZip(QStringLiteral("context-v2.zip"), contextManifest(QStringLiteral("2.0.0")),
                           contextMain(QStringLiteral("ctxv2"))));
        QCOMPARE(plugins->plugins().first().toMap().value(QStringLiteral("version")).toString(),
                 QStringLiteral("2.0.0"));
        // Update keeps the add-on's stored settings.
        QCOMPARE(explainOne(QStringLiteral("charlie")), QStringLiteral("ctxv2:charlie:openai:key"));
        plugins->setEnabled(QStringLiteral("test.context"), false);
        QCOMPARE(explainOne(QStringLiteral("delta")),
                 QStringLiteral("<error:Install a word help add-on in Settings → Add-ons for word help.>"));
        plugins->setEnabled(QStringLiteral("test.context"), true);
        plugins->removePlugin(QStringLiteral("test.context"));
        QCOMPARE(explainOne(QStringLiteral("echo")),
                 QStringLiteral("<error:Install a word help add-on in Settings → Add-ons for word help.>"));
        QVERIFY(installZip(QStringLiteral("context-v3.zip"), contextManifest(QStringLiteral("3.0.0")),
                           QByteArray("import json,sys\n"
                                      "req=json.load(sys.stdin)\n"
                                      "if req.get('action')=='explain':\n"
                                      "    print(json.dumps({'error':'explain','message':'broken'}))\n"
                                      "else:\n"
                                      "    print(json.dumps({'ok':True}))\n")));
        QCOMPARE(explainOne(QStringLiteral("foxtrot")),
                 QStringLiteral("<error:The word help add-on could not explain that. Check it in "
                                "Settings → Add-ons, or try again.>"));
        plugins->removePlugin(QStringLiteral("test.context"));
        QSettings().remove(QStringLiteral("pluginSettings/test.context"));

        settings->setOfflineDictionary(oldOffline);
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        plugins->refresh();
    }

    // Issue #132: old AI settings migrate once into the Context add-on's
    // generic settings; core AI keys are removed and add-on settings
    // (which can hold secrets) never travel in a backup export.
    void aiSettingsMigrateToContextAddonSettings()
    {
        QSettings store;
        const QVariant oldProvider = store.value(QStringLiteral("pluginSettings/context-ai/provider"));
        const QVariant oldKey = store.value(QStringLiteral("pluginSettings/context-ai/apiKey"));
        store.remove(QStringLiteral("pluginSettings/context-ai"));
        store.setValue(QStringLiteral("ai/list"),
                       QStringLiteral("[{\"id\":\"a1\",\"name\":\"Mine\",\"type\":\"anthropic\","
                                      "\"apiKey\":\"migrated-key\",\"baseUrl\":\"\",\"model\":\"m1\"}]"));
        store.setValue(QStringLiteral("contextAi/provider"), QStringLiteral("api:a1"));
        store.setValue(QStringLiteral("contextAi/prompt"), QStringLiteral("Explain {word} please"));
        AppSettings *settings = AppSettings::instance();
        settings->importJson(QJsonObject{}); // runs migration
        QCOMPARE(store.value(QStringLiteral("pluginSettings/context-ai/provider")).toString(),
                 QStringLiteral("anthropic"));
        // The key goes to the keychain when available (#188), else
        // the plain settings fallback; either way it reads back here
        // and never travels in the export below.
        QCOMPARE(SecretStore::instance()->read(QStringLiteral("plugin/context-ai/apiKey"),
                                               QStringLiteral("pluginSettings/context-ai/apiKey")),
                 QStringLiteral("migrated-key"));
        QCOMPARE(store.value(QStringLiteral("pluginSettings/context-ai/model")).toString(), QStringLiteral("m1"));
        QCOMPARE(store.value(QStringLiteral("pluginSettings/context-ai/prompt")).toString(),
                 QStringLiteral("Explain {word} please"));
        QVERIFY(!store.contains(QStringLiteral("ai/list")));
        QVERIFY(!store.contains(QStringLiteral("contextAi/provider")));
        const QJsonObject exported = settings->exportJson();
        for (auto it = exported.begin(); it != exported.end(); ++it)
            QVERIFY2(!it.key().startsWith(QStringLiteral("pluginSettings/")), qPrintable(it.key()));
        SecretStore::instance()->remove(QStringLiteral("plugin/context-ai/apiKey"),
                                        QStringLiteral("pluginSettings/context-ai/apiKey"));
        store.remove(QStringLiteral("pluginSettings/context-ai"));
        if (oldProvider.isValid())
            store.setValue(QStringLiteral("pluginSettings/context-ai/provider"), oldProvider);
        if (oldKey.isValid())
            store.setValue(QStringLiteral("pluginSettings/context-ai/apiKey"), oldKey);
    }

    // A registry translate entry is kind "plugin" with type "translate";
    // both the type and its languages pass through so Settings can group it
    // under Translation.
    void registryTranslateEntryPassesThrough()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        const QString registryPath = dir.filePath(QStringLiteral("registry.json"));
        const QByteArray registryJson =
            R"({"plugins":[{"id":"test.translate","name":"Test Translator","help":"Translates lines.",)"
            R"("author":"Tester","kind":"plugin","type":"translate","languages":["en","bn"],)"
            R"("official":true,"latestUrl":"https://example.com/translate/latest.json"}]})";
        QVERIFY(writeFile(registryPath, registryJson));
        qputenv("LANGPLAYER_REGISTRY_URL", QUrl::fromLocalFile(registryPath).toString().toUtf8());
        Plugins plugins(nullptr);
        plugins.refreshRegistry();
        QTRY_VERIFY_WITH_TIMEOUT(plugins.registryLoaded(), 10000);
        QCOMPARE(plugins.registry().size(), 1);
        const QVariantMap entry = plugins.registry().first().toMap();
        QCOMPARE(entry.value(QStringLiteral("kind")).toString(), QStringLiteral("plugin"));
        QCOMPARE(entry.value(QStringLiteral("type")).toString(), QStringLiteral("translate"));
        QCOMPARE(entry.value(QStringLiteral("languages")).toString(), QStringLiteral("en, bn"));
        qunsetenv("LANGPLAYER_REGISTRY_URL");
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    void contextPluginMatchAndExplain()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Context plugin needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.path().toUtf8());
        const QString pluginDir = dir.filePath(QStringLiteral("ctx"));
        QVERIFY(QDir().mkpath(pluginDir));
        QVERIFY(writeFile(
            pluginDir + QStringLiteral("/plugin.json"),
            R"({"id":"ctx","name":"Context","version":"1.0.0","apiVersion":1,"type":"context","hosts":[],"entry":{"type":"python","file":"main.py"}})"));
        QVERIFY(writeFile(pluginDir + QStringLiteral("/main.py"),
                          "import json,sys\nreq=json.load(sys.stdin)\nprint(json.dumps({'ok':True,'text':'explains "
                          "'+req['word']}))\n"));
        Plugins plugins(nullptr);
        const Plugins::Plugin *ctx = plugins.contextPlugin();
        QVERIFY(ctx);
        bool done = false;
        QString text;
        plugins.explain(*ctx,
                        QJsonObject{{QStringLiteral("action"), QStringLiteral("explain")},
                                    {QStringLiteral("word"), QStringLiteral("hola")}},
                        [&](const QString &t, const QString &) {
                            text = t;
                            done = true;
                        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QCOMPARE(text, QStringLiteral("explains hola"));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    void activeCueFollowsTime()
    {
        Session s;
        s.setCuesForTesting(sampleCues());
        QSignalSpy active(&s, &Session::activeCueChanged);
        QVERIFY(s.hasMedia());
        QCOMPARE(s.cues()->count(), 4);
        QCOMPARE(s.subtitleKey(), QStringLiteral("file:0"));

        s.updateTime(0.5);
        QCOMPARE(s.activeIndex(), -1);
        QCOMPARE(s.activeText(), QString());

        s.updateTime(0.97); // cues turn on slightly early
        QCOMPARE(s.activeIndex(), 0);
        QCOMPARE(s.activeText(), QStringLiteral("Hello there"));
        const int changes = int(active.count());
        QVERIFY(changes >= 1);

        s.updateTime(1.5);
        QCOMPARE(active.count(), changes); // same cue, no signal

        s.updateTime(3.0);
        QCOMPARE(s.activeIndex(), -1);
        s.updateTime(12.2);
        QCOMPARE(s.activeText(), QStringLiteral("Bye"));
    }

    void syncOffset()
    {
        Session s;
        s.setCuesForTesting(sampleCues());
        QSignalSpy osd(&s, &Session::osd);

        s.adjustSync(500); // subtitles later
        QCOMPARE(s.syncOffsetMs(), 500);
        QCOMPARE(osd.count(), 1);
        QVERIFY(osd.first().first().toString().contains(QStringLiteral("0.5")));

        s.updateTime(1.2);
        QCOMPARE(s.activeIndex(), -1);
        s.updateTime(1.6);
        QCOMPARE(s.activeIndex(), 0);

        // The strip and the click target use media time.
        const QVariantList around = s.cuesBetween(0, 5000);
        QCOMPARE(around.size(), 2);
        QCOMPARE(around[0].toMap().value("startMs").toDouble(), 1500.0);
        QCOMPARE(around[1].toMap().value("index").toInt(), 1);
        QCOMPARE(s.cueIndexAt(1200), -1);
        QCOMPARE(s.cueIndexAt(1600), 0);

        QSignalSpy seeks(&s, &Session::seekRequested);
        s.seekToCue(1);
        QCOMPARE(seeks.count(), 1);
        QCOMPARE(seeks.first().first().toDouble(), 4.5);

        s.setSyncOffsetMs(-1000); // subtitles earlier
        s.updateTime(3.1);
        QCOMPARE(s.activeIndex(), 1);
    }

    void studyKeys()
    {
        Session s;
        s.setCuesForTesting(sampleCues());
        QSignalSpy seeks(&s, &Session::seekRequested);

        s.updateTime(4.5);
        QCOMPARE(s.activeIndex(), 1);

        s.stepSubtitle(1); // D
        QCOMPARE(s.activeIndex(), 2);
        QCOMPARE(seeks.last().first().toDouble(), 8.0);

        s.repeatSubtitle(); // S
        QCOMPARE(s.activeIndex(), 2);
        QCOMPARE(seeks.last().first().toDouble(), 8.0);

        s.stepSubtitle(-1); // A
        s.stepSubtitle(-1);
        s.stepSubtitle(-1); // stays on the first
        QCOMPARE(s.activeIndex(), 0);
        QCOMPARE(seeks.last().first().toDouble(), 1.0);

        // Between cues: next is the one after now, previous the one before.
        s.updateTime(10.0);
        QCOMPARE(s.activeIndex(), -1);
        s.stepSubtitle(1);
        QCOMPARE(s.activeIndex(), 3);
        s.updateTime(10.0);
        s.stepSubtitle(-1);
        QCOMPARE(s.activeIndex(), 2);
        s.updateTime(10.0);
        s.repeatSubtitle();
        QCOMPARE(s.activeIndex(), 2);
    }

    void noSubtitles()
    {
        Session s;
        QSignalSpy osd(&s, &Session::osd);
        QSignalSpy seeks(&s, &Session::seekRequested);
        s.stepSubtitle(1);
        QCOMPARE(osd.count(), 1);
        QCOMPARE(seeks.count(), 0);
        QCOMPARE(s.subtitleKey(), QStringLiteral("off"));
    }

    void subtitleOptions()
    {
        Session s;
        s.setCuesForTesting(sampleCues());
        bool foundFile = false;
        bool foundOff = false;
        for (const QVariant &v : s.subtitleOptions()) {
            const QVariantMap m = v.toMap();
            if (m.value("key") == QStringLiteral("file:0")) {
                foundFile = true;
                QVERIFY(m.value("active").toBool());
            }
            foundOff |= m.value("key") == QStringLiteral("off");
        }
        QVERIFY(foundFile);
        QVERIFY(foundOff);

        s.selectSubtitle(QStringLiteral("off"));
        QCOMPARE(s.subtitleKey(), QStringLiteral("off"));
        QCOMPARE(s.cues()->count(), 0);
        s.selectSubtitle(QStringLiteral("file:0"));
        QCOMPARE(s.cues()->count(), 4);
    }

    void cueModel()
    {
        Session s;
        s.setCuesForTesting(sampleCues());
        CueModel *m = s.cues();
        const QHash<int, QByteArray> roles = m->roleNames();
        const int textRole = roles.key("cueText");
        const int timeRole = roles.key("timeLabel");
        QCOMPARE(m->data(m->index(1), textRole).toString(), QStringLiteral("How are you?"));
        QCOMPARE(m->data(m->index(3), timeRole).toString(), QStringLiteral("00:12"));
    }

    // #187: one cue inserted/removed/changed in the middle of a long
    // transcript must touch only that row, not tear down and reinsert
    // every delegate after it.
    void cueModelSmallDiff()
    {
        CueModel model;
        CueList cues;
        for (int i = 0; i < 1500; ++i)
            cues << Cue{i + 1, i * 2000, i * 2000 + 1000, QStringLiteral("Line %1").arg(i)};
        model.setCues(cues);
        QCOMPARE(model.count(), 1500);
        model.setTranslation(1000, QStringLiteral("translated"));

        QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);
        CueList withInsert = cues;
        withInsert.insert(750, Cue{9999, 750 * 2000 - 500, 750 * 2000 - 100, QStringLiteral("Inserted")});
        model.setCues(withInsert);
        QCOMPARE(model.count(), 1501);
        QCOMPARE(removed.count(), 0);
        QCOMPARE(inserted.count(), 1);
        QCOMPARE(inserted.first().at(1).toInt(), 750);
        QCOMPARE(inserted.first().at(2).toInt(), 750);
        // Row index follows the insert: translation still lands on its cue.
        const int translationRole = model.roleNames().key("translation");
        QCOMPARE(model.data(model.index(1000), translationRole).toString(), QStringLiteral("translated"));

        inserted.clear();
        model.setCues(cues); // remove the inserted cue again
        QCOMPARE(model.count(), 1500);
        QCOMPARE(inserted.count(), 0);
        QCOMPARE(removed.count(), 1);
        QCOMPARE(removed.first().at(1).toInt(), 750);
        QCOMPARE(removed.first().at(2).toInt(), 750);

        // One cue's text changes in place: dataChanged for that row only.
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        CueList edited = cues;
        edited[800].text = QStringLiteral("Edited line");
        model.setCues(edited);
        QCOMPARE(model.count(), 1500);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.first().at(0).value<QModelIndex>().row(), 800);
        QCOMPARE(changed.first().at(1).value<QModelIndex>().row(), 800);
        const int textRole = model.roleNames().key("cueText");
        QCOMPARE(model.data(model.index(800), textRole).toString(), QStringLiteral("Edited line"));

        // Appending (cues streaming in) still inserts only the tail.
        inserted.clear();
        removed.clear();
        CueList appended = edited;
        appended << Cue{1501, 1500 * 2000, 1500 * 2000 + 1000, QStringLiteral("Tail")};
        model.setCues(appended);
        QCOMPARE(removed.count(), 0);
        QCOMPARE(inserted.count(), 1);
        QCOMPARE(inserted.first().at(1).toInt(), 1500);
    }

    void words()
    {
        Session s;
        QCOMPARE(s.wordAt(QStringLiteral("¿Qué tal, amigo?"), 1), QStringLiteral("tal"));
        QVERIFY(s.wordHtml(QStringLiteral("hola"), -1, QColor(Qt::white)).contains(QStringLiteral("#ffffff")));
        QCOMPARE(s.formatTime(75.4), QStringLiteral("01:15"));
    }

    void recentTitleAndHistory()
    {
        AppSettings *settings = AppSettings::instance();
        settings->clearRecent();
        const QString url = QStringLiteral("https://www.youtube.com/watch?v=abc123");
        settings->addRecent(url);
        QCOMPARE(settings->recentLabel(url), QStringLiteral("watch"));
        // A source plugin claims the link, then the real title arrives after
        // the video loads and replaces "watch" in history.
        settings->setRecentSource(url, QStringLiteral("TestSite"));
        settings->setRecentTitle(url, QStringLiteral("Big Buck Bunny"));
        QCOMPARE(settings->recentLabel(url), QStringLiteral("Big Buck Bunny"));
        QCOMPARE(settings->recent().first(), url);
        // A dropped local file is recorded by its file name.
        settings->addRecent(QStringLiteral("/movies/Film.mkv"));
        QCOMPARE(settings->recent().first(), QStringLiteral("/movies/Film.mkv"));
        QCOMPARE(settings->recentLabel(QStringLiteral("/movies/Film.mkv")), QStringLiteral("Film.mkv"));
        QCOMPARE(settings->recentSource(url), QStringLiteral("TestSite"));
        QCOMPARE(settings->recentSource(QStringLiteral("https://example.com/movie.mp4")), QStringLiteral("Web"));
        QCOMPARE(settings->recentSource(QStringLiteral("/movies/Film.mkv")), QStringLiteral("Local"));
        // Removing an entry by hand removes its title too.
        settings->removeRecent(url);
        QVERIFY(!settings->recent().contains(url));
        QCOMPARE(settings->recentLabel(url), QStringLiteral("watch"));
        settings->clearRecent();
        QVERIFY(settings->recent().isEmpty());
    }

    void historyKeepsNewest200()
    {
        AppSettings *settings = AppSettings::instance();
        settings->clearRecent();
        for (int i = 0; i < 205; ++i)
            settings->addRecent(QStringLiteral("https://example.com/movie-%1.mp4").arg(i));
        const QStringList recent = settings->recent();
        QCOMPARE(recent.size(), 200);
        QCOMPARE(recent.first(), QStringLiteral("https://example.com/movie-204.mp4"));
        QCOMPARE(recent.last(), QStringLiteral("https://example.com/movie-5.mp4"));
        QVERIFY(!recent.contains(QStringLiteral("https://example.com/movie-4.mp4")));
        // Web files are recorded by file name; a reported title must not replace it.
        QCOMPARE(settings->recentLabel(recent.first()), QStringLiteral("movie-204.mp4"));
        settings->setRecentTitle(recent.first(), QStringLiteral("Some Title"));
        QCOMPARE(settings->recentLabel(recent.first()), QStringLiteral("movie-204.mp4"));
        // Replaying an older entry moves it back to the front.
        settings->addRecent(QStringLiteral("https://example.com/movie-5.mp4"));
        QCOMPARE(settings->recent().first(), QStringLiteral("https://example.com/movie-5.mp4"));
        QCOMPARE(settings->recent().size(), 200);
        settings->clearRecent();
        QVERIFY(settings->recent().isEmpty());
    }

    void autoRepeatCountsThenContinues()
    {
        AppSettings *settings = AppSettings::instance();
        // Only the offered counts stick; anything else falls back to 10.
        settings->setAutoRepeatCount(7);
        QCOMPARE(settings->autoRepeatCount(), 10);
        settings->setAutoRepeatCount(3);

        Session s;
        s.setCuesForTesting(sampleCues());
        QSignalSpy seeks(&s, &Session::seekRequested);
        s.setAutoRepeat(true);

        // First cue plays three times in total, then playback continues.
        s.updateTime(1.2);
        QCOMPARE(s.activeIndex(), 0);
        s.updateTime(2.6); // cue ended
        QCOMPARE(s.activeIndex(), 0);
        QCOMPARE(seeks.count(), 1);
        QCOMPARE(seeks.last().first().toDouble(), 1.0);
        s.updateTime(1.2);
        s.updateTime(2.6);
        QCOMPARE(s.activeIndex(), 0);
        QCOMPARE(seeks.count(), 2);
        s.updateTime(1.2);
        s.updateTime(2.6); // third play ended: continue, no more replay
        QCOMPARE(s.activeIndex(), -1);
        QCOMPARE(seeks.count(), 2);

        // The next cue gets its own count.
        s.updateTime(4.5);
        QCOMPARE(s.activeIndex(), 1);
        s.updateTime(6.1);
        QCOMPARE(s.activeIndex(), 1);
        QCOMPARE(seeks.count(), 3);
        QCOMPARE(seeks.last().first().toDouble(), 4.0);

        // A manual jump is not a cue ending and starts that cue's count again.
        s.stepSubtitle(1); // D to cue 3
        QCOMPARE(s.activeIndex(), 2);
        const int afterJump = int(seeks.count());
        s.updateTime(8.5);
        s.updateTime(9.1);
        QCOMPARE(s.activeIndex(), 2);
        QCOMPARE(seeks.count(), afterJump + 1);

        // Keep repeating: every ending replays, until Auto is switched off.
        settings->setAutoRepeatCount(0);
        for (int i = 0; i < 5; ++i) {
            s.updateTime(8.5);
            s.updateTime(9.1);
            QCOMPARE(s.activeIndex(), 2);
        }
        s.setAutoRepeat(false);
        s.updateTime(8.5);
        s.updateTime(9.1);
        QCOMPARE(s.activeIndex(), -1);

        settings->setAutoRepeatCount(10);
    }

    void autoRepeatIgnoresFarJumps()
    {
        AppSettings::instance()->setAutoRepeatCount(10);
        Session s;
        s.setCuesForTesting(sampleCues());
        QSignalSpy seeks(&s, &Session::seekRequested);
        s.setAutoRepeat(true);
        s.updateTime(1.2);
        QCOMPARE(s.activeIndex(), 0);
        s.updateTime(12.2); // seeked far ahead, not the cue ending
        QCOMPARE(s.activeIndex(), 3);
        QCOMPARE(seeks.count(), 0);
        s.updateTime(4.5); // backwards jump
        QCOMPARE(s.activeIndex(), 1);
        QCOMPARE(seeks.count(), 0);
    }

    void failedOpensStayInHistory()
    {
        AppSettings *settings = AppSettings::instance();
        settings->clearRecent();
        Session s;

        // A link that needs a source plugin is recorded before it fails.
        const QString page = QStringLiteral("https://example.com/watch");
        s.open(page);
        QVERIFY(!s.errorText().isEmpty());
        QVERIFY(settings->recent().contains(page));

        // A missing file (typed path, open dialog, or drag-and-drop) too.
        const QString missing = QStringLiteral("/tmp/langplayer-missing-film-xyz.mkv");
        s.open(missing);
        QVERIFY(s.errorText().contains(QStringLiteral("File not found")));
        QCOMPARE(settings->recent().first(), missing);
        const QString dropped = QStringLiteral("/tmp/langplayer-missing-drag-xyz.mp4");
        s.openUrl(QUrl::fromLocalFile(dropped));
        QCOMPARE(settings->recent().first(), dropped);

        // A direct media link is recorded when opened, before it loads.
        const QString movie = QStringLiteral("https://example.com/movie.mp4");
        s.open(movie);
        QCOMPARE(settings->recent().first(), movie);
        s.close();

        // A bare word in the link field is not an opened file or link.
        s.open(QStringLiteral("hello"));
        QVERIFY(!s.errorText().isEmpty());
        QVERIFY(!settings->recent().contains(QDir::currentPath() + QStringLiteral("/hello")));
        settings->clearRecent();
    }

    // A chosen translation track follows its own cue timing, not the study
    // cue's, and Translate on/off still controls it.
    void translationTrackOwnTiming()
    {
        // The Translate switch controls a manual track only while a
        // translation add-on is installed (#133); give this test one.
        QTemporaryDir pluginDir;
        QVERIFY(pluginDir.isValid());
        QVERIFY(QDir().mkpath(pluginDir.filePath(QStringLiteral("test.translate"))));
        QVERIFY(writeFile(pluginDir.filePath(QStringLiteral("test.translate/plugin.json")),
                          QByteArray(R"({"id":"test.translate","name":"Translator","version":"1.0.0",)"
                                     R"("apiVersion":1,"type":"translate","hosts":[],)"
                                     R"("entry":{"type":"python","file":"main.py"}})")));
        QVERIFY(writeFile(pluginDir.filePath(QStringLiteral("test.translate/main.py")), QByteArray("# fixture\n")));
        qputenv("LANGPLAYER_PLUGIN_DIR", pluginDir.path().toUtf8());
        Plugins::instance()->refresh();
        QVERIFY(Plugins::instance()->translationAvailable());
        Session s;
        s.setCuesForTesting(sampleCues()); // study: 1.0-2.5, 4.0-6.0, ...
        QVERIFY(s.loadSubtitleData(QStringLiteral("bangla.srt"), QStringLiteral("1\n00:00:03,000 --> 00:00:05,000\n"
                                                                                "Translation one\n\n"
                                                                                "2\n00:00:05,500 --> 00:00:07,000\n"
                                                                                "Translation two\n")));
        s.selectSubtitle(QStringLiteral("file:0")); // back to the study track
        QCOMPARE(s.translationKey(), QStringLiteral("auto"));

        s.selectTranslation(QStringLiteral("file:1"));
        QCOMPARE(s.translationKey(), QStringLiteral("file:1"));
        QCOMPARE(s.subtitleKey(), QStringLiteral("file:0")); // study unchanged

        s.setTranslateEnabled(true);
        s.updateTime(1.5); // study cue on, translation cue not yet
        QCOMPARE(s.activeText(), QStringLiteral("Hello there"));
        QCOMPARE(s.activeTranslation(), QString());
        s.updateTime(3.2); // no study cue, translation cue on by its own timing
        QCOMPARE(s.activeText(), QString());
        QCOMPARE(s.activeTranslation(), QStringLiteral("Translation one"));
        s.updateTime(4.5); // both on, different cues
        QCOMPARE(s.activeText(), QStringLiteral("How are you?"));
        QCOMPARE(s.activeTranslation(), QStringLiteral("Translation one"));
        s.updateTime(5.6); // translation moved on while the study cue stayed
        QCOMPARE(s.activeText(), QStringLiteral("How are you?"));
        QCOMPARE(s.activeTranslation(), QStringLiteral("Translation two"));
        s.updateTime(7.5); // translation cue ended by its own end time
        QCOMPARE(s.activeTranslation(), QString());

        s.setTranslateEnabled(false);
        s.updateTime(3.2);
        QCOMPARE(s.activeTranslation(), QString());
        s.setTranslateEnabled(true);
        QCOMPARE(s.activeTranslation(), QStringLiteral("Translation one"));

        // The transcript shows the translation under each study line it
        // overlaps in time (study cue 2 is 4.0-6.0, both translation cues
        // overlap it; cue 1 has none).
        CueModel *model = s.cues();
        const int translationRole = model->roleNames().key("translation");
        const int textRole = model->roleNames().key("cueText");
        QCOMPARE(model->data(model->index(0), translationRole).toString(), QString());
        QCOMPARE(model->data(model->index(1), translationRole).toString(),
                 QStringLiteral("Translation one\nTranslation two"));

        // No study subtitle: the transcript shows the translation lines
        // themselves instead of staying empty, and follows them.
        s.selectSubtitle(QStringLiteral("off"));
        QCOMPARE(model->count(), 2);
        QCOMPARE(model->data(model->index(0), textRole).toString(), QStringLiteral("Translation one"));
        s.updateTime(5.6);
        QCOMPARE(s.transcriptActiveIndex(), 1);
        QCOMPARE(s.activeTranslation(), QStringLiteral("Translation two"));
        s.selectSubtitle(QStringLiteral("file:0"));
        QCOMPARE(model->count(), 4);

        // The menu entries say which one is the translation.
        for (const QVariant &v : s.subtitleOptions()) {
            const QVariantMap m = v.toMap();
            if (m.value("key") == QStringLiteral("file:1")) {
                QVERIFY(m.value("canTranslate").toBool());
                QVERIFY(m.value("translationActive").toBool());
            }
            if (m.value("key") == QStringLiteral("off"))
                QVERIFY(!m.value("canTranslate").toBool());
        }
    }

    // Switching subtitle and translation tracks back and forth many times
    // (as in the menus) keeps the transcript, its translation lines and
    // the bottom translation in step, in every combination.
    void subtitleTranslationSwitchMatrix()
    {
        Session s;
        s.setCuesForTesting(sampleCues()); // file:0 study, 4 cues
        QVERIFY(s.loadSubtitleData(QStringLiteral("bangla.srt"),
                                   QStringLiteral("1\n00:00:01,000 --> 00:00:03,000\nBangla one\n\n"
                                                  "2\n00:00:04,000 --> 00:00:06,000\nBangla two\n")));
        QVERIFY(s.loadSubtitleData(QStringLiteral("spanish.srt"),
                                   QStringLiteral("1\n00:00:01,000 --> 00:00:03,000\nSpanish one\n\n"
                                                  "2\n00:00:04,000 --> 00:00:06,000\nSpanish two\n\n"
                                                  "3\n00:00:08,000 --> 00:00:10,000\nSpanish three\n")));
        s.setTranslateEnabled(true);
        CueModel *model = s.cues();
        const int textRole = model->roleNames().key("cueText");
        const int translationRole = model->roleNames().key("translation");
        auto rowText = [&](int row) { return model->data(model->index(row), textRole).toString(); };
        auto rowTranslation = [&](int row) { return model->data(model->index(row), translationRole).toString(); };

        for (int round = 0; round < 3; ++round) {
            // Study + Bangla translation.
            s.selectSubtitle(QStringLiteral("file:0"));
            s.selectTranslation(QStringLiteral("file:1"));
            s.updateTime(4.5);
            QCOMPARE(model->count(), 4);
            QCOMPARE(rowTranslation(1), QStringLiteral("Bangla two"));
            QCOMPARE(s.activeTranslation(), QStringLiteral("Bangla two"));

            // Same study, translation switched to Spanish.
            s.selectTranslation(QStringLiteral("file:2"));
            QCOMPARE(rowTranslation(1), QStringLiteral("Spanish two"));
            QCOMPARE(s.activeTranslation(), QStringLiteral("Spanish two"));

            // Translation back to automatic: chosen-track lines leave the
            // transcript (automatic ones may arrive, never Spanish/Bangla).
            s.selectTranslation(QStringLiteral("auto"));
            QVERIFY(rowTranslation(1) != QStringLiteral("Spanish two"));
            QVERIFY(rowTranslation(1) != QStringLiteral("Bangla two"));

            // Spanish as the study subtitle, Bangla as translation.
            s.selectSubtitle(QStringLiteral("file:2"));
            s.selectTranslation(QStringLiteral("file:1"));
            s.updateTime(4.5);
            QCOMPARE(model->count(), 3);
            QCOMPARE(rowText(1), QStringLiteral("Spanish two"));
            QCOMPARE(rowTranslation(1), QStringLiteral("Bangla two"));

            // No study subtitle: transcript is the translation track.
            s.selectSubtitle(QStringLiteral("off"));
            QCOMPARE(model->count(), 2);
            QCOMPARE(rowText(1), QStringLiteral("Bangla two"));
            QCOMPARE(s.transcriptActiveIndex(), 1);

            // Switch the translation track while study is off.
            s.selectTranslation(QStringLiteral("file:2"));
            QCOMPARE(model->count(), 3);
            QCOMPARE(rowText(1), QStringLiteral("Spanish two"));
            s.updateTime(8.5);
            QCOMPARE(s.transcriptActiveIndex(), 2);
            QCOMPARE(s.activeTranslation(), QStringLiteral("Spanish three"));

            // Study back on, translation still Spanish.
            s.selectSubtitle(QStringLiteral("file:0"));
            s.updateTime(4.5);
            QCOMPARE(model->count(), 4);
            QCOMPARE(rowTranslation(1), QStringLiteral("Spanish two"));
        }
    }

    // Issue #121: manual YouTube subtitles are listed but a plain app
    // fetch of their timedtext URL can return an empty body, so the
    // menu said "Couldn't load those subtitles". Tracks the add-on
    // marks impersonate are downloaded by the add-on itself, and any
    // other plugin track whose direct fetch comes back empty falls
    // back to the add-on too. Switching manually a few times (manual
    // A -> manual B -> auto -> back to A, translations too) and the
    // J cycle must keep working.
    void manualPluginSubtitlesViaAddon()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty() &&
            QStandardPaths::findExecutable(QStringLiteral("python")).isEmpty())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Plugin subprocess needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pluginDir = dir.filePath(QStringLiteral("test.yt"));
        QVERIFY(QDir().mkpath(pluginDir));
        QVERIFY(writeFile(pluginDir + QStringLiteral("/main.py"),
                          "import json,sys\n"
                          "req=json.load(sys.stdin)\n"
                          "if req.get('action')!='subtitle':\n"
                          "    print(json.dumps({'ok':False,'message':'no'})); sys.exit()\n"
                          "lang=req.get('language','')\n"
                          "kind='auto' if req.get('auto') else 'manual'\n"
                          "text=('1\\n00:00:01,000 --> 00:00:03,000\\n%s %s one\\n\\n'\n"
                          "      '2\\n00:00:04,000 --> 00:00:06,000\\n%s %s two\\n')%(lang,kind,lang,kind)\n"
                          "print(json.dumps({'ok':True,'text':text,'format':'srt'}))\n"));
        Plugins::Plugin plugin;
        plugin.id = QStringLiteral("test.yt");
        plugin.name = QStringLiteral("YouTube");
        plugin.entryType = QStringLiteral("python");
        plugin.entryFile = QStringLiteral("main.py");
        plugin.dir = pluginDir;

        auto sub = [](const QString &lang, const QString &label, bool autoGen, bool impersonate) {
            return QJsonObject{{QStringLiteral("language"), lang},
                               {QStringLiteral("label"), label},
                               {QStringLiteral("url"), QStringLiteral("http://127.0.0.1:9/%1.srt").arg(lang)},
                               {QStringLiteral("format"), QStringLiteral("srt")},
                               {QStringLiteral("auto"), autoGen},
                               {QStringLiteral("impersonate"), impersonate}};
        };
        Session s;
        s.setPluginSubtitlesForTesting(plugin,
                                       QJsonArray{sub(QStringLiteral("ar"), QStringLiteral("Arabic"), false, true),
                                                  sub(QStringLiteral("en"), QStringLiteral("English"), false, true),
                                                  sub(QStringLiteral("en"), QStringLiteral("English"), true, false)},
                                       QStringLiteral("https://www.youtube.com/watch?v=test121"));
        // Menu order: manual Arabic, manual English, auto-generated.
        auto keyFor = [&](const QString &label) {
            for (const QVariant &v : s.subtitleOptions()) {
                const QVariantMap m = v.toMap();
                if (m.value("label").toString() == label)
                    return m.value("key").toString();
            }
            return QString();
        };
        const QString arabicKey = keyFor(QStringLiteral("Arabic"));
        const QString englishKey = keyFor(QStringLiteral("English"));
        const QString autoKey = keyFor(QStringLiteral("Auto-generated (English)"));
        QVERIFY(arabicKey.startsWith(QStringLiteral("plugin:")));
        QVERIFY(englishKey.startsWith(QStringLiteral("plugin:")));
        QVERIFY(autoKey.startsWith(QStringLiteral("plugin:")));

        QSignalSpy osd(&s, &Session::osd);
        auto noFailure = [&] {
            for (const QList<QVariant> &args : osd)
                QVERIFY2(!args.first().toString().contains(QStringLiteral("Couldn't load")),
                         qPrintable(args.first().toString()));
        };

        // Manual Arabic -> manual English -> auto-generated -> Arabic.
        s.selectSubtitle(arabicKey);
        QTRY_COMPARE_WITH_TIMEOUT(s.cues()->count(), 2, 15000);
        s.updateTime(1.5);
        QCOMPARE(s.activeText(), QStringLiteral("ar manual one"));
        noFailure();

        s.selectSubtitle(englishKey);
        QTRY_COMPARE_WITH_TIMEOUT(s.activeText(), QStringLiteral("en manual one"), 15000);
        QCOMPARE(s.cues()->count(), 2);
        noFailure();

        // Auto track is not impersonate: its direct fetch fails (dead
        // port), so this also proves the empty-fetch add-on fallback.
        s.selectSubtitle(autoKey);
        QTRY_COMPARE_WITH_TIMEOUT(s.activeText(), QStringLiteral("en auto one"), 20000);
        noFailure();

        s.selectSubtitle(arabicKey); // cached, instant
        QCOMPARE(s.activeText(), QStringLiteral("ar manual one"));

        // Translations: manual English -> auto -> manual English again.
        s.setTranslateEnabled(true);
        s.selectTranslation(englishKey);
        QTRY_COMPARE_WITH_TIMEOUT(s.activeTranslation(), QStringLiteral("en manual one"), 15000);
        s.selectTranslation(autoKey);
        QTRY_COMPARE_WITH_TIMEOUT(s.activeTranslation(), QStringLiteral("en auto one"), 15000);
        s.selectTranslation(englishKey);
        QCOMPARE(s.activeTranslation(), QStringLiteral("en manual one"));
        noFailure();

        // J cycles through the plugin tracks instead of re-selecting
        // the first one (loaded plugin key is file:N, menu plugin:I).
        s.selectSubtitle(arabicKey);
        QCOMPARE(s.activeText(), QStringLiteral("ar manual one"));
        s.cycleSubtitle();
        QTRY_COMPARE_WITH_TIMEOUT(s.activeText(), QStringLiteral("en manual one"), 15000);
        s.cycleSubtitle();
        QTRY_COMPARE_WITH_TIMEOUT(s.activeText(), QStringLiteral("en auto one"), 15000);
        s.cycleSubtitle(); // wraps to Off (transcript keeps the translation track)
        QCOMPARE(s.subtitleKey(), QStringLiteral("off"));
        s.cycleSubtitle(); // and back to the first track
        QTRY_COMPARE_WITH_TIMEOUT(s.activeText(), QStringLiteral("ar manual one"), 15000);
        noFailure();
    }

    // Issue #123: Palash clicked Auto-generated, saw no warning, and
    // nothing loaded or switched. The download can take tens of
    // seconds while the old loading notice vanished after 1.6s, and a
    // failure notice was just as brief. Loading must stay visible
    // until the track arrives or fails, failure must stay up long
    // enough to read, an auto-generated track from a video opened
    // before the add-on update (no impersonate flag) must still be
    // downloaded by the add-on, and picking another track meanwhile
    // must not be overridden when the slow one arrives.
    void autoSubtitleLoadingFeedback()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty() &&
            QStandardPaths::findExecutable(QStringLiteral("python")).isEmpty())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Plugin subprocess needs Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pluginDir = dir.filePath(QStringLiteral("test.yt"));
        QVERIFY(QDir().mkpath(pluginDir));
        const QString countFile = dir.filePath(QStringLiteral("calls.txt"));
        QVERIFY(writeFile(
            pluginDir + QStringLiteral("/main.py"),
            QStringLiteral(
                "import json,sys,time\n"
                "req=json.load(sys.stdin)\n"
                "open(%1,'a').write(req.get('language','')+(' auto' if req.get('auto') else ' manual')+'\\n')\n"
                "if req.get('language')=='xx':\n"
                "    print(json.dumps({'ok':False,'message':'no'})); sys.exit()\n"
                "if req.get('auto'):\n"
                "    time.sleep(2)\n"
                "lang=req.get('language','')\n"
                "kind='auto' if req.get('auto') else 'manual'\n"
                "text=('1\\n00:00:01,000 --> 00:00:03,000\\n%s %s one\\n\\n'\n"
                "      '2\\n00:00:04,000 --> 00:00:06,000\\n%s %s two\\n')%(lang,kind,lang,kind)\n"
                "print(json.dumps({'ok':True,'text':text,'format':'srt'}))\n")
                .arg(QStringLiteral("'%1'").arg(countFile))
                .toUtf8()));
        Plugins::Plugin plugin;
        plugin.id = QStringLiteral("test.yt");
        plugin.name = QStringLiteral("YouTube");
        plugin.entryType = QStringLiteral("python");
        plugin.entryFile = QStringLiteral("main.py");
        plugin.dir = pluginDir;
        auto sub = [](const QString &lang, const QString &label, bool autoGen, bool impersonate) {
            return QJsonObject{{QStringLiteral("language"), lang},
                               {QStringLiteral("label"), label},
                               {QStringLiteral("url"), QStringLiteral("http://127.0.0.1:9/%1.srt").arg(lang)},
                               {QStringLiteral("format"), QStringLiteral("srt")},
                               {QStringLiteral("auto"), autoGen},
                               {QStringLiteral("impersonate"), impersonate}};
        };
        Session s;
        // Auto track has no impersonate flag, as in a video opened
        // before the add-on update that started flagging it.
        s.setPluginSubtitlesForTesting(plugin,
                                       QJsonArray{sub(QStringLiteral("en"), QStringLiteral("English"), false, true),
                                                  sub(QStringLiteral("en"), QStringLiteral("English"), true, false),
                                                  sub(QStringLiteral("xx"), QStringLiteral("Nowhere"), true, false)},
                                       QStringLiteral("https://www.youtube.com/watch?v=test123"));
        auto keyFor = [&](const QString &label) {
            for (const QVariant &v : s.subtitleOptions()) {
                const QVariantMap m = v.toMap();
                if (m.value("label").toString() == label)
                    return m.value("key").toString();
            }
            return QString();
        };
        const QString englishKey = keyFor(QStringLiteral("English"));
        const QString autoKey = keyFor(QStringLiteral("Auto-generated (English)"));
        const QString nowhereKey = keyFor(QStringLiteral("Auto-generated (Nowhere)"));
        QVERIFY(!englishKey.isEmpty() && !autoKey.isEmpty() && !nowhereKey.isEmpty());

        QSignalSpy osd(&s, &Session::osd);
        s.selectSubtitle(englishKey);
        QTRY_COMPARE_WITH_TIMEOUT(s.cues()->count(), 2, 15000);
        s.updateTime(1.5);
        QCOMPARE(s.activeText(), QStringLiteral("en manual one"));
        QVERIFY(s.subtitleLoadingLabel().isEmpty());

        // Click Auto-generated (slow add-on download): loading stays
        // visible the whole time, and clicking it again does not
        // start a second download.
        s.selectSubtitle(autoKey);
        QVERIFY(s.subtitleLoadingLabel().contains(QStringLiteral("Auto-generated")));
        QVERIFY(s.subtitleStatus().contains(QStringLiteral("Loading subtitles")));
        s.selectSubtitle(autoKey);
        QTest::qWait(500);
        QVERIFY(s.subtitleLoadingLabel().contains(QStringLiteral("Auto-generated")));
        // Pick the cached manual track meanwhile: the slow auto track
        // must not override this choice when it arrives.
        s.selectSubtitle(englishKey);
        QCOMPARE(s.activeText(), QStringLiteral("en manual one"));
        QVERIFY(s.subtitleLoadingLabel().isEmpty());
        // Re-picking Auto-generated while it is still downloading
        // reuses that download (no second call) and shows loading.
        s.selectSubtitle(autoKey);
        QVERIFY(s.subtitleLoadingLabel().contains(QStringLiteral("Auto-generated")));
        QTRY_COMPARE_WITH_TIMEOUT(s.activeText(), QStringLiteral("en auto one"), 15000);
        QVERIFY(s.subtitleLoadingLabel().isEmpty());
        QFile calls(countFile);
        QVERIFY(calls.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(calls.readAll()).count(QStringLiteral("en auto")), 1);
        calls.close();

        // Now the auto track is cached and switches instantly, a few
        // times back and forth, subtitles and translations.
        s.selectSubtitle(englishKey);
        QCOMPARE(s.activeText(), QStringLiteral("en manual one"));
        s.selectSubtitle(autoKey);
        QCOMPARE(s.activeText(), QStringLiteral("en auto one"));
        s.selectSubtitle(englishKey);
        QCOMPARE(s.activeText(), QStringLiteral("en manual one"));
        s.setTranslateEnabled(true);
        s.selectTranslation(autoKey);
        QCOMPARE(s.activeTranslation(), QStringLiteral("en auto one"));
        s.selectTranslation(englishKey);
        QCOMPARE(s.activeTranslation(), QStringLiteral("en manual one"));

        // A track that cannot load: loading clears and the warning is
        // shown for 6 seconds, not the usual 1.6.
        osd.clear();
        s.selectSubtitle(nowhereKey);
        QVERIFY(!s.subtitleLoadingLabel().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(s.subtitleLoadingLabel().isEmpty(), 20000);
        bool sawLongFailure = false;
        for (const QList<QVariant> &args : osd) {
            if (args.first().toString().contains(QStringLiteral("Couldn't load")))
                sawLongFailure = args.size() > 1 && args.at(1).toInt() == 6000;
        }
        QVERIFY(sawLongFailure);
        QCOMPARE(s.activeText(), QStringLiteral("en manual one")); // unchanged
    }

    // Issue #123: dead auto-translated entries are hidden by direct
    // metadata only. An older add-on may still return tlang-only
    // Bangla/Hindi entries with no HLS caption playlist; those must
    // not appear in subtitle/translation menus, while manual tracks,
    // original auto captions, and HLS-served Spanish/Arabic stay.
    // A remembered translation choice pointing at a hidden entry
    // falls back cleanly to Automatic. Nothing is probed/downloaded
    // to decide this.
    void hideDeadTranslatedPluginSubtitles()
    {
        AppSettings *settings = AppSettings::instance();
        const QString study = settings->studyLang();
        const QString location = QStringLiteral("https://www.youtube.com/watch?v=hideDead123");
        // Study Bangla with only dead Auto Bangla on offer: nothing
        // is auto-loaded, and the remembered Auto Bangla translation
        // choice from before hiding must be cleared to Automatic.
        settings->setStudyLang(QStringLiteral("bn"));
        settings->setTranslationChoice(
            location, QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("kind"), QStringLiteral("plugin")},
                                                                  {QStringLiteral("language"), QStringLiteral("bn")},
                                                                  {QStringLiteral("auto"), true},
                                                                  {QStringLiteral("label"),
                                                                   QStringLiteral("Auto-generated (Bangla)")}})
                                            .toJson(QJsonDocument::Compact)));

        Plugins::Plugin plugin;
        plugin.id = QStringLiteral("test.yt");
        plugin.name = QStringLiteral("YouTube");
        plugin.entryType = QStringLiteral("python");
        plugin.entryFile = QStringLiteral("main.py");
        plugin.dir = QStringLiteral("/nonexistent");

        auto sub = [](const QString &lang, const QString &label, const QString &url, const QString &format,
                      bool autoGen, bool translated = false) {
            QJsonObject object{{QStringLiteral("language"), lang}, {QStringLiteral("label"), label},
                               {QStringLiteral("url"), url},       {QStringLiteral("format"), format},
                               {QStringLiteral("auto"), autoGen},  {QStringLiteral("impersonate"), true}};
            if (translated) {
                object.insert(QStringLiteral("translated"), true);
                object.insert(QStringLiteral("sourceLanguage"), QStringLiteral("en"));
            }
            return object;
        };
        Session s;
        s.setPluginSubtitlesForTesting(
            plugin,
            QJsonArray{
                sub(QStringLiteral("en"), QStringLiteral("English"), QStringLiteral("https://example.invalid/en.srt"),
                    QStringLiteral("srt"), false),
                sub(QStringLiteral("ar"), QStringLiteral("Arabic"), QStringLiteral("https://example.invalid/ar.srt"),
                    QStringLiteral("srt"), false),
                // Manual track stays even if its URL carries tlang.
                sub(QStringLiteral("hi"), QStringLiteral("Hindi"),
                    QStringLiteral("https://example.invalid/timedtext?lang=en&tlang=hi&kind=asr"),
                    QStringLiteral("srt"), false),
                sub(QStringLiteral("en"), QStringLiteral("English"),
                    QStringLiteral("https://example.invalid/timedtext?lang=en&kind=asr"), QStringLiteral("srt"), true),
                sub(QStringLiteral("es"), QStringLiteral("Spanish"),
                    QStringLiteral("https://example.invalid/api/manifest/hls_timedtext_playlist/x/playlist/index.m3u8"),
                    QStringLiteral("vtt"), true, true),
                sub(QStringLiteral("ar"), QStringLiteral("Arabic"),
                    QStringLiteral("https://example.invalid/api/manifest/hls_timedtext_playlist/y/playlist/index.m3u8"),
                    QStringLiteral("vtt"), true, true),
                // Older add-on raw-code label becomes a plain name.
                sub(QStringLiteral("pt-BR"), QStringLiteral("pt-BR"),
                    QStringLiteral("https://example.invalid/api/manifest/hls_timedtext_playlist/z/playlist/index.m3u8"),
                    QStringLiteral("vtt"), true),
                // Dead: flagged translated, tlang-only, no playlist.
                sub(QStringLiteral("bn"), QStringLiteral("Bangla"),
                    QStringLiteral("https://example.invalid/timedtext?lang=en&tlang=bn&kind=asr"),
                    QStringLiteral("srt"), true, true),
                // Dead from an older add-on: no flag, URL still says tlang.
                sub(QStringLiteral("hi"), QStringLiteral("Hindi"),
                    QStringLiteral("https://example.invalid/timedtext?lang=en&tlang=hi&kind=asr"),
                    QStringLiteral("srt"), true),
            },
            location);

        QStringList labels;
        for (const QVariant &v : s.subtitleOptions())
            labels << v.toMap().value("label").toString();
        QVERIFY(labels.contains(QStringLiteral("English")));
        QVERIFY(labels.contains(QStringLiteral("Arabic")));
        QVERIFY(labels.contains(QStringLiteral("Hindi"))); // manual
        QVERIFY(labels.contains(QStringLiteral("Auto-generated (English)")));
        QVERIFY(labels.contains(QStringLiteral("Auto-generated (Spanish)")));
        QVERIFY(labels.contains(QStringLiteral("Auto-generated (Arabic)")));
        QVERIFY(labels.contains(QStringLiteral("Auto-generated (Portuguese)")));
        QVERIFY(!labels.contains(QStringLiteral("Auto-generated (Bangla)")));
        QVERIFY(!labels.contains(QStringLiteral("Auto-generated (Hindi)")));
        // Off + 3 manual + original auto + 3 HLS auto.
        QCOMPARE(labels.size(), 8);
        QVERIFY(s.subtitleLoadingLabel().isEmpty()); // dead study track not auto-loaded
        QCOMPARE(s.translationKey(), QStringLiteral("auto"));
        QVERIFY(settings->translationChoice(location).isEmpty());

        settings->setStudyLang(study);
    }

    // A failed install says so, as a problem (the status line in Settings
    // decides when it goes); video fit choice round-trips through
    // Settings (Fit is the default in the menus).
    void statusKindAndVideoFit()
    {
        Plugins *plugins = Plugins::instance();
        QVERIFY(!plugins->installFromFileForTesting(QUrl::fromLocalFile(QStringLiteral("/nonexistent.zip"))));
        QVERIFY(!plugins->status().isEmpty());
        QVERIFY(!plugins->busy());
        QVERIFY(plugins->liveStatus().value(QStringLiteral("problem")).toBool());
        QCOMPARE(plugins->liveStatus().value(QStringLiteral("text")).toString(), plugins->status());

        AppSettings *settings = AppSettings::instance();
        const QString before = settings->videoFit();
        settings->setVideoFit(QStringLiteral("fill"));
        QCOMPARE(settings->videoFit(), QStringLiteral("fill"));
        settings->setVideoFit(QStringLiteral("unscaled"));
        QCOMPARE(settings->videoFit(), QStringLiteral("unscaled"));
        settings->setVideoFit(before.isEmpty() ? QStringLiteral("fit") : before);
    }

    // With nothing chosen, automatic translation behaves as before; choosing
    // a track replaces it and switching back restores it.
    void translationDefaultUnchanged()
    {
        // Automatic translation exists only while a translation
        // add-on is installed (#133); give this test one.
        QTemporaryDir pluginDir;
        QVERIFY(pluginDir.isValid());
        QVERIFY(QDir().mkpath(pluginDir.filePath(QStringLiteral("test.translate"))));
        QVERIFY(writeFile(pluginDir.filePath(QStringLiteral("test.translate/plugin.json")),
                          QByteArray(R"({"id":"test.translate","name":"Translator","version":"1.0.0",)"
                                     R"("apiVersion":1,"type":"translate","hosts":[],)"
                                     R"("entry":{"type":"python","file":"main.py"}})")));
        QVERIFY(writeFile(pluginDir.filePath(QStringLiteral("test.translate/main.py")), QByteArray("# fixture\n")));
        qputenv("LANGPLAYER_PLUGIN_DIR", pluginDir.path().toUtf8());
        Plugins::instance()->refresh();
        QVERIFY(Plugins::instance()->translationAvailable());
        AppSettings *settings = AppSettings::instance();
        const QString study = settings->studyLang();
        const QString native = settings->nativeLang();
        // Same study/native language makes automatic translation answer
        // synchronously with the study text, without any network.
        settings->setStudyLang(QStringLiteral("en"));
        settings->setNativeLang(QStringLiteral("en"));

        Session s;
        s.setCuesForTesting(sampleCues());
        QVERIFY(s.loadSubtitleData(QStringLiteral("bangla.srt"),
                                   QStringLiteral("1\n00:00:01,000 --> 00:00:03,000\nChosen translation\n")));
        s.selectSubtitle(QStringLiteral("file:0"));
        s.setTranslateEnabled(true);
        s.updateTime(1.5);
        QCOMPARE(s.translationKey(), QStringLiteral("auto"));
        QCOMPARE(s.activeTranslation(), QStringLiteral("Hello there"));

        s.selectTranslation(QStringLiteral("file:1"));
        QCOMPARE(s.activeTranslation(), QStringLiteral("Chosen translation"));

        s.selectTranslation(QStringLiteral("auto"));
        QCOMPARE(s.translationKey(), QStringLiteral("auto"));
        QCOMPARE(s.activeTranslation(), QStringLiteral("Hello there"));

        settings->setStudyLang(study);
        settings->setNativeLang(native);
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
        Plugins::instance()->refresh();
    }

    // The choice is remembered per video (source link/path) and restored on
    // reopen; other videos keep automatic translation, and switching back
    // to Automatic forgets it.
    void translationRememberedPerVideo()
    {
        AppSettings *settings = AppSettings::instance();
        settings->clearRecent();
        const QString videoA = QStringLiteral("https://example.com/movie-a.mp4");
        const QString videoB = QStringLiteral("https://example.com/movie-b.mp4");
        const QString bangla = QStringLiteral("1\n00:00:01,000 --> 00:00:03,000\nChosen translation\n");
        QVERIFY(settings->translationChoice(videoA).isEmpty());

        {
            Session s;
            s.setCuesForTesting(sampleCues(), videoA);
            QVERIFY(s.loadSubtitleData(QStringLiteral("bangla.srt"), bangla));
            s.selectSubtitle(QStringLiteral("file:0"));
            s.selectTranslation(QStringLiteral("file:1"));
            QVERIFY(!settings->translationChoice(videoA).isEmpty());
            QVERIFY(settings->translationChoice(videoB).isEmpty());
        }
        {
            // Reopening the same video: loading the same subtitle file again
            // restores it as the translation without being asked.
            Session s;
            s.setCuesForTesting(sampleCues(), videoA);
            QCOMPARE(s.translationKey(), QStringLiteral("auto")); // file not loaded yet
            QVERIFY(s.loadSubtitleData(QStringLiteral("bangla.srt"), bangla));
            QCOMPARE(s.translationKey(), QStringLiteral("file:1"));
            s.setTranslateEnabled(true);
            s.updateTime(1.5);
            QCOMPARE(s.activeTranslation(), QStringLiteral("Chosen translation"));
            // Switching back to Automatic forgets the choice for this video.
            s.selectTranslation(QStringLiteral("auto"));
            QVERIFY(settings->translationChoice(videoA).isEmpty());
        }
        {
            Session s;
            s.setCuesForTesting(sampleCues(), videoA);
            QVERIFY(s.loadSubtitleData(QStringLiteral("bangla.srt"), bangla));
            QCOMPARE(s.translationKey(), QStringLiteral("auto"));
        }
        {
            // A different video is unaffected by another video's choice.
            Session s;
            s.setCuesForTesting(sampleCues(), videoB);
            QVERIFY(s.loadSubtitleData(QStringLiteral("bangla.srt"), bangla));
            QCOMPARE(s.translationKey(), QStringLiteral("auto"));
        }
        settings->clearRecent();
    }

    void closeResets()
    {
        Session s;
        s.setCuesForTesting(sampleCues());
        s.updateTime(1.5);
        s.close();
        QVERIFY(!s.hasMedia());
        QCOMPARE(s.activeIndex(), -1);
        QCOMPARE(s.cues()->count(), 0);
    }
};

QTEST_MAIN(TestSession)
#include "tst_session.moc"
