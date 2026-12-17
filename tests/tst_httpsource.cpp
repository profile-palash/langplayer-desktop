#include "bytesource.h"
#include "mkvbuilder.h"
#include "mkvtap.h"
#include "randomreader.h"
#include "rangeserver.h"

#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QTest>

#include <thread>

namespace {

QByteArray randomBytes(qint64 size)
{
    QByteArray out(size, Qt::Uninitialized);
    QRandomGenerator gen(1234);
    gen.fillRange(reinterpret_cast<quint32 *>(out.data()), size / 4);
    return out;
}

QByteArray readAll(ByteSource &src, qint64 chunk = 64 * 1024)
{
    QByteArray out;
    QByteArray buf(chunk, Qt::Uninitialized);
    for (;;) {
        const qint64 n = src.read(buf.data(), chunk);
        if (n <= 0)
            break;
        out.append(buf.constData(), n);
    }
    return out;
}

QByteArray readExactly(ByteSource &src, qint64 len)
{
    QByteArray out;
    QByteArray buf(len, Qt::Uninitialized);
    while (out.size() < len) {
        const qint64 n = src.read(buf.data(), len - out.size());
        if (n <= 0)
            break;
        out.append(buf.constData(), n);
    }
    return out;
}

const qint64 kSize = 12 * 1024 * 1024 + 123;

} // namespace

class TestHttpSource : public QObject
{
    Q_OBJECT

private slots:
    void helpers()
    {
        QCOMPARE(HttpByteSource::totalFromContentRange("bytes 0-99/1234"), 1234);
        QCOMPARE(HttpByteSource::totalFromContentRange("bytes 0-99/*"), -1);
        QCOMPARE(HttpByteSource::totalFromContentRange(""), -1);
        const QNetworkRequest req = HttpByteSource::makeRequest(QUrl("http://x/y"), 10, 19);
        QCOMPARE(req.rawHeader("Range"), QByteArray("bytes=10-19"));
        QCOMPARE(req.rawHeader("Accept-Encoding"), QByteArray("identity"));
        QCOMPARE(req.transferTimeout(), 0);
        QCOMPARE(HttpByteSource::makeRequest(QUrl("http://x/y"), 5).rawHeader("Range"), QByteArray("bytes=5-"));
    }

    void readsWholeFile()
    {
        const QByteArray data = randomBytes(kSize);
        RangeServer server(data);
        HttpByteSource src(server.url());
        QString error;
        QVERIFY2(src.open(&error), qPrintable(error));
        QCOMPARE(src.size(), kSize);
        QVERIFY(src.seekable());
        const QByteArray got = readAll(src);
        QCOMPARE(got.size(), data.size());
        QVERIFY(got == data);
        QCOMPARE(src.read(nullptr, 0), 0);
        QCOMPARE(server.requests(), 1);
    }

    void seeks()
    {
        const QByteArray data = randomBytes(kSize);
        RangeServer server(data);
        HttpByteSource src(server.url());
        QVERIFY(src.open(nullptr));

        const qint64 positions[] = {
            0,             // start
            4000,          // forward, inside what's buffered
            4000 + 300000, // small forward skip
            9000000,       // far forward: new request
            100,           // backward: new request
            kSize - 500,   // near the end
            kSize - 500,   // same place
        };
        for (qint64 pos : positions) {
            QVERIFY(src.seek(pos));
            const qint64 len = std::min<qint64>(2000, kSize - pos);
            QCOMPARE(readExactly(src, len), data.mid(pos, len));
        }
        QVERIFY(src.seek(kSize));
        char c;
        QCOMPARE(src.read(&c, 1), 0);
    }

    void skipWhileBufferIsFull()
    {
        const QByteArray data = randomBytes(kSize);
        RangeServer server(data);
        HttpByteSource src(server.url());
        QVERIFY(src.open(nullptr));
        QCOMPARE(readExactly(src, 10), data.left(10));
        // Let the worker fill the buffer to its high-water mark and pause.
        QTest::qWait(500);
        const qint64 pos = 10 + HttpByteSource::kHighWater + 512 * 1024;
        QVERIFY(src.seek(pos));
        QElapsedTimer timer;
        timer.start();
        QCOMPARE(readExactly(src, 4096), data.mid(pos, 4096));
        QVERIFY(timer.elapsed() < 5000);
        QCOMPARE(server.requests(), 1);
    }

    void resumesAfterDroppedConnection()
    {
        const QByteArray data = randomBytes(kSize);
        RangeServer::Config config;
        config.dropFirstAfter = 300000;
        RangeServer server(data, config);
        HttpByteSource src(server.url());
        QVERIFY(src.open(nullptr));
        const QByteArray got = readAll(src);
        QCOMPARE(got.size(), data.size());
        QVERIFY(got == data);
        QVERIFY(server.requests() >= 2);
        QVERIFY(server.rangeHeaders().at(1).startsWith("bytes=300000-"));
    }

    void serverWithoutRanges()
    {
        const QByteArray data = randomBytes(2 * 1024 * 1024);
        RangeServer::Config config;
        config.ranges = false;
        RangeServer server(data, config);
        HttpByteSource src(server.url());
        QVERIFY(src.open(nullptr));
        QVERIFY(!src.seekable());
        QCOMPARE(src.size(), data.size());
        QVERIFY(!src.seek(1000));
        QVERIFY(readAll(src) == data);
    }

    void httpError()
    {
        RangeServer::Config config;
        config.status = 404;
        RangeServer server({}, config);
        HttpByteSource src(server.url());
        QString error;
        QVERIFY(!src.open(&error));
        QVERIFY2(error.contains(QStringLiteral("404")), qPrintable(error));
    }

    void cancelUnblocksRead()
    {
        RangeServer::Config config;
        config.stall = true;
        RangeServer server(randomBytes(1024), config);
        HttpByteSource src(server.url());
        QVERIFY(src.open(nullptr));
        std::thread canceller([&src] {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            src.cancel();
        });
        QElapsedTimer timer;
        timer.start();
        char buf[16];
        QCOMPARE(src.read(buf, sizeof buf), -1);
        QVERIFY(timer.elapsed() < 5000);
        canceller.join();
        QVERIFY(!src.seek(0));
    }

    void randomReader()
    {
        const QByteArray data = randomBytes(kSize);
        RangeServer server(data);
        std::atomic_bool cancel = false;
        HttpRandomReader reader(server.url(), &cancel);
        QCOMPARE(reader.size(), kSize);
        QVector<RandomReader::Range> ranges;
        for (int i = 0; i < 20; ++i)
            ranges << RandomReader::Range{qint64(i) * 500000 + 7, 1000 + i};
        ranges << RandomReader::Range{kSize - 10, 100}; // runs past the end
        const QVector<QByteArray> got = reader.readMany(ranges);
        QCOMPARE(got.size(), ranges.size());
        for (int i = 0; i < ranges.size(); ++i)
            QCOMPARE(got[i], data.mid(ranges[i].pos, ranges[i].len));
    }

    void randomReaderWithoutRanges()
    {
        RangeServer::Config config;
        config.ranges = false;
        RangeServer server(randomBytes(4 * 1024 * 1024), config);
        std::atomic_bool cancel = false;
        HttpRandomReader reader(server.url(), &cancel);
        QCOMPARE(reader.size(), -1);
        QVERIFY(reader.readAt(1000, 10).isEmpty());
    }

    void scanOverHttp()
    {
        const QVector<Mkv::Sub> subs = {{1000, 1000, "Uno"}, {5000, 1000, "Dos"}, {9000, 1000, "Tres"}};
        Mkv::Options o;
        o.fillerBytes = 200000;
        const Mkv::Built mkv = Mkv::build(subs, o);
        RangeServer server(mkv.data);
        std::atomic_bool cancel = false;
        HttpRandomReader reader(server.url(), &cancel);
        auto tap = MkvTap::create();
        QCOMPARE(tap->scan(reader, cancel, false), MkvTap::ScanResult::IndexComplete);
        QCOMPARE(tap->cues(2).size(), 3);
    }
};

QTEST_GUILESS_MAIN(TestHttpSource)
#include "tst_httpsource.moc"
