#include "archive.h"
#include "network.h"
#include "plugins.h"
#include "proservice.h"
#include "streamdownload.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

#include <zlib.h>

// Speed/memory batch (#179, #183, #184, #185): shared network manager,
// streamed downloads with incremental hashing, and add-on output capped
// while the add-on is still running (killing its whole process tree).

namespace {

bool writeFile(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

bool hasPython()
{
    return !QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty() ||
           !QStandardPaths::findExecutable(QStringLiteral("python")).isEmpty();
}

// Install one translate add-on fixture whose main.py is the given script.
bool writePlugin(const QString &pluginsDir, const QString &id, const QByteArray &mainPy)
{
    const QString dir = QDir(pluginsDir).filePath(id);
    if (!QDir().mkpath(dir))
        return false;
    const QByteArray manifest =
        QStringLiteral(R"({"id":"%1","name":"Runaway","version":"1.0.0","apiVersion":1,)"
                       R"("type":"translate","hosts":[],"entry":{"type":"python","file":"main.py"}})")
            .arg(id)
            .toUtf8();
    return writeFile(dir + QStringLiteral("/plugin.json"), manifest) &&
           writeFile(dir + QStringLiteral("/main.py"), mainPy);
}

// A child that writes a marker after two seconds, if it is still alive.
QByteArray spawnMarkerChild(const QString &markerPath)
{
    return QStringLiteral("import subprocess,sys\n"
                          "subprocess.Popen([sys.executable,'-c',"
                          "\"import time;time.sleep(2);open(r'%1','w').write('orphan')\"])\n")
        .arg(markerPath)
        .toUtf8();
}

// A one-connection HTTP server on localhost. respond() runs once the
// request headers arrive and decides what (and how much) to send, so a
// test can hold a download half-finished and look at the partial file.
struct OneShotServer {
    QTcpServer server;
    QTcpSocket *socket = nullptr;
    std::function<void(QTcpSocket *)> respond;

    bool listen()
    {
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [this] {
                if (!socket->readAll().contains("\r\n\r\n") || !respond)
                    return;
                auto once = std::move(respond);
                respond = nullptr;
                once(socket);
            });
        });
        return server.listen(QHostAddress::LocalHost, 0);
    }

    QUrl url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1/file").arg(server.serverPort())); }
};

QByteArray httpHeaders(qint64 contentLength)
{
    return QStringLiteral("HTTP/1.1 200 OK\r\nContent-Length: %1\r\nConnection: close\r\n\r\n")
        .arg(contentLength)
        .toLatin1();
}

QByteArray pattern(qint64 size)
{
    QByteArray out(size, Qt::Uninitialized);
    for (qint64 i = 0; i < size; ++i)
        out[i] = char(i % 251);
    return out;
}

QString sha256Hex(const QByteArray &bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

// A zip with stored and/or deflated entries (local headers only, the
// shape the package reader accepts).
QByteArray makeZip(const QList<std::tuple<QString, QByteArray, bool>> &files)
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
    for (const auto &[name, contents, compress] : files) {
        QByteArray data = contents;
        if (compress) {
            z_stream stream{};
            deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
            data.resize(deflateBound(&stream, uLong(contents.size())));
            stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(contents.constData()));
            stream.avail_in = uInt(contents.size());
            stream.next_out = reinterpret_cast<Bytef *>(data.data());
            stream.avail_out = uInt(data.size());
            deflate(&stream, Z_FINISH);
            data.resize(qsizetype(stream.total_out));
            deflateEnd(&stream);
        }
        le32(0x04034b50);
        le16(20);
        le16(0);
        le16(compress ? 8 : 0);
        le16(0);
        le16(0);
        le32(0);
        le32(quint32(data.size()));
        le32(quint32(contents.size()));
        le16(quint16(name.size()));
        le16(0);
        out += name.toUtf8();
        out += data;
    }
    return out;
}

} // namespace

class TestDownloads : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("LangPlayer"));
        QCoreApplication::setApplicationName(QStringLiteral("LangPlayerTestDownloads"));
        QStandardPaths::setTestModeEnabled(true);
        ProService::instance()->setActiveForTesting(true);
    }

    // #183: refreshing the add-on list must not allocate a fresh
    // QNetworkAccessManager per check. Five refreshes in flight at once
    // used to leave five manager children (each with its own connection
    // pools) on the Plugins object.
    void registryRefreshUsesSharedNetworkManager()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        const QString registryPath = dir.filePath(QStringLiteral("registry.json"));
        const QByteArray registryJson =
            R"JSON({"plugins":[{"id":"test.voice","name":"Test Voice","official":true,"latestUrl":"https://example.com/voice/latest.json"}]})JSON";
        QVERIFY(writeFile(registryPath, registryJson));
        qputenv("LANGPLAYER_REGISTRY_URL", QUrl::fromLocalFile(registryPath).toString().toUtf8());
        Plugins plugins(nullptr);
        for (int i = 0; i < 5; ++i)
            plugins.refreshRegistry();
        QCOMPARE(plugins.findChildren<QNetworkAccessManager *>().size(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(plugins.registryLoaded(), 10000);
        QCOMPARE(plugins.registry().size(), 1);
        QCOMPARE(plugins.findChildren<QNetworkAccessManager *>().size(), 0);
        qunsetenv("LANGPLAYER_REGISTRY_URL");
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // #184: an add-on emitting more than the output cap on stdout is
    // stopped while it runs (not after it exits), with a plain error,
    // and the child it spawned is killed with it.
    void addonStdoutCapKillsRunawayAndChild()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Plugin runs need Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pluginsDir = dir.filePath(QStringLiteral("plugins"));
        qputenv("LANGPLAYER_PLUGIN_DIR", pluginsDir.toUtf8());
        const QString marker = dir.filePath(QStringLiteral("orphan-stdout.txt"));
        const QByteArray mainPy = spawnMarkerChild(marker) + QByteArray("import sys,time\n"
                                                                        "sys.stdin.read()\n"
                                                                        "sys.stdout.write('x' * (9 * 1024 * 1024))\n"
                                                                        "sys.stdout.flush()\n"
                                                                        "time.sleep(30)\n");
        QVERIFY(writePlugin(pluginsDir, QStringLiteral("test.runaway"), mainPy));
        Plugins plugins(nullptr);
        const Plugins::Plugin *plugin =
            plugins.pluginOfType(QStringLiteral("translate"), QStringLiteral("test.runaway"));
        QVERIFY(plugin);
        bool done = false;
        QString error;
        QElapsedTimer timer;
        timer.start();
        plugins.runTyped(*plugin, QJsonObject{{QStringLiteral("action"), QStringLiteral("translate")}}, 20000,
                         [&](const QJsonObject &, const QString &err) {
                             error = err;
                             done = true;
                         });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY2(timer.elapsed() < 10000, "runaway add-on was not stopped while running");
        QVERIFY2(error.contains(QStringLiteral("too much")), qPrintable(error));
        QTest::qWait(3000);
        QVERIFY2(!QFileInfo::exists(marker), "add-on child survived the output cap kill");
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // #184: the same cap applies to stderr, which used to be read in
    // full only after exit.
    void addonStderrCapKillsRunaway()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Plugin runs need Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pluginsDir = dir.filePath(QStringLiteral("plugins"));
        qputenv("LANGPLAYER_PLUGIN_DIR", pluginsDir.toUtf8());
        const QByteArray mainPy = "import sys,time\n"
                                  "sys.stdin.read()\n"
                                  "sys.stderr.write('e' * (9 * 1024 * 1024))\n"
                                  "sys.stderr.flush()\n"
                                  "time.sleep(30)\n";
        QVERIFY(writePlugin(pluginsDir, QStringLiteral("test.noisy"), mainPy));
        Plugins plugins(nullptr);
        const Plugins::Plugin *plugin = plugins.pluginOfType(QStringLiteral("translate"), QStringLiteral("test.noisy"));
        QVERIFY(plugin);
        bool done = false;
        QString error;
        plugins.runTyped(*plugin, QJsonObject{{QStringLiteral("action"), QStringLiteral("translate")}}, 20000,
                         [&](const QJsonObject &, const QString &err) {
                             error = err;
                             done = true;
                         });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY2(error.contains(QStringLiteral("too much")), qPrintable(error));
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // #184: a timeout kills the add-on's children too, not just the
    // add-on process itself.
    void addonTimeoutKillsChild()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Plugin runs need Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pluginsDir = dir.filePath(QStringLiteral("plugins"));
        qputenv("LANGPLAYER_PLUGIN_DIR", pluginsDir.toUtf8());
        const QString marker = dir.filePath(QStringLiteral("orphan-timeout.txt"));
        const QByteArray mainPy = spawnMarkerChild(marker) + QByteArray("import sys,time\n"
                                                                        "sys.stdin.read()\n"
                                                                        "time.sleep(30)\n");
        QVERIFY(writePlugin(pluginsDir, QStringLiteral("test.hangs"), mainPy));
        Plugins plugins(nullptr);
        const Plugins::Plugin *plugin = plugins.pluginOfType(QStringLiteral("translate"), QStringLiteral("test.hangs"));
        QVERIFY(plugin);
        bool done = false;
        QString error;
        plugins.runTyped(*plugin, QJsonObject{{QStringLiteral("action"), QStringLiteral("translate")}}, 500,
                         [&](const QJsonObject &, const QString &err) {
                             error = err;
                             done = true;
                         });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY2(error.contains(QStringLiteral("took too long")), qPrintable(error));
        QTest::qWait(3000);
        QVERIFY2(!QFileInfo::exists(marker), "add-on child survived the timeout kill");
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // A normal answer still works, and a plain failure still shows the
    // add-on's short stderr detail.
    void addonNormalAnswerAndStderrDetail()
    {
        if (!hasPython())
            QSKIP("No Python on this machine");
#ifdef Q_OS_WIN
        QSKIP("Plugin runs need Python, unavailable in Windows CI");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pluginsDir = dir.filePath(QStringLiteral("plugins"));
        qputenv("LANGPLAYER_PLUGIN_DIR", pluginsDir.toUtf8());
        QVERIFY(writePlugin(pluginsDir, QStringLiteral("test.ok"),
                            "import json,sys\nsys.stdin.read()\nprint(json.dumps({'ok':True,'text':'hola'}))\n"));
        QVERIFY(writePlugin(pluginsDir, QStringLiteral("test.bad"),
                            "import sys\nsys.stdin.read()\nprint('provider exploded',file=sys.stderr)\n"
                            "print('not json')\n"));
        Plugins plugins(nullptr);
        for (const QString &id : {QStringLiteral("test.ok"), QStringLiteral("test.bad")}) {
            const Plugins::Plugin *plugin = plugins.pluginOfType(QStringLiteral("translate"), id);
            QVERIFY(plugin);
            bool done = false;
            QJsonObject answer;
            QString error;
            plugins.runTyped(*plugin, QJsonObject{{QStringLiteral("action"), QStringLiteral("translate")}}, 10000,
                             [&](const QJsonObject &json, const QString &err) {
                                 answer = json;
                                 error = err;
                                 done = true;
                             });
            QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
            if (id == QStringLiteral("test.ok")) {
                QVERIFY2(error.isEmpty(), qPrintable(error));
                QCOMPARE(answer.value(QStringLiteral("text")).toString(), QStringLiteral("hola"));
            } else {
                QVERIFY2(!error.contains(QStringLiteral("provider exploded")), qPrintable(error));
                QVERIFY2(error.contains(QStringLiteral("add-on failed")), qPrintable(error));
            }
        }
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }
    // #183: one shared manager for every download/check, parented to
    // the application so its pools live as long as the app does.
    void sharedNetworkManagerIdentity()
    {
        QVERIFY(Network::shared());
        QCOMPARE(Network::shared(), Network::shared());
        QCOMPARE(Network::shared()->parent(), QCoreApplication::instance());
        QCOMPARE(Network::shared()->redirectPolicy(), QNetworkRequest::NoLessSafeRedirectPolicy);
    }

    // Registry metadata is capped: a multi-megabyte registry answer is
    // refused instead of being buffered whole.
    void registryMetadataIsCapped()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LANGPLAYER_PLUGIN_DIR", dir.filePath(QStringLiteral("plugins")).toUtf8());
        const QString registryPath = dir.filePath(QStringLiteral("registry.json"));
        QByteArray registryJson = "{\"plugins\":[";
        registryJson += QByteArray(5 * 1024 * 1024, ' ');
        registryJson += "]}";
        QVERIFY(writeFile(registryPath, registryJson));
        qputenv("LANGPLAYER_REGISTRY_URL", QUrl::fromLocalFile(registryPath).toString().toUtf8());
        Plugins plugins(nullptr);
        plugins.refreshRegistry();
        const auto problem = [&] {
            return plugins.registryStatus().value(QStringLiteral("problem")).toBool()
                       ? plugins.registryStatus().value(QStringLiteral("text")).toString()
                       : QString();
        };
        QTRY_VERIFY_WITH_TIMEOUT(problem().contains(QStringLiteral("Could not load")), 10000);
        QVERIFY(!plugins.registryLoaded());
        qunsetenv("LANGPLAYER_REGISTRY_URL");
        qunsetenv("LANGPLAYER_PLUGIN_DIR");
    }

    // #179/#185: a download is written to its partial file chunk by
    // chunk as it arrives (visible on disk before it finishes), and
    // the SHA-256 is computed along the way.
    void streamDownloadWritesIncrementallyAndHashes()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray payload = pattern(300 * 1024);
        OneShotServer server;
        server.respond = [&payload](QTcpSocket *socket) {
            socket->write(httpHeaders(payload.size()));
            socket->write(payload.left(100 * 1024));
            socket->flush();
        };
        QVERIFY(server.listen());
        const QString partial = dir.filePath(QStringLiteral("model.bin.part"));
        bool done = false;
        StreamDownload::Result result;
        StreamDownload::Download::start(Network::shared(), QNetworkRequest(server.url()), partial, 1024 * 1024, this,
                                        [&](const StreamDownload::Result &r) {
                                            result = r;
                                            done = true;
                                        });
        // Half the download is on disk while the rest has not been sent.
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(partial).size() == 100 * 1024, 10000);
        QVERIFY(!done);
        server.socket->write(payload.mid(100 * 1024));
        server.socket->flush();
        server.socket->disconnectFromHost();
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(result.ok);
        QCOMPARE(result.bytes, payload.size());
        QCOMPARE(result.sha256, sha256Hex(payload));
        QFile file(partial);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), payload);
    }

    // The size cap aborts an oversized download and removes the
    // partial file, so it can never be installed by mistake.
    void streamDownloadCapAbortsAndCleansPartial()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray payload = pattern(100 * 1024);
        OneShotServer server;
        server.respond = [&payload](QTcpSocket *socket) {
            socket->write(httpHeaders(payload.size()));
            socket->write(payload);
            socket->flush();
            socket->disconnectFromHost();
        };
        QVERIFY(server.listen());
        const QString partial = dir.filePath(QStringLiteral("package.zip.part"));
        bool done = false;
        StreamDownload::Result result;
        StreamDownload::Download::start(Network::shared(), QNetworkRequest(server.url()), partial, 10 * 1024, this,
                                        [&](const StreamDownload::Result &r) {
                                            result = r;
                                            done = true;
                                        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(!result.ok);
        QVERIFY(result.tooLarge);
        QVERIFY(!QFileInfo::exists(partial));
    }

    // Cancelling mid-download cleans the partial file up.
    void streamDownloadAbortCleansPartial()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray payload = pattern(100 * 1024);
        OneShotServer server;
        server.respond = [&payload](QTcpSocket *socket) {
            socket->write(httpHeaders(payload.size()));
            socket->write(payload.left(10 * 1024));
            socket->flush();
        };
        QVERIFY(server.listen());
        const QString partial = dir.filePath(QStringLiteral("model.bin.part"));
        bool done = false;
        StreamDownload::Result result;
        auto *download = StreamDownload::Download::start(Network::shared(), QNetworkRequest(server.url()), partial,
                                                         1024 * 1024, this, [&](const StreamDownload::Result &r) {
                                                             result = r;
                                                             done = true;
                                                         });
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(partial).size() == 10 * 1024, 10000);
        download->abort();
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(!result.ok);
        QVERIFY(result.cancelled);
        QVERIFY(!QFileInfo::exists(partial));
        if (server.socket)
            server.socket->abort();
    }

    // A connection that drops mid-download is a plain failure and
    // leaves no partial file behind.
    void streamDownloadErrorCleansPartial()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray payload = pattern(100 * 1024);
        OneShotServer server;
        server.respond = [&payload](QTcpSocket *socket) {
            socket->write(httpHeaders(payload.size()));
            socket->write(payload.left(10 * 1024));
            socket->flush();
            socket->abort();
        };
        QVERIFY(server.listen());
        const QString partial = dir.filePath(QStringLiteral("package.zip.part"));
        bool done = false;
        StreamDownload::Result result;
        StreamDownload::Download::start(Network::shared(), QNetworkRequest(server.url()), partial, 1024 * 1024, this,
                                        [&](const StreamDownload::Result &r) {
                                            result = r;
                                            done = true;
                                        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(!result.ok);
        QVERIFY(!result.tooLarge);
        QVERIFY(!QFileInfo::exists(partial));
    }

    // A verified partial file replaces the previous file in one rename.
    void streamDownloadReplaceFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString partial = dir.filePath(QStringLiteral("model.bin.part"));
        const QString dest = dir.filePath(QStringLiteral("model.bin"));
        QVERIFY(writeFile(dest, "old model"));
        QVERIFY(writeFile(partial, "new model"));
        QString error;
        QVERIFY(StreamDownload::replaceFile(partial, dest, &error));
        QVERIFY(!QFileInfo::exists(partial));
        QFile file(dest);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("new model"));
        QVERIFY(!StreamDownload::replaceFile(partial, dest, &error));
        QVERIFY(!error.isEmpty());
    }

    // #185: packages are listed and extracted streamed from disk. A
    // multi-megabyte deflated entry lands intact, the entry file is
    // executable, the previous install is swapped out, and a damaged
    // package leaves the working install alone.
    void archiveStreamingZipExtract()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray big = pattern(5 * 1024 * 1024);
        const QByteArray manifest = "{\"id\":\"test.big\"}";
        const QString zipPath = dir.filePath(QStringLiteral("package.zip"));
        QVERIFY(writeFile(zipPath, makeZip({{QStringLiteral("plugin.json"), manifest, false},
                                            {QStringLiteral("data.bin"), big, true},
                                            {QStringLiteral("main.py"), QByteArray("print(1)"), false}})));
        QList<Archive::ZipEntry> entries;
        QString error;
        QVERIFY2(Archive::listZipEntries(zipPath, &entries, &error), qPrintable(error));
        QCOMPARE(entries.size(), 3);
        QCOMPARE(entries.at(1).plainSize, quint32(big.size()));
        QCOMPARE(Archive::readZipEntry(zipPath, entries.first(), &error), manifest);
        QFile zipBytes(zipPath);
        QVERIFY(zipBytes.open(QIODevice::ReadOnly));
        QCOMPARE(Archive::sha256OfFile(zipPath), sha256Hex(zipBytes.readAll()));
        zipBytes.close();

        const QString dest = dir.filePath(QStringLiteral("installed"));
        QVERIFY(QDir().mkpath(dest));
        QVERIFY(writeFile(dest + QStringLiteral("/stale.txt"), "old"));
        QVERIFY2(Archive::stageAndSwapZip(zipPath, entries, {}, dest, QStringLiteral("main.py"), &error),
                 qPrintable(error));
        QVERIFY(!QFileInfo::exists(dest + QStringLiteral("/stale.txt")));
        QCOMPARE(Archive::sha256OfFile(dest + QStringLiteral("/data.bin")), sha256Hex(big));
#ifndef Q_OS_WIN
        QVERIFY(QFileInfo(dest + QStringLiteral("/main.py")).permissions() & QFileDevice::ExeOwner);
#endif

        // Damaged deflate data: extraction fails, install stays intact.
        QFile zipFile(zipPath);
        QVERIFY(zipFile.open(QIODevice::ReadWrite));
        zipFile.seek(entries.at(1).dataOffset + 10);
        zipFile.write(QByteArray(64, '\xff'));
        zipFile.close();
        QVERIFY(!Archive::stageAndSwapZip(zipPath, entries, {}, dest, QStringLiteral("main.py"), &error));
        QCOMPARE(Archive::sha256OfFile(dest + QStringLiteral("/data.bin")), sha256Hex(big));

        // Unsafe paths are refused while listing.
        const QString evilPath = dir.filePath(QStringLiteral("evil.zip"));
        QVERIFY(writeFile(evilPath, makeZip({{QStringLiteral("../evil.txt"), QByteArray("x"), false}})));
        QVERIFY(!Archive::listZipEntries(evilPath, &entries, &error));

        // Checksum comparison for streamed hashes (#171 preserved).
        const QString sha = sha256Hex(big);
        QVERIFY(Archive::checksumMatches(sha, sha.toUpper(), true));
        QVERIFY(!Archive::checksumMatches(sha, QString(), true));
        QVERIFY(Archive::checksumMatches(sha, QString(), false));
        QVERIFY(!Archive::checksumMatches(sha, QStringLiteral("not-a-hash"), true));
        QVERIFY(!Archive::checksumMatches(QString(), sha, true));
    }
};

QTEST_GUILESS_MAIN(TestDownloads)
#include "tst_downloads.moc"
