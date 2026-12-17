#include "randomreader.h"

#include "bytesource.h"

#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QTimer>

FileRandomReader::FileRandomReader(const QString &path)
    : m_file(path)
{}

bool FileRandomReader::open()
{
    return m_file.open(QIODevice::ReadOnly | QIODevice::Unbuffered);
}

qint64 FileRandomReader::size()
{
    return m_file.size();
}

QVector<QByteArray> FileRandomReader::readMany(const QVector<Range> &ranges)
{
    QVector<QByteArray> out;
    out.reserve(ranges.size());
    for (const Range &r : ranges) {
        if (r.pos < 0 || r.len <= 0 || !m_file.seek(r.pos)) {
            out << QByteArray();
            continue;
        }
        out << m_file.read(r.len);
    }
    return out;
}

// ── HTTP ────────────────────────────────────────────────────────────────────

struct HttpRandomReader::Private {
    QUrl url;
    const std::atomic_bool *cancel = nullptr;
    QNetworkAccessManager nam;
    qint64 size = -2; // -2: not asked yet, -1: unknown
    bool rangesBroken = false;
};

HttpRandomReader::HttpRandomReader(const QUrl &url, const std::atomic_bool *cancel)
    : d(new Private)
{
    d->url = url;
    d->cancel = cancel;
    d->nam.setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
}

HttpRandomReader::~HttpRandomReader()
{
    delete d;
}

qint64 HttpRandomReader::size()
{
    if (d->size == -2) {
        const QByteArray probe = readAt(0, 1);
        if (probe.isEmpty())
            d->size = -1;
    }
    return d->size;
}

QVector<QByteArray> HttpRandomReader::readMany(const QVector<Range> &ranges)
{
    constexpr int kParallel = 6;
    QVector<QByteArray> out(ranges.size());
    if (d->rangesBroken)
        return out;

    QEventLoop loop;
    int next = 0;
    int running = 0;

    std::function<void()> launch = [&] {
        while (running < kParallel && next < ranges.size() && !(d->cancel && d->cancel->load())) {
            const int index = next++;
            const Range r = ranges[index];
            if (r.len <= 0 || (d->size >= 0 && r.pos >= d->size))
                continue;
            QNetworkRequest req = HttpByteSource::makeRequest(d->url, r.pos, r.pos + r.len - 1);
            QNetworkReply *reply = d->nam.get(req);
            ++running;
            QObject::connect(reply, &QNetworkReply::metaDataChanged, reply, [this, reply] {
                const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (status == 200) {
                    // The server ignores Range: reading on would download the whole file.
                    d->rangesBroken = true;
                    reply->abort();
                }
            });
            QObject::connect(reply, &QNetworkReply::finished, reply, [&, reply, index] {
                const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (reply->error() == QNetworkReply::NoError && status == 206) {
                    out[index] = reply->readAll();
                    if (d->size < 0)
                        d->size = HttpByteSource::totalFromContentRange(reply->rawHeader("Content-Range"));
                }
                reply->deleteLater();
                --running;
                launch();
                if (running == 0)
                    loop.quit();
            });
        }
        if (running == 0)
            loop.quit();
    };

    QTimer cancelPoll;
    cancelPoll.setInterval(100);
    QObject::connect(&cancelPoll, &QTimer::timeout, &loop, [&] {
        if (d->cancel && d->cancel->load()) {
            for (QNetworkReply *r : d->nam.findChildren<QNetworkReply *>())
                r->abort();
        }
    });
    cancelPoll.start();

    QTimer::singleShot(0, &loop, launch);
    loop.exec();
    return out;
}
