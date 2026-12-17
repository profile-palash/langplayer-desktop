#include "streamregistry.h"

#include "bytesource.h"
#include "mkvtap.h"

#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QUrl>

#include <mpv/client.h>
#include <mpv/stream_cb.h>

#include <atomic>

namespace {

struct Spec {
    QString location;
    bool isUrl = false;
    std::shared_ptr<MkvTap> tap;
    QMutex errorMutex;
    QString lastError;

    void setError(const QString &e)
    {
        QMutexLocker lock(&errorMutex);
        lastError = e;
    }
};

struct Stream {
    std::shared_ptr<Spec> spec;
    std::unique_ptr<ByteSource> source;
    qint64 pos = 0;
};

QMutex g_mutex;
QHash<QString, std::shared_ptr<Spec>> g_specs;
std::atomic<quint64> g_nextId{1};

int64_t readFn(void *cookie, char *buf, uint64_t nbytes)
{
    auto *s = static_cast<Stream *>(cookie);
    const qint64 n = s->source->read(buf, qint64(nbytes));
    if (n > 0) {
        if (s->spec->tap)
            s->spec->tap->feed(s->pos, buf, n);
        s->pos += n;
    } else if (n < 0) {
        s->spec->setError(s->source->errorString());
    }
    return n;
}

int64_t seekFn(void *cookie, int64_t offset)
{
    auto *s = static_cast<Stream *>(cookie);
    if (!s->source->seekable() && offset != s->pos)
        return MPV_ERROR_UNSUPPORTED;
    if (!s->source->seek(offset))
        return MPV_ERROR_GENERIC;
    s->pos = offset;
    return offset;
}

int64_t sizeFn(void *cookie)
{
    const qint64 size = static_cast<Stream *>(cookie)->source->size();
    return size >= 0 ? size : int64_t(MPV_ERROR_UNSUPPORTED);
}

void closeFn(void *cookie)
{
    delete static_cast<Stream *>(cookie);
}

void cancelFn(void *cookie)
{
    static_cast<Stream *>(cookie)->source->cancel();
}

} // namespace

namespace StreamRegistry {

QString add(const QString &location, bool isUrl, std::shared_ptr<MkvTap> tap)
{
    auto spec = std::make_shared<Spec>();
    spec->location = location;
    spec->isUrl = isUrl;
    spec->tap = std::move(tap);
    const QString uri = QStringLiteral("%1://%2").arg(QLatin1String(kProtocol)).arg(g_nextId++);
    QMutexLocker lock(&g_mutex);
    g_specs.insert(uri, spec);
    return uri;
}

void remove(const QString &uri)
{
    QMutexLocker lock(&g_mutex);
    g_specs.remove(uri);
}

QString lastError(const QString &uri)
{
    std::shared_ptr<Spec> spec;
    {
        QMutexLocker lock(&g_mutex);
        spec = g_specs.value(uri);
    }
    if (!spec)
        return {};
    QMutexLocker lock(&spec->errorMutex);
    return spec->lastError;
}

int openCallback(void *, char *uri, mpv_stream_cb_info *info)
{
    std::shared_ptr<Spec> spec;
    {
        QMutexLocker lock(&g_mutex);
        spec = g_specs.value(QString::fromUtf8(uri));
    }
    if (!spec)
        return MPV_ERROR_LOADING_FAILED;

    auto stream = std::make_unique<Stream>();
    stream->spec = spec;
    if (spec->isUrl)
        stream->source = std::make_unique<HttpByteSource>(QUrl(spec->location));
    else
        stream->source = std::make_unique<FileByteSource>(spec->location);

    QString error;
    if (!stream->source->open(&error)) {
        spec->setError(error);
        return MPV_ERROR_LOADING_FAILED;
    }

    info->cookie = stream.release();
    info->read_fn = readFn;
    info->seek_fn = seekFn;
    info->size_fn = sizeFn;
    info->close_fn = closeFn;
    info->cancel_fn = cancelFn;
    return 0;
}

} // namespace StreamRegistry
