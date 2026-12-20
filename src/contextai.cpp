#include "contextai.h"

#include "appsettings.h"
#include "contextprompt.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

ContextAi::ContextAi(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{}

void ContextAi::clear()
{
    ++m_serial;
    m_text.clear();
    m_error.clear();
    m_lines.clear();
    m_busy = false;
    emit changed();
}

void ContextAi::finish(int serial, const QString &text, const QString &error)
{
    if (serial != m_serial)
        return;
    m_busy = false;
    m_text = text.trimmed();
    m_error = error;
    emit changed();
}

void ContextAi::explain(const QString &word, const QStringList &lines, const QString &studyLang,
                        const QString &nativeLang)
{
    Q_UNUSED(studyLang);
    Q_UNUSED(nativeLang);
    const int serial = ++m_serial;
    m_lines = lines;
    m_text.clear();
    m_error.clear();
    m_busy = true;
    emit changed();

    AppSettings *settings = AppSettings::instance();
    const QString prompt = ContextPrompt::render(settings->contextPrompt(), word, lines);
    const QString provider = settings->contextProvider();

    if (provider == u"gemini") {
        const QString key = settings->apiKey().trimmed();
        if (key.isEmpty()) {
            finish(serial, {}, tr("Add a Gemini API key under Settings → Translation."));
            return;
        }
        const QJsonObject body{
            {"contents", QJsonArray{QJsonObject{{"parts", QJsonArray{QJsonObject{{"text", prompt}}}}}}}};
        QNetworkRequest req{QUrl(QStringLiteral(
            "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent"))};
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setRawHeader("x-goog-api-key", key.toUtf8());
        QNetworkReply *reply = m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
        connect(reply, &QNetworkReply::finished, this, [this, reply, serial] {
            reply->deleteLater();
            if (serial != m_serial)
                return;
            if (reply->error() != QNetworkReply::NoError) {
                finish(serial, {}, reply->errorString());
                return;
            }
            const QString text = QJsonDocument::fromJson(reply->readAll())
                                     .object()["candidates"]
                                     .toArray()
                                     .at(0)
                                     .toObject()["content"]
                                     .toObject()["parts"]
                                     .toArray()
                                     .at(0)
                                     .toObject()["text"]
                                     .toString();
            finish(serial, text, text.isEmpty() ? tr("Gemini returned nothing.") : QString());
        });
        return;
    }

    if (provider == u"openai") {
        const QString key = settings->apiKey().trimmed();
        if (key.isEmpty()) {
            finish(serial, {}, tr("Add an API key under Settings → Translation."));
            return;
        }
        QString base = settings->openaiBaseUrl().trimmed();
        while (base.endsWith(u'/'))
            base.chop(1);
        const QJsonObject body{
            {"model", settings->openaiModel()},
            {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", prompt}}}},
        };
        QNetworkRequest req{QUrl(base + QStringLiteral("/chat/completions"))};
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setRawHeader("Authorization", "Bearer " + key.toUtf8());
        QNetworkReply *reply = m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
        connect(reply, &QNetworkReply::finished, this, [this, reply, serial] {
            reply->deleteLater();
            if (serial != m_serial)
                return;
            if (reply->error() != QNetworkReply::NoError) {
                finish(serial, {}, reply->errorString());
                return;
            }
            const QString text = QJsonDocument::fromJson(reply->readAll())
                                     .object()["choices"]
                                     .toArray()
                                     .at(0)
                                     .toObject()["message"]
                                     .toObject()["content"]
                                     .toString();
            finish(serial, text, text.isEmpty() ? tr("The model returned nothing.") : QString());
        });
        return;
    }

    finish(serial, {}, tr("Choose Gemini or an OpenAI-compatible endpoint under Settings → Context AI."));
}
