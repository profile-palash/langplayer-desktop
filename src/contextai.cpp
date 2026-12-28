#include "contextai.h"

#include "appsettings.h"
#include "contextprompt.h"
#include "plugins.h"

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
    const int serial = ++m_serial;
    m_lines = lines;
    m_text.clear();
    m_error.clear();
    m_busy = true;
    emit changed();

    AppSettings *settings = AppSettings::instance();
    if (!settings->offlineDictionary()) {
        if (const Plugins::Plugin *addon = Plugins::instance()->contextPlugin()) {
            const QString prompt = ContextPrompt::render(settings->contextPrompt(), word, lines);
            QJsonArray lineArray;
            for (const QString &line : lines)
                lineArray << line;
            const QJsonObject request{{QStringLiteral("action"), QStringLiteral("explain")},
                                      {QStringLiteral("word"), word},
                                      {QStringLiteral("lines"), lineArray},
                                      {QStringLiteral("studyLang"), studyLang},
                                      {QStringLiteral("nativeLang"), nativeLang},
                                      {QStringLiteral("prompt"), prompt},
                                      {QStringLiteral("api"), QJsonObject::fromVariantMap(settings->contextApi())}};
            Plugins::instance()->explain(*addon, request,
                                         [this, serial, word, lines](const QString &text, const QString &error) {
                                             if (serial != m_serial)
                                                 return;
                                             if (!text.isEmpty())
                                                 finish(serial, text, {});
                                             else
                                                 explainBuiltIn(serial, word, lines);
                                         });
            return;
        }
    }
    explainBuiltIn(serial, word, lines);
}

void ContextAi::explainBuiltIn(int serial, const QString &word, const QStringList &lines)
{
    AppSettings *settings = AppSettings::instance();
    if (settings->offlineDictionary()) {
        // Offline dictionary only: word help is an outside service, so it is
        // not asked. The offline dictionary content is what gets saved.
        finish(serial, {}, tr("Offline dictionary is on, so word help is not asked online."));
        return;
    }
    const QString prompt = ContextPrompt::render(settings->contextPrompt(), word, lines);
    const QVariantMap api = settings->contextApi();
    if (api.isEmpty()) {
        finish(serial, {}, tr("Choose an AI API under Settings → Context AI."));
        return;
    }
    const QString type = api.value(QStringLiteral("type")).toString();
    const QString key = api.value(QStringLiteral("apiKey")).toString();
    const QString model = api.value(QStringLiteral("model")).toString();
    if (key.isEmpty() && type != u"openai") {
        finish(serial, {},
               tr("Add an API key for %1 under Settings → AI APIs.").arg(api.value(QStringLiteral("name")).toString()));
        return;
    }

    if (type == u"gemini") {
        const QJsonObject body{
            {"contents", QJsonArray{QJsonObject{{"parts", QJsonArray{QJsonObject{{"text", prompt}}}}}}}};
        QNetworkRequest req{
            QUrl(QStringLiteral("https://generativelanguage.googleapis.com/v1beta/models/%1:generateContent")
                     .arg(model.isEmpty() ? QStringLiteral("gemini-2.5-flash") : model))};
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

    if (type == u"anthropic") {
        QNetworkRequest req{QUrl(QStringLiteral("https://api.anthropic.com/v1/messages"))};
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setRawHeader("x-api-key", key.toUtf8());
        req.setRawHeader("anthropic-version", "2023-06-01");
        const QJsonObject body{
            {"model", model.isEmpty() ? QStringLiteral("claude-3-5-haiku-latest") : model},
            {"max_tokens", 1024},
            {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", prompt}}}},
        };
        QNetworkReply *reply = m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
        connect(reply, &QNetworkReply::finished, this, [this, reply, serial] {
            reply->deleteLater();
            if (serial != m_serial)
                return;
            if (reply->error() != QNetworkReply::NoError) {
                finish(serial, {}, reply->errorString());
                return;
            }
            QString text;
            for (const QJsonValue &part : QJsonDocument::fromJson(reply->readAll()).object()["content"].toArray())
                text += part.toObject()["text"].toString();
            finish(serial, text, text.isEmpty() ? tr("The model returned nothing.") : QString());
        });
        return;
    }

    if (type == u"openai") {
        QString base = api.value(QStringLiteral("baseUrl")).toString().trimmed();
        if (base.isEmpty())
            base = QStringLiteral("https://api.openai.com/v1");
        while (base.endsWith(u'/'))
            base.chop(1);
        const QJsonObject body{
            {"model", model.isEmpty() ? QStringLiteral("gpt-4o-mini") : model},
            {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", prompt}}}},
        };
        QNetworkRequest req{QUrl(base + QStringLiteral("/chat/completions"))};
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        if (!key.isEmpty())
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

    finish(serial, {},
           tr("DeepL translates text and cannot explain a word in context. Choose another AI API under Settings → "
              "Context AI."));
}
