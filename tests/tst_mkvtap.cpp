#include "mkvbuilder.h"
#include "mkvtap.h"
#include "randomreader.h"

#include <QSignalSpy>
#include <QTemporaryFile>
#include <QTest>

namespace {

const QVector<Mkv::Sub> kSubs = {
    {1000, 1500, "Hello there"},
    {3500, 1000, "<i>How</i> are you?"},
    {7000, 2000, "Fine, thanks"},
    {12500, 800, "Bye"},
};

// Reads from memory and records every range it was asked for.
class MemoryReader final : public RandomReader
{
public:
    explicit MemoryReader(QByteArray data, bool local)
        : m_data(std::move(data))
        , m_local(local)
    {}
    qint64 size() override { return m_data.size(); }
    QVector<QByteArray> readMany(const QVector<Range> &ranges) override
    {
        QVector<QByteArray> out;
        for (const Range &r : ranges) {
            bytesRead += std::min<qint64>(r.len, std::max<qint64>(0, m_data.size() - r.pos));
            out << m_data.mid(r.pos, r.len);
        }
        return out;
    }
    bool isLocal() const override { return m_local; }
    qint64 bytesRead = 0;

private:
    QByteArray m_data;
    bool m_local;
};

QStringList texts(const CueList &cues)
{
    QStringList out;
    for (const Cue &c : cues)
        out << c.text;
    return out;
}

CueList sorted(CueList cues)
{
    std::sort(cues.begin(), cues.end(), [](const Cue &a, const Cue &b) { return a.startMs < b.startMs; });
    return cues;
}

const QStringList kTexts = {"Hello there", "How are you?", "Fine, thanks", "Bye"};

} // namespace

class TestMkvTap : public QObject
{
    Q_OBJECT

private slots:
    void feedWholeFileInChunks_data()
    {
        QTest::addColumn<int>("chunk");
        QTest::newRow("1 byte") << 1;
        QTest::newRow("7 bytes") << 7;
        QTest::newRow("4 KiB") << 4096;
        QTest::newRow("whole") << (1 << 30);
    }
    void feedWholeFileInChunks()
    {
        QFETCH(int, chunk);
        const Mkv::Built mkv = Mkv::build(kSubs);
        auto tap = MkvTap::create();
        QSignalSpy tracks(tap.get(), &MkvTap::tracksParsed);
        QSignalSpy changed(tap.get(), &MkvTap::cuesChanged);
        for (qint64 at = 0; at < mkv.data.size(); at += chunk)
            tap->feed(at, mkv.data.constData() + at, std::min<qint64>(chunk, mkv.data.size() - at));

        QCOMPARE(tap->isMatroska(), std::optional<bool>(true));
        QCOMPARE(tap->textTracks(), QList<int>{2});
        const CueList cues = sorted(tap->cues(2));
        QCOMPARE(texts(cues), kTexts);
        QCOMPARE(cues[0].startMs, 1000);
        QCOMPARE(cues[0].endMs, 2500);
        QCOMPARE(cues[3].startMs, 12500);

        QTRY_COMPARE(tracks.count(), 1);
        QTRY_VERIFY(changed.count() >= 1);
        QCOMPARE(changed.last().first().value<QList<int>>(), QList<int>{2});
    }

    void outOfOrderRanges()
    {
        // mpv reads the header, then jumps to the middle of the file (a seek), then goes back.
        const Mkv::Built mkv = Mkv::build(kSubs);
        auto tap = MkvTap::create();
        const qint64 headerEnd = mkv.clusterOffsets.first() + 10;
        const qint64 middle = mkv.clusterOffsets[3] - 777; // inside the cluster before the 7 s one
        tap->feed(0, mkv.data.constData(), headerEnd);
        tap->feed(middle, mkv.data.constData() + middle, mkv.data.size() - middle);
        QCOMPARE(texts(sorted(tap->cues(2))), (QStringList{"Fine, thanks", "Bye"}));

        tap->feed(headerEnd, mkv.data.constData() + headerEnd, middle - headerEnd);
        QCOMPARE(texts(sorted(tap->cues(2))), kTexts);
    }

    void repeatedBytesDoNotDuplicate()
    {
        const Mkv::Built mkv = Mkv::build(kSubs);
        auto tap = MkvTap::create();
        tap->feed(0, mkv.data.constData(), mkv.data.size());
        tap->feed(0, mkv.data.constData(), mkv.data.size());
        tap->feed(mkv.clusterOffsets[1], mkv.data.constData() + mkv.clusterOffsets[1],
                  mkv.data.size() - mkv.clusterOffsets[1]);
        QCOMPARE(tap->cues(2).size(), kSubs.size());
    }

    void notMatroska()
    {
        auto tap = MkvTap::create();
        const QByteArray mp4("\x00\x00\x00\x18"
                             "ftypmp42",
                             12);
        tap->feed(0, mp4.constData(), mp4.size());
        QCOMPARE(tap->isMatroska(), std::optional<bool>(false));
        MemoryReader reader(mp4, true);
        std::atomic_bool cancel = false;
        QCOMPARE(tap->scan(reader, cancel, true), MkvTap::ScanResult::NotMatroska);
    }

    void assTrack()
    {
        Mkv::Options o;
        o.codec = "S_TEXT/ASS";
        const QVector<Mkv::Sub> subs = {{2000, 1000, "3,0,Default,,0,0,0,,{\\an8}Top\\Nline"}};
        const Mkv::Built mkv = Mkv::build(subs, o);
        auto tap = MkvTap::create();
        tap->feed(0, mkv.data.constData(), mkv.data.size());
        QCOMPARE(texts(tap->cues(2)), QStringList{"Top\nline"});
    }

    void compression_data()
    {
        QTest::addColumn<int>("algo");
        QTest::newRow("zlib") << 0;
        QTest::newRow("header stripping") << 3;
    }
    void compression()
    {
        QFETCH(int, algo);
        Mkv::Options o;
        o.compression = algo;
        o.stripped = "Fi";
        const QVector<Mkv::Sub> subs = {{1000, 1000, "Fine weather"}, {3000, 1000, "Five more"}};
        const Mkv::Built mkv = Mkv::build(subs, o);
        auto tap = MkvTap::create();
        tap->feed(0, mkv.data.constData(), mkv.data.size());
        QCOMPARE(texts(sorted(tap->cues(2))), (QStringList{"Fine weather", "Five more"}));
    }

    void scanThroughIndex()
    {
        Mkv::Options o;
        o.fillerBytes = 200000;
        const Mkv::Built mkv = Mkv::build(kSubs, o);
        auto tap = MkvTap::create();
        MemoryReader reader(mkv.data, false);
        std::atomic_bool cancel = false;
        QCOMPARE(tap->scan(reader, cancel, false), MkvTap::ScanResult::IndexComplete);
        const CueList cues = sorted(tap->cues(2));
        QCOMPARE(texts(cues), kTexts);
        QCOMPARE(cues[1].startMs, 3500);
        QCOMPARE(cues[1].endMs, 4500);
        // Only headers, the index and the subtitle blocks are read, not the video.
        QVERIFY2(reader.bytesRead < mkv.data.size() / 4,
                 qPrintable(QStringLiteral("read %1 of %2").arg(reader.bytesRead).arg(mkv.data.size())));
    }

    void scanThenFeedDoesNotDuplicate()
    {
        const Mkv::Built mkv = Mkv::build(kSubs);
        auto tap = MkvTap::create();
        MemoryReader reader(mkv.data, false);
        std::atomic_bool cancel = false;
        tap->scan(reader, cancel, false);
        tap->feed(0, mkv.data.constData(), mkv.data.size());
        QCOMPARE(tap->cues(2).size(), kSubs.size());
    }

    void scanWithoutRelativePositions()
    {
        Mkv::Options o;
        o.relativePositions = false;
        const Mkv::Built mkv = Mkv::build(kSubs, o);
        auto tap = MkvTap::create();
        MemoryReader reader(mkv.data, true);
        std::atomic_bool cancel = false;
        QCOMPARE(tap->scan(reader, cancel, true), MkvTap::ScanResult::IndexComplete);
        QCOMPARE(texts(sorted(tap->cues(2))), kTexts);
    }

    void scanWithoutIndex()
    {
        Mkv::Options o;
        o.withIndex = false;
        const Mkv::Built mkv = Mkv::build(kSubs, o);

        auto remote = MkvTap::create();
        MemoryReader network(mkv.data, false);
        std::atomic_bool cancel = false;
        QCOMPARE(remote->scan(network, cancel, false), MkvTap::ScanResult::NoIndex);
        QVERIFY(remote->cues(2).isEmpty());

        auto local = MkvTap::create();
        MemoryReader disk(mkv.data, true);
        QCOMPARE(local->scan(disk, cancel, true), MkvTap::ScanResult::WalkComplete);
        QCOMPARE(texts(sorted(local->cues(2))), kTexts);
    }

    void scanCancelled()
    {
        const Mkv::Built mkv = Mkv::build(kSubs);
        auto tap = MkvTap::create();
        MemoryReader reader(mkv.data, false);
        std::atomic_bool cancel = true;
        QCOMPARE(tap->scan(reader, cancel, true), MkvTap::ScanResult::Cancelled);
    }

    void scanLocalFile()
    {
        const Mkv::Built mkv = Mkv::build(kSubs);
        QTemporaryFile file;
        QVERIFY(file.open());
        file.write(mkv.data);
        file.flush();
        FileRandomReader reader(file.fileName());
        QVERIFY(reader.open());
        QCOMPARE(reader.size(), mkv.data.size());
        auto tap = MkvTap::create();
        std::atomic_bool cancel = false;
        QCOMPARE(tap->scan(reader, cancel, true), MkvTap::ScanResult::IndexComplete);
        QCOMPARE(texts(sorted(tap->cues(2))), kTexts);
    }

    void garbageDoesNotCrash()
    {
        const Mkv::Built mkv = Mkv::build(kSubs);
        QByteArray broken = mkv.data;
        for (qint64 i = mkv.clusterOffsets[1]; i < broken.size(); i += 97)
            broken[i] = char(broken[i] ^ 0x5a);
        auto tap = MkvTap::create();
        tap->feed(0, broken.constData(), broken.size());
        MemoryReader reader(broken, true);
        std::atomic_bool cancel = false;
        tap->scan(reader, cancel, true);
        QVERIFY(tap->cues(2).size() <= kSubs.size() * 2);
    }
};

QTEST_GUILESS_MAIN(TestMkvTap)
#include "tst_mkvtap.moc"
