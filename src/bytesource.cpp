#include "bytesource.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>

#include <cstring>

// ── Local files ─────────────────────────────────────────────────────────────

FileByteSource::FileByteSource(const QString &path)
    : m_file(path)
{}

bool FileByteSource::open(QString *error)
{
    if (m_file.open(QIODevice::ReadOnly))
        return true;
    if (error)
        *error = m_file.errorString();
    return false;
}

qint64 FileByteSource::read(char *buf, qint64 maxLen)
{
    return m_file.read(buf, maxLen);
}

bool FileByteSource::seek(qint64 pos)
{
    return m_file.seek(pos);
}

qint64 FileByteSource::size() const
{
    return m_file.size();
}

// ── HTTP ────────────────────────────────────────────────────────────────────

class HttpWorker : public QObject
{
    Q_OBJECT

public:
    explicit HttpWorker(HttpByteSource *source)
        : m_src(source)
    {}

    Q_INVOKABLE void start(qint64 pos, int generation)
    {
        if (!m_nam) {
            m_nam = new QNetworkAccessManager(this);
            m_nam->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
        }
        dropReply();
        m_generation = generation;
        m_requestPos = pos;
        m_received = 0;
        m_finishedPending = false;

        QNetworkRequest req = HttpByteSource::makeRequest(m_src->m_url, pos);
        m_reply = m_nam->get(req);
        // Keeps unread data in the socket rather than in Qt's buffer, so a full buffer slows TCP down.
        m_reply->setReadBufferSize(1024 * 1024);
        connect(m_reply, &QNetworkReply::metaDataChanged, this, &HttpWorker::onHeaders);
        connect(m_reply, &QNetworkReply::readyRead, this, &HttpWorker::pump);
        connect(m_reply, &QNetworkReply::finished, this, &HttpWorker::onFinished);
    }

    Q_INVOKABLE void pump()
    {
        if (!m_reply)
            return;
        QMutexLocker lock(&m_src->m_mutex);
        if (m_generation != m_src->m_generation)
            return;
        for (;;) {
            const qint64 room = HttpByteSource::kHighWater - m_src->availableLocked();
            if (room <= 0) {
                m_src->m_paused = true;
                break;
            }
            const qint64 avail = m_reply->bytesAvailable();
            if (avail <= 0)
                break;
            const QByteArray chunk = m_reply->read(std::min(room, avail));
            if (chunk.isEmpty())
                break;
            m_received += chunk.size();
            m_retries = 0; // Progress clears the drop budget for the next failure.
            qsizetype from = 0;
            if (m_src->m_skip > 0) {
                from = qsizetype(std::min<qint64>(m_src->m_skip, chunk.size()));
                m_src->m_skip -= from;
            }
            if (from < chunk.size())
                m_src->m_buf.append(chunk.constData() + from, chunk.size() - from);
            m_src->m_cond.wakeAll();
        }
        if (m_finishedPending && m_reply->bytesAvailable() == 0) {
            const qint64 next = m_requestPos + m_received;
            if (m_src->m_rangeOk && m_src->m_size >= 0 && next < m_src->m_size) {
                // A clean close before the end of the file — resume with a new Range request.
                const int generation = m_generation;
                lock.unlock();
                dropReply();
                start(next, generation);
                return;
            }
            m_src->m_eof = true;
            m_src->m_cond.wakeAll();
            lock.unlock();
            dropReply();
        }
    }

    Q_INVOKABLE void stop()
    {
        dropReply();
        delete m_nam;
        m_nam = nullptr;
    }

private:
    void onHeaders()
    {
        QMutexLocker lock(&m_src->m_mutex);
        if (m_generation != m_src->m_generation || !m_reply)
            return;
        const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 0)
            return; // not an HTTP response yet
        if (status >= 400) {
            m_src->m_error = QStringLiteral("HTTP %1 %2")
                                 .arg(status)
                                 .arg(m_reply->attribute(QNetworkRequest::HttpReasonPhraseAttribute).toString());
        } else if (status == 206) {
            if (!m_src->m_headers) {
                m_src->m_rangeOk = true;
                m_src->m_size = HttpByteSource::totalFromContentRange(m_reply->rawHeader("Content-Range"));
            }
        } else if (status == 200) {
            if (m_requestPos > 0) {
                m_src->m_error =
                    QCoreApplication::translate("ByteSource", "This online video cannot jump to another time.");
            } else if (!m_src->m_headers) {
                m_src->m_rangeOk = false;
                const QVariant len = m_reply->header(QNetworkRequest::ContentLengthHeader);
                m_src->m_size = len.isValid() ? len.toLongLong() : -1;
            }
        }
        m_src->m_headers = true;
        m_src->m_cond.wakeAll();
        if (!m_src->m_error.isEmpty()) {
            lock.unlock();
            dropReply();
        }
    }

    void onFinished()
    {
        if (!m_reply)
            return;
        QMutexLocker lock(&m_src->m_mutex);
        if (m_generation != m_src->m_generation)
            return;
        const auto err = m_reply->error();
        if (err == QNetworkReply::NoError) {
            m_finishedPending = true;
            lock.unlock();
            pump();
            return;
        }
        if (err == QNetworkReply::OperationCanceledError)
            return;
        const qint64 resume = m_requestPos + m_received;
        const bool canResume = m_src->m_rangeOk && m_src->m_headers && m_src->m_error.isEmpty() &&
                               (m_src->m_size < 0 || resume < m_src->m_size);
        // While the buffer is full we stop reading the socket. Servers (and Qt transfer
        // timeouts) often close that idle connection; don't treat it as fatal — wait until
        // the consumer drains the buffer and pump() runs again.
        if (canResume && m_src->m_paused) {
            m_src->m_stale = true;
            lock.unlock();
            dropReply();
            return;
        }
        // A dropped connection resumes where it stopped, a few times.
        if (canResume && m_retries < 3) {
            ++m_retries;
            const int generation = m_generation;
            const int delayMs = 500 * m_retries;
            lock.unlock();
            dropReply();
            QTimer::singleShot(delayMs, this, [this, resume, generation] {
                QMutexLocker check(&m_src->m_mutex);
                if (generation != m_src->m_generation)
                    return;
                check.unlock();
                start(resume, generation);
            });
            return;
        }
        m_src->m_error = m_reply->errorString();
        m_src->m_headers = true;
        m_src->m_cond.wakeAll();
    }

    void dropReply()
    {
        if (!m_reply)
            return;
        QNetworkReply *reply = m_reply;
        m_reply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }

    HttpByteSource *m_src;
    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_reply;
    int m_generation = 0;
    qint64 m_requestPos = 0;
    qint64 m_received = 0;
    int m_retries = 0;
    bool m_finishedPending = false;
};

HttpByteSource::HttpByteSource(const QUrl &url)
    : m_url(url)
{
    m_thread.setObjectName(QStringLiteral("langplayer-http"));
}

HttpByteSource::~HttpByteSource()
{
    cancel();
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker, &HttpWorker::stop, Qt::BlockingQueuedConnection);
        m_thread.quit();
        m_thread.wait();
        delete m_worker;
    }
}

QNetworkRequest HttpByteSource::makeRequest(const QUrl &url, qint64 from, qint64 to)
{
    QNetworkRequest req(url);
    const QByteArray range =
        "bytes=" + QByteArray::number(from) + '-' + (to >= 0 ? QByteArray::number(to) : QByteArray());
    req.setRawHeader("Range", range);
    // Asking for identity stops Qt from decompressing gzip, which would break byte offsets.
    req.setRawHeader("Accept-Encoding", "identity");
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("LangPlayer/%1 (libmpv)").arg(QCoreApplication::applicationVersion()));
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    // No idle transfer timeout: when the read-ahead buffer is full we stop reading the socket,
    // so the reply can sit quiet for minutes. read() still has its own 60 s wait for data.
    req.setTransferTimeout(0);
    return req;
}

qint64 HttpByteSource::totalFromContentRange(const QByteArray &header)
{
    static const QRegularExpression re(QStringLiteral("/\\s*(\\d+)\\s*$"));
    const auto m = re.match(QString::fromLatin1(header));
    return m.hasMatch() ? m.captured(1).toLongLong() : -1;
}

bool HttpByteSource::open(QString *error)
{
    m_worker = new HttpWorker(this);
    m_worker->moveToThread(&m_thread);
    m_thread.start();
    QMutexLocker lock(&m_mutex);
    const int generation = m_generation;
    QMetaObject::invokeMethod(m_worker, [w = m_worker, generation] { w->start(0, generation); }, Qt::QueuedConnection);
    QDeadlineTimer deadline(30000);
    while (!m_headers && m_error.isEmpty() && !m_cancelled) {
        if (!m_cond.wait(&m_mutex, deadline)) {
            m_error = QCoreApplication::translate(
                "ByteSource", "The video server took too long to answer. Check your internet and try again.");
            break;
        }
    }
    if (m_cancelled && m_error.isEmpty())
        m_error = QStringLiteral("Cancelled.");
    if (!m_error.isEmpty()) {
        if (error)
            *error = m_error;
        return false;
    }
    return true;
}

qint64 HttpByteSource::read(char *buf, qint64 maxLen)
{
    QMutexLocker lock(&m_mutex);
    while (availableLocked() == 0 && !m_eof && m_error.isEmpty() && !m_cancelled) {
        if (!m_cond.wait(&m_mutex, QDeadlineTimer(60000))) {
            m_error = QCoreApplication::translate("ByteSource",
                                                  "The video stopped loading. Check your internet and try again.");
            break;
        }
    }
    if (m_cancelled)
        return -1;
    const qint64 n = std::min(maxLen, availableLocked());
    if (n > 0) {
        std::memcpy(buf, m_buf.constData() + m_head, size_t(n));
        m_head += n;
        m_pos += n;
        if (m_head > 4 * 1024 * 1024 || m_head == m_buf.size()) {
            m_buf.remove(0, m_head);
            m_head = 0;
        }
        if (m_paused && availableLocked() < kLowWater)
            resumePumpLocked();
        return n;
    }
    if (!m_error.isEmpty())
        return -1;
    return 0;
}

void HttpByteSource::resumePumpLocked()
{
    m_paused = false;
    if (m_stale) {
        // Keep what we already buffered; only refetch from the next network byte.
        m_stale = false;
        m_skip = 0;
        m_eof = false;
        m_error.clear();
        const qint64 pos = m_pos + availableLocked();
        if (m_size >= 0 && pos >= m_size) {
            m_eof = true;
            m_cond.wakeAll();
            return;
        }
        ++m_generation;
        const int generation = m_generation;
        QMetaObject::invokeMethod(
            m_worker, [w = m_worker, pos, generation] { w->start(pos, generation); }, Qt::QueuedConnection);
        return;
    }
    QMetaObject::invokeMethod(m_worker, &HttpWorker::pump, Qt::QueuedConnection);
}

void HttpByteSource::restartLocked(qint64 pos)
{
    ++m_generation;
    m_buf.clear();
    m_head = 0;
    m_pos = pos;
    m_skip = 0;
    m_eof = false;
    m_paused = false;
    m_stale = false;
    m_error.clear();
    if (m_size >= 0 && pos >= m_size) {
        m_eof = true;
        return;
    }
    const int generation = m_generation;
    QMetaObject::invokeMethod(
        m_worker, [w = m_worker, pos, generation] { w->start(pos, generation); }, Qt::QueuedConnection);
}

bool HttpByteSource::seek(qint64 pos)
{
    QMutexLocker lock(&m_mutex);
    if (m_cancelled || pos < 0)
        return false;
    if (pos == m_pos)
        return true;
    if (!m_rangeOk)
        return false;
    const qint64 avail = availableLocked();
    if (pos > m_pos && pos <= m_pos + avail) {
        m_head += pos - m_pos;
        m_pos = pos;
        if (m_paused && availableLocked() < kLowWater)
            resumePumpLocked();
        return true;
    }
    // The next byte the response delivers: m_skip is only non-zero while the buffer is empty.
    const qint64 network = m_pos + avail - m_skip;
    const qint64 gap = pos - network;
    if (pos > m_pos && gap <= kSkipLimit && !m_eof && m_error.isEmpty() && !m_stale) {
        m_buf.clear();
        m_head = 0;
        m_skip = gap;
        m_pos = pos;
        if (m_paused)
            resumePumpLocked();
        return true;
    }
    restartLocked(pos);
    return true;
}

qint64 HttpByteSource::size() const
{
    QMutexLocker lock(&m_mutex);
    return m_size;
}

bool HttpByteSource::seekable() const
{
    QMutexLocker lock(&m_mutex);
    return m_rangeOk;
}

void HttpByteSource::cancel()
{
    QMutexLocker lock(&m_mutex);
    m_cancelled = true;
    m_cond.wakeAll();
}

QString HttpByteSource::errorString() const
{
    QMutexLocker lock(&m_mutex);
    return m_error;
}

#include "bytesource.moc"
