#pragma once

// A tiny HTTP/1.1 file server for the tests, on its own thread (the code under test blocks the
// thread it is called from). It serves one byte array, honours "Range: bytes=a-b" unless told
// not to, and can drop or stall responses to exercise error handling.

#include <QByteArray>
#include <QMutex>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QUrl>

#include <atomic>

struct RangeServerConfig {
    bool ranges = true;
    int status = 0;             // non-zero: answer every request with this status and no body
    qint64 dropFirstAfter = -1; // close the first response after this many body bytes
    bool stall = false;         // send headers, then nothing
};

class RangeServer : public QObject
{
    Q_OBJECT

public:
    using Config = RangeServerConfig;

    explicit RangeServer(QByteArray data, Config config = Config())
        : m_data(std::move(data))
        , m_config(config)
    {
        m_thread.start();
        moveToThread(&m_thread);
        QMetaObject::invokeMethod(this, &RangeServer::listen, Qt::BlockingQueuedConnection);
    }

    ~RangeServer() override
    {
        QMetaObject::invokeMethod(this, &RangeServer::shutdown, Qt::BlockingQueuedConnection);
        m_thread.quit();
        m_thread.wait();
    }

    QUrl url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1/video.mkv").arg(m_port.load())); }
    int requests() const { return m_requests; }
    QList<QByteArray> rangeHeaders() const
    {
        QMutexLocker lock(&m_mutex);
        return m_ranges;
    }

private:
    Q_INVOKABLE void listen()
    {
        m_server = new QTcpServer(this);
        m_server->listen(QHostAddress::LocalHost, 0);
        m_port = m_server->serverPort();
        connect(m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = m_server->nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { onReadyRead(socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    Q_INVOKABLE void shutdown()
    {
        for (QTcpSocket *s : findChildren<QTcpSocket *>())
            s->abort();
        delete m_server;
        m_server = nullptr;
    }

    void onReadyRead(QTcpSocket *socket)
    {
        QByteArray &pending = m_pending[socket];
        pending += socket->readAll();
        const qsizetype end = pending.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        const QByteArray request = pending.left(end);
        pending.remove(0, end + 4);

        const int number = ++m_requests;
        QByteArray range;
        for (const QByteArray &line : request.split('\n')) {
            if (line.toLower().startsWith("range:"))
                range = line.mid(6).trimmed();
        }
        {
            QMutexLocker lock(&m_mutex);
            m_ranges << range;
        }

        if (m_config.status) {
            socket->write("HTTP/1.1 " + QByteArray::number(m_config.status) +
                          " Nope\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            socket->disconnectFromHost();
            return;
        }

        const qint64 size = m_data.size();
        qint64 from = 0;
        qint64 to = size - 1;
        bool partial = false;
        if (m_config.ranges && range.startsWith("bytes=")) {
            const QList<QByteArray> parts = range.mid(6).split('-');
            from = parts.value(0).toLongLong();
            if (!parts.value(1).isEmpty())
                to = std::min(size - 1, parts.value(1).toLongLong());
            partial = true;
            if (from >= size) {
                socket->write("HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */" +
                              QByteArray::number(size) + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
                return;
            }
        }
        const qint64 length = to - from + 1;
        QByteArray head = partial ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
        if (partial)
            head += "Content-Range: bytes " + QByteArray::number(from) + '-' + QByteArray::number(to) + '/' +
                    QByteArray::number(size) + "\r\n";
        if (m_config.ranges)
            head += "Accept-Ranges: bytes\r\n";
        head += "Content-Type: video/x-matroska\r\nContent-Length: " + QByteArray::number(length) +
                "\r\nConnection: close\r\n\r\n";
        socket->write(head);
        if (m_config.stall)
            return;

        qint64 send = length;
        const bool drop = number == 1 && m_config.dropFirstAfter >= 0 && m_config.dropFirstAfter < length;
        if (drop)
            send = m_config.dropFirstAfter;
        socket->write(m_data.constData() + from, send);
        if (drop) {
            connect(socket, &QTcpSocket::bytesWritten, socket, [socket] {
                if (socket->bytesToWrite() == 0)
                    socket->abort();
            });
            return;
        }
        socket->disconnectFromHost();
    }

    QByteArray m_data;
    Config m_config;
    QThread m_thread;
    QTcpServer *m_server = nullptr;
    QHash<QTcpSocket *, QByteArray> m_pending;
    std::atomic_int m_port = 0;
    std::atomic_int m_requests = 0;
    mutable QMutex m_mutex;
    QList<QByteArray> m_ranges;
};
