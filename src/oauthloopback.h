#pragma once

#include <QObject>
#include <QString>
#include <QUrlQuery>

#include <functional>

class QTcpServer;

// Shared OAuth loopback listener (#236): one implementation for Pro
// sign-in and Google backup sign-in instead of two copies. It owns
// the 127.0.0.1 server, parses the redirect request head, ignores
// stray requests (favicon, reloads of other paths), and replies with
// a plain page. Callers keep their own PKCE/state/code handling: the
// callback receives the query and returns the page body to show.
class OAuthLoopback : public QObject
{
    Q_OBJECT
public:
    using Callback = std::function<QString(const QUrlQuery &)>;

    explicit OAuthLoopback(QObject *parent = nullptr);
    ~OAuthLoopback() override;

    bool start(Callback callback);
    QString redirectUri() const { return m_redirect; }
    bool listening() const;
    // Page shown for later requests (reloads) after the answer.
    void setDonePage(const QString &body) { m_donePage = body; }
    bool answered() const { return m_answered; }
    void markAnswered() { m_answered = true; }
    void close();
    // Keep the page alive briefly so a browser reload shows the
    // result instead of "refused to connect", then close.
    void closeAfter(int delayMs);

private:
    void onConnection();

    QTcpServer *m_server = nullptr;
    Callback m_callback;
    QString m_redirect;
    QString m_donePage;
    bool m_answered = false;
};
