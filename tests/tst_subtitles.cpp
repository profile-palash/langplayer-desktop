#include "languages.h"
#include "subtitles.h"

#include <QTest>

class TestSubtitles : public QObject
{
    Q_OBJECT

private slots:
    void timestamps_data()
    {
        QTest::addColumn<QString>("raw");
        QTest::addColumn<qint64>("ms");
        QTest::newRow("srt") << "00:01:02,345" << qint64(62345);
        QTest::newRow("vtt") << "01:00:00.500" << qint64(3600500);
        QTest::newRow("vtt short") << "02:03.250" << qint64(123250);
        QTest::newRow("ass") << "0:00:05.12" << qint64(5120);
        QTest::newRow("spaces") << "  00:00:01,000 " << qint64(1000);
        QTest::newRow("garbage") << "soon" << qint64(0);
    }
    void timestamps()
    {
        QFETCH(QString, raw);
        QFETCH(qint64, ms);
        QCOMPARE(Subtitles::parseTimestamp(raw), ms);
    }

    void formatMs()
    {
        QCOMPARE(Subtitles::formatMs(0), QStringLiteral("00:00"));
        QCOMPARE(Subtitles::formatMs(65000), QStringLiteral("01:05"));
        QCOMPARE(Subtitles::formatMs(3723000), QStringLiteral("01:02:03"));
        QCOMPARE(Subtitles::formatMs(-5), QStringLiteral("00:00"));
    }

    void srt()
    {
        const QString text = QStringLiteral("\xFEFF"
                                            "1\r\n00:00:01,000 --> 00:00:02,500\r\n<i>Hello</i> &amp; welcome\r\n\r\n"
                                            "2\r\n00:00:03,000 --> 00:00:04,000\r\nSecond <b>line</b>\r\nwraps\r\n\r\n"
                                            "3\r\n00:00:05,000 --> 00:00:06,000\r\n<font color=\"red\"></font>\r\n");
        const CueList cues = Subtitles::parse(text, QStringLiteral("movie.srt"));
        QCOMPARE(cues.size(), 2);
        QCOMPARE(cues[0].startMs, 1000);
        QCOMPARE(cues[0].endMs, 2500);
        QCOMPARE(cues[0].text, QStringLiteral("Hello & welcome"));
        QCOMPARE(cues[1].text, QStringLiteral("Second line\nwraps"));
        QCOMPARE(cues[0].id, 1);
        QCOMPARE(cues[1].id, 2);
    }

    void vtt()
    {
        const QString text = QStringLiteral("WEBVTT\n\nNOTE a comment\n\n"
                                            "intro\n00:00:02.000 --> 00:00:03.000 align:start position:10%\n"
                                            "<v Anna>Hi there</v>\n\n"
                                            "00:01.000 --> 00:01.800\nFirst\n");
        const CueList cues = Subtitles::parse(text, QStringLiteral("talk.vtt"));
        QCOMPARE(cues.size(), 2);
        QCOMPARE(cues[0].text, QStringLiteral("First"));
        QCOMPARE(cues[0].startMs, 1000);
        QCOMPARE(cues[1].text, QStringLiteral("Hi there"));
        QCOMPARE(cues[1].endMs, 3000);
    }

    void ass()
    {
        const QString text = QStringLiteral(
            "[Script Info]\nTitle: test\n\n[V4+ Styles]\nFormat: Name, Fontname\nStyle: Default,Arial\n\n"
            "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
            "Dialogue: 0,0:00:02.00,0:00:04.00,Default,,0,0,0,,{\\i1}Hello,{\\i0} world\\Nsecond line\n"
            "Comment: 0,0:00:03.00,0:00:04.00,Default,,0,0,0,,ignored\n"
            "Dialogue: 0,0:00:01.00,0:00:01.50,Default,,0,0,0,,First\\hone\n");
        const CueList cues = Subtitles::parse(text, QStringLiteral("anime.ass"));
        QCOMPARE(cues.size(), 2);
        QCOMPARE(cues[0].text, QStringLiteral("First one"));
        QCOMPARE(cues[1].text, QStringLiteral("Hello, world\nsecond line"));
        QCOMPARE(cues[1].startMs, 2000);
        QCOMPARE(cues[1].endMs, 4000);
    }

    void assBlockPrefix()
    {
        QCOMPARE(Subtitles::stripAssBlockPrefix(QStringLiteral("12,0,Default,,0,0,0,,Text, with comma")),
                 QStringLiteral("Text, with comma"));
        QCOMPARE(Subtitles::stripAssBlockPrefix(QStringLiteral("plain")), QStringLiteral("plain"));
    }

    void shortCuesGetMinimumLength()
    {
        const CueList cues = Subtitles::parse(QStringLiteral("1\n00:00:01,000 --> 00:00:01,000\nBlink\n"), "a.srt");
        QCOMPARE(cues.size(), 1);
        QCOMPARE(cues[0].endMs, 1400);
    }

    void decode()
    {
        QCOMPARE(Subtitles::decode(QByteArray("caf\xc3\xa9")), QStringLiteral("café"));
        QCOMPARE(Subtitles::decode(QByteArray("\xef\xbb\xbf"
                                              "abc")),
                 QStringLiteral("abc"));
        const QByteArray utf16("\xff\xfe"
                               "h\0i\0",
                               6);
        QCOMPARE(Subtitles::decode(utf16), QStringLiteral("hi"));
    }

    void findCueAt()
    {
        CueList cues;
        cues << Cue{1, 1000, 2000, "a"} << Cue{2, 3000, 6000, "b"} << Cue{3, 4000, 5000, "c"};
        QCOMPARE(Subtitles::findCueAt(cues, 500), -1);
        QCOMPARE(Subtitles::findCueAt(cues, 1000), 0);
        QCOMPARE(Subtitles::findCueAt(cues, 2000), 0);
        QCOMPARE(Subtitles::findCueAt(cues, 2500), -1);
        QCOMPARE(Subtitles::findCueAt(cues, 3500), 1);
        QCOMPARE(Subtitles::findCueAt(cues, 4500), 2); // overlapping: the later cue wins
        QCOMPARE(Subtitles::findCueAt(cues, 5500), 1); // back to the longer one
        QCOMPARE(Subtitles::findCueAt(cues, 9000), -1);
        QCOMPARE(Subtitles::findCueAt({}, 0), -1);
    }

    void tokenize_data()
    {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QStringList>("words");
        QTest::newRow("english") << "Don't stop, Mr. Smith!" << QStringList{"Don't", "stop", "Mr", "Smith"};
        QTest::newRow("german") << "Grüß Gott, wie geht's?" << QStringList{"Grüß", "Gott", "wie", "geht's"};
        QTest::newRow("numbers") << "Room 101" << QStringList{"Room", "101"};
        QTest::newRow("russian") << "Привет, мир" << QStringList{"Привет", "мир"};
        QTest::newRow("empty") << "" << QStringList{};
    }
    void tokenize()
    {
        QFETCH(QString, line);
        QFETCH(QStringList, words);
        QStringList got;
        QString joined;
        for (const Token &t : Subtitles::tokenize(line)) {
            if (t.isWord)
                got << t.text;
            joined += t.text;
        }
        QCOMPARE(got, words);
        QCOMPARE(joined, line); // nothing is lost between tokens
    }

    void wordHtml()
    {
        const QString html = Subtitles::wordHtml(QStringLiteral("a <b>\nc"), 1, "red", "#ffffff");
        QCOMPARE(html.count(QStringLiteral("<a href=")), 3);
        QVERIFY(html.contains(QStringLiteral("<a href=\"0\"")));
        QVERIFY(html.contains(QStringLiteral("&lt;")));
        QVERIFY(html.contains(QStringLiteral("<br/>")));
        QVERIFY(html.contains(QStringLiteral("background-color:red\">b</span>")));
        QVERIFY(html.contains(QStringLiteral("color:#ffffff")));

        QCOMPARE(Subtitles::wordAt(QStringLiteral("a <b>\nc"), 0), QStringLiteral("a"));
        QCOMPARE(Subtitles::wordAt(QStringLiteral("a <b>\nc"), 2), QStringLiteral("c"));
        QCOMPARE(Subtitles::wordAt(QStringLiteral("a <b>\nc"), 3), QString());
    }

    void hlsPlaylistSegments()
    {
        // YouTube auto-generated captions: the subtitle URL is an HLS
        // playlist whose segments are the actual VTT files.
        const QString playlist = QStringLiteral("#EXTM3U\n#EXT-X-VERSION:3\n#EXTINF:600,\n"
                                                "https://www.youtube.com/api/timedtext?fmt=vtt&range=0-600\n"
                                                "#EXTINF:83,\nseg2.vtt\n#EXT-X-ENDLIST\n");
        const QStringList urls =
            Subtitles::hlsSegmentUrls(playlist, QUrl(QStringLiteral("https://example.com/subs/list.m3u8")));
        QCOMPARE(urls.size(), 2);
        QCOMPARE(urls[0], QStringLiteral("https://www.youtube.com/api/timedtext?fmt=vtt&range=0-600"));
        QCOMPARE(urls[1], QStringLiteral("https://example.com/subs/seg2.vtt"));
        // A real subtitle file is not a playlist.
        QVERIFY(Subtitles::hlsSegmentUrls(QStringLiteral("WEBVTT\n\n00:01.000 --> 00:02.000\nHi\n"),
                                          QUrl(QStringLiteral("https://example.com/a.vtt")))
                    .isEmpty());
        // Non-web segment schemes are refused.
        QVERIFY(Subtitles::hlsSegmentUrls(QStringLiteral("#EXTM3U\nfile:///etc/passwd\n"),
                                          QUrl(QStringLiteral("https://example.com/list.m3u8")))
                    .isEmpty());
        // Concatenated segments parse as one subtitle track.
        const QString joined = QStringLiteral("WEBVTT\n\n00:00:01.000 --> 00:00:02.000\nOne\n\n"
                                              "WEBVTT\n\n00:10:01.000 --> 00:10:02.000\nTwo\n");
        const CueList cues = Subtitles::parse(joined, QStringLiteral("auto.srt"));
        QCOMPARE(cues.size(), 2);
        QCOMPARE(cues[1].startMs, 601000);
    }

    void languages()
    {
        QVERIFY(Languages::all().size() > 20);
        QVERIFY(Languages::indexOf(QStringLiteral("es")) >= 0);
        QVERIFY(Languages::sameLanguage(QStringLiteral("eng"), QStringLiteral("en")));
        QVERIFY(Languages::sameLanguage(QStringLiteral("spa"), QStringLiteral("es")));
        QVERIFY(!Languages::sameLanguage(QStringLiteral("fre"), QStringLiteral("de")));
    }
};

QTEST_GUILESS_MAIN(TestSubtitles)
#include "tst_subtitles.moc"
