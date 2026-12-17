#pragma once

#include <QByteArray>
#include <QFile>
#include <QMutex>
#include <QNetworkRequest>
#include <QString>
#include <QThread>
#include <QUrl>
#include <QWaitCondition>

class HttpWorker;

// A sequential, seekable byte stream that mpv plays from (see StreamRegistry). Every call except
// cancel() comes from mpv's demuxer thread and may block.
class ByteSource
{
public:
    virtual ~ByteSource() = default;
    virtual bool open(QString *error) = 0;
    // read(2) semantics: bytes read, 0 at the end, -1 on error.
    virtual qint64 read(char *buf, qint64 maxLen) = 0;
    virtual bool seek(qint64 pos) = 0;
    virtual qint64 size() const = 0; // -1 when unknown
    virtual bool seekable() const = 0;
    // Called from another thread: makes any blocked or future read() return -1.
    virtual void cancel() = 0;
    virtual QString errorString() const = 0;
};

class FileByteSource final : public ByteSource
{
public:
    explicit FileByteSource(const QString &path);
    bool open(QString *error) override;
    qint64 read(char *buf, qint64 maxLen) override;
    bool seek(qint64 pos) override;
    qint64 size() const override;
    bool seekable() const override { return true; }
    void cancel() override {}
    QString errorString() const override { return m_file.errorString(); }

private:
    QFile m_file;
};

// Streams an http(s) URL with Range requests on its own network thread.
//
// One response is kept open and read forward. Small forward seeks skip bytes on that response; any
// other seek starts a new Range request. A bounded buffer gives backpressure: when it is full we stop
// reading the socket, and TCP slows the server down. Dropped connections resume where they stopped.
class HttpByteSource final : public ByteSource
{
public:
    explicit HttpByteSource(const QUrl &url);
    ~HttpByteSource() override;

    bool open(QString *error) override;
    qint64 read(char *buf, qint64 maxLen) override;
    bool seek(qint64 pos) override;
    qint64 size() const override;
    bool seekable() const override;
    void cancel() override;
    QString errorString() const override;

    // A GET for bytes [from, to] (to < 0: to the end) that is never transparently decompressed.
    static QNetworkRequest makeRequest(const QUrl &url, qint64 from, qint64 to = -1);
    // "bytes 0-99/1234" -> 1234, or -1.
    static qint64 totalFromContentRange(const QByteArray &header);

    static constexpr qint64 kHighWater = 8 * 1024 * 1024;
    static constexpr qint64 kLowWater = 2 * 1024 * 1024;
    static constexpr qint64 kSkipLimit = 1024 * 1024;

private:
    friend class HttpWorker;

    qint64 availableLocked() const { return m_buf.size() - m_head; }
    void restartLocked(qint64 pos);
    // Unpause and either pump the open reply or open a new Range after a stale drop.
    void resumePumpLocked();

    QUrl m_url;
    QThread m_thread;
    HttpWorker *m_worker = nullptr;

    mutable QMutex m_mutex;
    QWaitCondition m_cond;
    QByteArray m_buf;
    qint64 m_head = 0; // bytes of m_buf already returned by read()
    qint64 m_pos = 0;  // file offset of the next byte read() returns
    qint64 m_skip = 0; // bytes the worker drops before appending (small forward seeks)
    qint64 m_size = -1;
    int m_generation = 0;
    bool m_headers = false;
    bool m_rangeOk = false;
    bool m_eof = false;
    bool m_paused = false;
    bool m_stale = false; // reply died while paused; restart on the next drain
    bool m_cancelled = false;
    QString m_error;
};
