#include "appsettings.h"
#include "plugins.h"
#include "session.h"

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

        Plugins plugins;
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
        // The real title arrives after the video loads and replaces "watch" in history.
        settings->setRecentTitle(url, QStringLiteral("Big Buck Bunny"));
        QCOMPARE(settings->recentLabel(url), QStringLiteral("Big Buck Bunny"));
        QCOMPARE(settings->recent().first(), url);
        // A dropped local file is recorded by its file name.
        settings->addRecent(QStringLiteral("/movies/Film.mkv"));
        QCOMPARE(settings->recent().first(), QStringLiteral("/movies/Film.mkv"));
        QCOMPARE(settings->recentLabel(QStringLiteral("/movies/Film.mkv")), QStringLiteral("Film.mkv"));
        QCOMPARE(settings->recentSource(url), QStringLiteral("YouTube"));
        QCOMPARE(settings->recentSource(QStringLiteral("https://example.com/movie.mp4")), QStringLiteral("Web"));
        QCOMPARE(settings->recentSource(QStringLiteral("/movies/Film.mkv")), QStringLiteral("Local"));
        // Failed opens are removed again, titles included.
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
