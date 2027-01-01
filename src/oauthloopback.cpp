#include "oauthloopback.h"

#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

OAuthLoopback::OAuthLoopback(QObject *parent)
    : QObject(parent)
{
}

OAuthLoopback::~OAuthLoopback()
{
    close();
}

bool OAuthLoopback::start(Callback callback)
{
    close();
    m_callback = std::move(callback);
    m_answered = false;
    m_donePage.clear();
    m_server = new QTcpServer(this);
    if (!m_server->listen(QHostAddress::LocalHost, 0)) {
        delete m_server;
        m_server = nullptr;
        return false;
    }
    connect(m_server, &QTcpServer::newConnection, this, &OAuthLoopback::onConnection);
    m_redirect = QStringLiteral("http://127.0.0.1:%1").arg(m_server->serverPort());
    return true;
}

bool OAuthLoopback::listening() const
{
    return m_server && m_server->isListening();
}

void OAuthLoopback::close()
{
    if (m_server) {
        m_server->close();
        m_server->deleteLater();
        m_server = nullptr;
    }
}

void OAuthLoopback::closeAfter(int delayMs)
{
    if (!m_server)
        return;
    QTcpServer *server = m_server;
    QTimer::singleShot(delayMs, this, [this, server] {
        if (m_server == server)
            m_server = nullptr;
        server->close();
        server->deleteLater();
    });
}

void OAuthLoopback::onConnection()
{
    while (m_server && m_server->hasPendingConnections()) {
        QTcpSocket *socket = m_server->nextPendingConnection();
        if (!socket)
            continue;
        auto *buffer = new QByteArray;
        connect(socket, &QTcpSocket::disconnected, socket, [socket, buffer] {
            delete buffer;
            socket->deleteLater();
        });
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer] {
            *buffer += socket->readAll();
            if (!buffer->contains("\r\n\r\n") && buffer->size() < 16384)
                return; // wait for the full request head
            const QByteArray raw = *buffer;
            buffer->clear();
            const int lineEnd = raw.indexOf("\r\n");
            const QList<QByteArray> parts = (lineEnd > 0 ? raw.left(lineEnd) : raw).split(' ');
            QUrl url(QStringLiteral("http://127.0.0.1"));
            if (parts.size() >= 2)
                url = QUrl(QStringLiteral("http://127.0.0.1") + QString::fromLatin1(parts.at(1)));
            const auto reply = [socket](const QString &body) {
                const QByteArray html = ("<meta charset=utf-8><p>" + body.toHtmlEscaped() + "</p>").toUtf8();
                socket->write(QByteArrayLiteral("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                                                "Connection: close\r\nContent-Length: ") +
                              QByteArray::number(html.size()) + QByteArrayLiteral("\r\n\r\n") + html);
                socket->disconnectFromHost();
            };
            // Browsers also ask for /favicon.ico and may reload the
            // callback tab. Neither is the provider's answer: never
            // let a stray request kill sign-in.
            if (url.path() != QStringLiteral("/") && !url.path().isEmpty()) {
                reply(QStringLiteral("LangPlayer sign-in is still waiting in the app."));
                return;
            }
            if (m_answered) {
                reply(m_donePage.isEmpty()
                          ? QStringLiteral("LangPlayer is finishing sign-in. Return to the app.")
                          : m_donePage);
                return;
            }
            const QString body = m_callback ? m_callback(QUrlQuery(url)) : QString();
            reply(body.isEmpty() ? QStringLiteral("LangPlayer sign-in is still waiting in the app.") : body);
        });
    }
}
