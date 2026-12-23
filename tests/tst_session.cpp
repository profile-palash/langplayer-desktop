#include "session.h"
#include "ytdlp.h"

#include <QSignalSpy>
#include <QStandardPaths>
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
        QStandardPaths::setTestModeEnabled(true);
        std::setlocale(LC_NUMERIC, "C");
    }

    void ytDlpDetection()
    {
        QVERIFY(YtDlp::needsYtDlp(QStringLiteral("https://www.youtube.com/watch?v=abc")));
        QVERIFY(YtDlp::needsYtDlp(QStringLiteral("https://youtu.be/abc")));
        QVERIFY(!YtDlp::needsYtDlp(QStringLiteral("https://example.com/movie.mp4")));
        QVERIFY(!YtDlp::needsYtDlp(QStringLiteral("https://vimeo.com/123")));
        QVERIFY(!YtDlp::needsYtDlp(QStringLiteral("/home/user/movie.mkv")));
        qputenv("LANGPLAYER_YTDLP_PATH", "/nonexistent/yt-dlp");
        QVERIFY(YtDlp::find().isEmpty());
        qunsetenv("LANGPLAYER_YTDLP_PATH");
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
