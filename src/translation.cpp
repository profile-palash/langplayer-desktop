#include "translation.h"

#include "appsettings.h"
#include "languages.h"

#include <QProcess>
#include <QFileInfo>
#include <QMessageAuthenticationCode>
#include <QCryptographicHash>
#include <QDateTime>
#include <QHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMetaObject>
#include <QNetworkReply>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextToSpeech>
#include <QUrl>
#include <QUrlQuery>
#include <QVariant>
#include <QVoice>

#include <mpv/client.h>

#include <memory>

namespace {

// When none of the shown definitions has an example, show up to two examples taken from later
// definitions of the same meaning, after the per-definition examples (the popup lists those below).
void appendLaterExamples(TranslationService::DictEntry &e, const QStringList &laterExamples)
{
    for (const QString &example : e.examples) {
        if (!example.isEmpty())
            return;
    }
    int added = 0;
    for (const QString &example : laterExamples) {
        if (added >= 2)
            break;
        if (example.isEmpty() || e.examples.contains(example))
            continue;
        e.examples << example;
        ++added;
    }
}

constexpr int kMaxCache = 4000;

QString cachePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/translations.json");
}

// "k=v&k2=v2" with every value fully percent-encoded ('+' and '&' in subtitle text included).
QByteArray formEncode(const QList<std::pair<QString, QString>> &items)
{
    QByteArray out;
    for (const auto &[k, v] : items) {
        if (!out.isEmpty())
            out += '&';
        out += QUrl::toPercentEncoding(k) + '=' + QUrl::toPercentEncoding(v);
    }
    return out;
}

QString replyError(QNetworkReply *reply, const QJsonDocument &doc)
{
    const QJsonObject o = doc.object();
    QString message = o.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString();
    if (message.isEmpty())
        message = o.value(QStringLiteral("message")).toString();
    if (message.isEmpty())
        message = reply->errorString();
    return message;
}

} // namespace

TranslationService::TranslationService(QObject *parent)
    : QObject(parent)
{
    m_nam.setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(2000);
    connect(&m_saveTimer, &QTimer::timeout, this, &TranslationService::saveCache);
    m_retryTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, &TranslationService::pump);
    loadCache();
}

TranslationService::~TranslationService()
{
    if (m_saveTimer.isActive())
        saveCache();
}

QUrl TranslationService::endpoint(const QString &real) const
{
    QUrl url(real);
    if (!m_baseOverride.isEmpty()) {
        const QUrl o(m_baseOverride);
        url.setScheme(o.scheme());
        url.setHost(o.host());
        url.setPort(o.port());
    }
    return url;
}

QUrl TranslationService::myMemoryRequestUrl(const QString &query, const QString &from, const QString &to,
                                            const QString &email)
{
    QUrl url(QStringLiteral("https://api.mymemory.translated.net/get"));
    QList<std::pair<QString, QString>> fields{{QStringLiteral("q"), query},
                                              {QStringLiteral("langpair"), from + u'|' + to}};
    // Signed out: the query is exactly q and langpair. `de` is only added for a signed-in email.
    if (!email.trimmed().isEmpty())
        fields.append({QStringLiteral("de"), email.trimmed()});
    url.setQuery(QString::fromLatin1(formEncode(fields)));
    return url;
}

QString TranslationService::deeplLanguage(const QString &code, bool target)
{
    const QString base = code.section(u'-', 0, 0).toUpper();
    if (!target)
        return base;
    if (base == u"EN")
        return QStringLiteral("EN-US");
    if (base == u"PT")
        return QStringLiteral("PT-BR");
    return base;
}

QString TranslationService::cacheKey(const QString &provider, const QString &from, const QString &to,
                                     const QString &text) const
{
    return provider + u'|' + from + u'|' + to + u'|' + text;
}

int TranslationService::maxBatchSize(const QString &provider) const
{
    Q_UNUSED(provider);
    // Session sends batches of 10; keep the service limit aligned.
    return 10;
}

QStringList TranslationService::parseNumbered(const QString &body, int expected) const
{
    QStringList out(expected);
    static const QRegularExpression re(QStringLiteral(R"(^\s*(\d+)\.\s*(.*)$)"));
    int current = -1;
    for (const QString &line : body.split(u'\n')) {
        const QRegularExpressionMatch m = re.match(line);
        if (m.hasMatch()) {
            current = m.captured(1).toInt() - 1;
            if (current >= 0 && current < expected)
                out[current] = m.captured(2).trimmed();
        } else if (current >= 0 && current < expected && !line.trimmed().isEmpty()) {
            if (!out[current].isEmpty())
                out[current] += u'\n';
            out[current] += line.trimmed();
        }
    }
    int filled = 0;
    for (const QString &s : out) {
        if (!s.isEmpty())
            ++filled;
    }
    if (filled == 0) {
        const QStringList lines = body.split(u'\n', Qt::SkipEmptyParts);
        if (lines.size() == expected) {
            for (int i = 0; i < expected; ++i)
                out[i] = lines[i].trimmed();
        } else if (expected == 1) {
            out[0] = body.trimmed();
        }
    }
    return out;
}

void TranslationService::translate(const QString &input, const QString &from, const QString &to, QObject *context,
                                   TranslateCallback callback)
{
    translateMany({input}, from, to, context,
                  [callback](const QStringList &results, const QString &error) { callback(results.value(0), error); });
}

void TranslationService::translateMany(const QStringList &texts, const QString &from, const QString &to,
                                       QObject *context, TranslateManyCallback callback)
{
    QPointer<QObject> guard(context);
    auto deliver = [guard, callback](const QStringList &results, const QString &error) {
        if (guard)
            callback(results, error);
    };

    QStringList trimmed;
    trimmed.reserve(texts.size());
    for (const QString &t : texts)
        trimmed << t.trimmed();

    if (trimmed.isEmpty()) {
        deliver({}, QString());
        return;
    }
    if (Languages::sameLanguage(from, to)) {
        deliver(trimmed, QString());
        return;
    }

    AppSettings *settings = AppSettings::instance();
    const QString provider = settings->translationProvider();
    const QVariantMap api = settings->translationApi();
    const QString apiKey = api.value(QStringLiteral("apiKey")).toString();
    if (provider.startsWith(QStringLiteral("api:")) && api.isEmpty()) {
        deliver(QStringList(trimmed.size(), QString()), tr("The AI API chosen for translation no longer exists (Settings)."));
        return;
    }
    const bool needsKey = !api.isEmpty();
    if (needsKey && apiKey.isEmpty()) {
        deliver(QStringList(trimmed.size(), QString()), tr("This translation provider needs an API key (Settings)."));
        return;
    }
    // Channel 1 (Google Translate free) and Channel 2 (MyMemory) need no sign-in.
    // Google sign-in is only for Drive backups.

    QStringList results(trimmed.size());
    QStringList missing;
    QList<int> missingAt;
    for (int i = 0; i < trimmed.size(); ++i) {
        if (trimmed[i].isEmpty())
            continue;
        const QString key = cacheKey(provider, from, to, trimmed[i]);
        if (const auto it = m_cache.constFind(key); it != m_cache.cend()) {
            results[i] = *it;
        } else {
            missing << trimmed[i];
            missingAt << i;
        }
    }
    if (missing.isEmpty()) {
        deliver(results, QString());
        return;
    }

    const int limit = maxBatchSize(provider);
    int offset = 0;
    int jobsLeft = 0;
    auto shared = std::make_shared<QStringList>(results);
    auto errorShared = std::make_shared<QString>();
    auto remaining = std::make_shared<int>(0);

    auto finishChunk = [deliver, shared, errorShared, remaining]() {
        if (--(*remaining) > 0)
            return;
        deliver(*shared, *errorShared);
    };

    while (offset < missing.size()) {
        const int n = qMin(limit, missing.size() - offset);
        QStringList chunk = missing.mid(offset, n);
        QList<int> chunkAt = missingAt.mid(offset, n);
        offset += n;
        ++jobsLeft;
        ++(*remaining);
        Job job;
        job.texts = chunk;
        job.from = from;
        job.to = to;
        job.context = context;
        job.callback = [shared, errorShared, chunkAt, finishChunk](const QStringList &part, const QString &error) {
            for (int i = 0; i < chunkAt.size() && i < part.size(); ++i)
                (*shared)[chunkAt[i]] = part[i];
            if (!error.isEmpty() && errorShared->isEmpty())
                *errorShared = error;
            finishChunk();
        };
        enqueue(std::move(job));
    }
    Q_UNUSED(jobsLeft);
}

void TranslationService::enqueue(Job job)
{
    m_queue.append(std::move(job));
    pump();
}

void TranslationService::pump()
{
    if (m_busy || m_queue.isEmpty())
        return;
    if (m_backoffMs > 0 && m_retryTimer.isActive())
        return;
    Job job = m_queue.takeFirst();
    if (!job.context) {
        pump();
        return;
    }
    m_busy = true;
    dispatch(std::move(job));
}

void TranslationService::scheduleRetry(Job job, int retryAfterMs)
{
    m_busy = false;
    const int wait = qMax(retryAfterMs, m_backoffMs > 0 ? m_backoffMs : 1000);
    m_backoffMs = m_backoffMs > 0 ? qMin(m_backoffMs * 2, 30000) : wait;
    job.attempt++;
    if (job.attempt > 4) {
        completeJob(std::move(job), QStringList(job.texts.size(), QString()),
                    tr("Translation rate-limited. Try again in a moment."));
        return;
    }
    m_queue.prepend(std::move(job));
    m_retryTimer.start(wait);
}

void TranslationService::completeJob(Job job, const QStringList &results, const QString &error)
{
    m_busy = false;
    if (error.isEmpty())
        m_backoffMs = 0;
    if (job.context && job.callback)
        job.callback(results, error);
    pump();
}

void TranslationService::dispatch(Job job)
{
    AppSettings *settings = AppSettings::instance();
    const QString provider = settings->translationProvider();
    const QVariantMap api = settings->translationApi();
    const QString apiKey = api.value(QStringLiteral("apiKey")).toString();
    const QString apiType = api.value(QStringLiteral("type")).toString();
    const QString from = job.from;
    const QString to = job.to;
    const QStringList &texts = job.texts;

    QString numbered;
    for (int i = 0; i < texts.size(); ++i) {
        if (i)
            numbered += u'\n';
        numbered += QString::number(i + 1) + QStringLiteral(". ") + texts[i];
    }

    QNetworkReply *reply = nullptr;
    std::function<QStringList(const QJsonDocument &)> parse;

    if (provider == u"mymemory") {
        // Keep GET under ~500 bytes: one short batch payload.
        // No Google email is sent to MyMemory; sign-in is only for Drive backups.
        QUrl url = myMemoryRequestUrl(numbered, from, to, QString());
        if (!m_baseOverride.isEmpty())
            url = endpoint(url.toString());
        reply = m_nam.get(QNetworkRequest(url));
        parse = [this, n = texts.size()](const QJsonDocument &d) {
            const QString raw = d.object().value("responseData").toObject().value("translatedText").toString();
            return parseNumbered(raw, n);
        };
    } else if (apiType == u"gemini") {
        QNetworkRequest req(endpoint(QStringLiteral(
            "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent")));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setRawHeader("x-goog-api-key", apiKey.toUtf8());
        const QString prompt =
            QStringLiteral("Translate each numbered %1 subtitle line into %2. "
                           "Reply with the same numbering, one translation per line, nothing else:\n%3")
                .arg(Languages::displayName(from), Languages::displayName(to), numbered);
        const QJsonObject body{
            {"contents", QJsonArray{QJsonObject{{"parts", QJsonArray{QJsonObject{{"text", prompt}}}}}}}};
        reply = m_nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
        parse = [this, n = texts.size()](const QJsonDocument &d) {
            const QString raw = d.object()["candidates"]
                                    .toArray()
                                    .at(0)
                                    .toObject()["content"]
                                    .toObject()["parts"]
                                    .toArray()
                                    .at(0)
                                    .toObject()["text"]
                                    .toString()
                                    .trimmed();
            return parseNumbered(raw, n);
        };
    } else if (apiType == u"openai") {
        QString base = api.value(QStringLiteral("baseUrl")).toString().trimmed();
        if (base.isEmpty())
            base = QStringLiteral("https://api.openai.com/v1");
        while (base.endsWith(u'/'))
            base.chop(1);
        QNetworkRequest req(endpoint(base + QStringLiteral("/chat/completions")));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setRawHeader("Authorization", "Bearer " + apiKey.toUtf8());
        const QJsonObject body{
            {"model", api.value(QStringLiteral("model")).toString().isEmpty() ? QStringLiteral("gpt-4o-mini")
                                                                              : api.value(QStringLiteral("model")).toString()},
            {"messages",
             QJsonArray{
                 QJsonObject{{"role", "system"},
                             {"content", QStringLiteral("Translate numbered lines from %1 to %2. "
                                                        "Reply with the same numbering only.")
                                             .arg(Languages::displayName(from), Languages::displayName(to))}},
                 QJsonObject{{"role", "user"}, {"content", numbered}},
             }},
        };
        reply = m_nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
        parse = [this, n = texts.size()](const QJsonDocument &d) {
            const QString raw =
                d.object()["choices"].toArray().at(0).toObject()["message"].toObject()["content"].toString().trimmed();
            return parseNumbered(raw, n);
        };
    } else if (apiType == u"anthropic") {
        const QString model = api.value(QStringLiteral("model")).toString();
        QNetworkRequest req(endpoint(QStringLiteral("https://api.anthropic.com/v1/messages")));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setRawHeader("x-api-key", apiKey.toUtf8());
        req.setRawHeader("anthropic-version", "2023-06-01");
        const QJsonObject body{
            {"model", model.isEmpty() ? QStringLiteral("claude-3-5-haiku-latest") : model},
            {"max_tokens", 4096},
            {"system", QStringLiteral("Translate numbered lines from %1 to %2. Reply with the same numbering only.")
                           .arg(Languages::displayName(from), Languages::displayName(to))},
            {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", numbered}}}},
        };
        reply = m_nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
        parse = [this, n = texts.size()](const QJsonDocument &d) {
            QString raw;
            for (const QJsonValue &part : d.object()["content"].toArray())
                raw += part.toObject()["text"].toString();
            return parseNumbered(raw.trimmed(), n);
        };
    } else if (apiType == u"deepl") {
        const QString host = apiKey.endsWith(QStringLiteral(":fx")) ? QStringLiteral("https://api-free.deepl.com")
                                                                    : QStringLiteral("https://api.deepl.com");
        QNetworkRequest req(endpoint(host + QStringLiteral("/v2/translate")));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
        req.setRawHeader("Authorization", "DeepL-Auth-Key " + apiKey.toUtf8());
        QList<std::pair<QString, QString>> fields{{"source_lang", deeplLanguage(from, false)},
                                                  {"target_lang", deeplLanguage(to, true)}};
        for (const QString &t : texts)
            fields.append({"text", t});
        reply = m_nam.post(req, formEncode(fields));
        parse = [this, n = texts.size()](const QJsonDocument &d) {
            QStringList out;
            for (const QJsonValue &v : d.object()["translations"].toArray())
                out << v.toObject()["text"].toString();
            while (out.size() < n)
                out << QString();
            return out.mid(0, n);
        };
    } else {
        QUrl url = endpoint(QStringLiteral("https://translate.googleapis.com/translate_a/single"));
        url.setQuery(QString::fromLatin1(
            formEncode({{"client", "gtx"}, {"sl", from}, {"tl", to}, {"dt", "t"}, {"q", numbered}})));
        reply = m_nam.get(QNetworkRequest(url));
        parse = [this, n = texts.size()](const QJsonDocument &d) {
            QString raw;
            for (const QJsonValue &seg : d.array().at(0).toArray())
                raw += seg.toArray().at(0).toString();
            return parseNumbered(raw, n);
        };
    }

    connect(reply, &QNetworkReply::finished, this, [this, reply, parse, job = std::move(job), provider]() mutable {
        reply->deleteLater();
        const QByteArray body = reply->readAll();
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 429 ||
            (reply->error() != QNetworkReply::NoError &&
             (reply->errorString().contains(QStringLiteral("429")) || body.contains("Too Many Requests")))) {
            int retryAfter = 0;
            const QByteArray ra = reply->rawHeader("Retry-After");
            if (!ra.isEmpty())
                retryAfter = ra.toInt() * 1000;
            scheduleRetry(std::move(job), retryAfter > 0 ? retryAfter : 2000);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            completeJob(std::move(job), QStringList(job.texts.size(), QString()), replyError(reply, doc));
            return;
        }
        QStringList results = parse(doc);
        bool any = false;
        for (int i = 0; i < results.size() && i < job.texts.size(); ++i) {
            if (results[i].isEmpty())
                continue;
            any = true;
            finishTranslation(cacheKey(provider, job.from, job.to, job.texts[i]), results[i]);
        }
        if (!any) {
            completeJob(std::move(job), QStringList(job.texts.size(), QString()),
                        tr("The translation service returned nothing."));
            return;
        }
        completeJob(std::move(job), results, QString());
    });
}

void TranslationService::finishTranslation(const QString &key, const QString &result)
{
    if (!m_cache.contains(key))
        m_cacheOrder << key;
    m_cache.insert(key, result);
    while (m_cacheOrder.size() > kMaxCache)
        m_cache.remove(m_cacheOrder.takeFirst());
    m_saveTimer.start();
}

void TranslationService::loadCache()
{
    QFile file(cachePath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonArray items = QJsonDocument::fromJson(file.readAll()).array();
    for (const QJsonValue &v : items) {
        const QJsonArray pair = v.toArray();
        if (pair.size() != 2)
            continue;
        const QString key = pair[0].toString();
        if (!m_cache.contains(key))
            m_cacheOrder << key;
        m_cache.insert(key, pair[1].toString());
    }
}

void TranslationService::saveCache()
{
    const QString path = cachePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonArray items;
    for (const QString &key : std::as_const(m_cacheOrder))
        items.append(QJsonArray{key, m_cache.value(key)});
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(items).toJson(QJsonDocument::Compact));
    file.commit();
}

void TranslationService::lookup(const QString &input, const QString &lang, QObject *context, LookupCallback callback)
{
    const QString word = input.trimmed().toLower();
    if (word.isEmpty()) {
        callback({});
        return;
    }
    // dictionaryapi.dev is English-only; Wiktionary covers every language.
    if (lang.section(u'-', 0, 0) != u"en") {
        wiktionary(word, lang, context, callback);
        return;
    }
    QPointer<QObject> guard(context);
    QNetworkReply *reply =
        m_nam.get(QNetworkRequest(endpoint(QStringLiteral("https://api.dictionaryapi.dev/api/v2/entries/en/") +
                                           QString::fromLatin1(QUrl::toPercentEncoding(word)))));
    connect(reply, &QNetworkReply::finished, this, [this, reply, word, lang, guard, callback] {
        reply->deleteLater();
        if (!guard)
            return;
        DictResult result;
        if (reply->error() == QNetworkReply::NoError) {
            const QJsonObject entry = QJsonDocument::fromJson(reply->readAll()).array().at(0).toObject();
            result.phonetic = entry.value("phonetic").toString();
            for (const QJsonValue &p : entry.value("phonetics").toArray()) {
                const QJsonObject o = p.toObject();
                if (result.phonetic.isEmpty())
                    result.phonetic = o.value("text").toString();
                // Prefer a US recording when several are offered; any non-empty URL is fine.
                const QString audio = o.value("audio").toString();
                if (!audio.isEmpty() && (result.audioUrl.isEmpty() || audio.contains(u"-us.")))
                    result.audioUrl = audio;
            }
            for (const QJsonValue &m : entry.value("meanings").toArray()) {
                if (result.entries.size() >= 3)
                    break;
                DictEntry e;
                e.partOfSpeech = m.toObject().value("partOfSpeech").toString();
                QStringList laterExamples;
                for (const QJsonValue &d : m.toObject().value("definitions").toArray()) {
                    const QString example = d.toObject().value("example").toString().trimmed();
                    if (e.definitions.size() < 2) {
                        e.definitions << d.toObject().value("definition").toString();
                        e.examples << example;
                    } else if (!example.isEmpty()) {
                        // Shown definitions are capped at 2; keep examples from later definitions
                        // so they can be shown when the shown ones have none.
                        laterExamples << example;
                    }
                }
                appendLaterExamples(e, laterExamples);
                result.entries << e;
            }
        }
        if (result.entries.isEmpty())
            wiktionary(word, lang, guard, callback);
        else
            callback(result);
    });
}

void TranslationService::wiktionary(const QString &word, const QString &lang, QObject *context, LookupCallback callback)
{
    QPointer<QObject> guard(context);
    QNetworkRequest req(endpoint(QStringLiteral("https://en.wiktionary.org/api/rest_v1/page/definition/") +
                                 QString::fromLatin1(QUrl::toPercentEncoding(word))));
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("LangPlayer (https://github.com/profile-palash/langplayer-desktop)"));
    QNetworkReply *reply = m_nam.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, word, lang, guard, callback] {
        reply->deleteLater();
        if (!guard)
            return;
        static const QRegularExpression tags(QStringLiteral("<[^>]+>"));
        DictResult result;
        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        // Entries are grouped by language code; prefer the study language.
        const QString base = lang.section(u'-', 0, 0);
        QJsonArray list = root.value(base).toArray();
        if (list.isEmpty() && !root.isEmpty())
            list = root.begin().value().toArray();
        for (const QJsonValue &item : list) {
            if (result.entries.size() >= 3)
                break;
            DictEntry e;
            e.partOfSpeech = item.toObject().value("partOfSpeech").toString();
            QStringList laterExamples;
            for (const QJsonValue &d : item.toObject().value("definitions").toArray()) {
                const QJsonObject defObj = d.toObject();
                const QString def = defObj.value("definition").toString().remove(tags).trimmed();
                if (def.isEmpty())
                    continue;
                QStringList examples;
                for (const QJsonValue &ex : defObj.value("parsedExamples").toArray())
                    examples << ex.toObject().value("example").toString().remove(tags).trimmed();
                for (const QJsonValue &ex : defObj.value("examples").toArray())
                    examples << ex.toString().remove(tags).trimmed();
                examples.removeAll(QString());
                if (e.definitions.size() < 2) {
                    e.definitions << def;
                    e.examples << examples.value(0);
                } else {
                    laterExamples << examples;
                }
            }
            appendLaterExamples(e, laterExamples);
            if (!e.definitions.isEmpty())
                result.entries << e;
        }
        // Wiktionary's definition API has no audio; the media-list endpoint may still list a free recording.
        QNetworkRequest mediaReq(endpoint(QStringLiteral("https://en.wiktionary.org/api/rest_v1/page/media-list/") +
                                          QString::fromLatin1(QUrl::toPercentEncoding(word))));
        mediaReq.setHeader(QNetworkRequest::UserAgentHeader,
                           QStringLiteral("LangPlayer (https://github.com/profile-palash/langplayer-desktop)"));
        QNetworkReply *media = m_nam.get(mediaReq);
        connect(media, &QNetworkReply::finished, this, [media, result, guard, callback]() mutable {
            media->deleteLater();
            if (!guard)
                return;
            if (media->error() == QNetworkReply::NoError) {
                for (const QJsonValue &item :
                     QJsonDocument::fromJson(media->readAll()).object().value("items").toArray()) {
                    const QJsonObject o = item.toObject();
                    if (o.value("type").toString() != u"audio")
                        continue;
                    QString url = o.value("srcset").toArray().at(0).toObject().value("src").toString();
                    if (url.isEmpty())
                        url = o.value("url").toString();
                    if (url.isEmpty())
                        continue;
                    if (url.startsWith(u"//"))
                        url.prepend(u"https:");
                    else if (url.startsWith(u"/"))
                        url.prepend(u"https://en.wiktionary.org");
                    result.audioUrl = url;
                    break;
                }
            }
            callback(result);
        });
    });
}

// ── Pronunciation (audio-only libmpv; no Qt Multimedia dependency) ───────────

namespace {

class Pronouncer : public QObject
{
public:
    static Pronouncer *instance()
    {
        static Pronouncer p;
        return &p;
    }

    void play(const QString &url)
    {
        if (url.isEmpty())
            return;
        if (!m_mpv) {
            mpv_handle *handle = mpv_create();
            if (!handle)
                return;
            mpv_set_option_string(handle, "vo", "null");
            mpv_set_option_string(handle, "vid", "no");
            mpv_set_option_string(handle, "terminal", "no");
            mpv_set_option_string(handle, "audio-display", "no");
            mpv_set_option_string(handle, "idle", "yes");
            mpv_set_option_string(handle, "keep-open", "no");
            mpv_set_option_string(handle, "audio-client-name", "LangPlayer");
            if (mpv_initialize(handle) < 0) {
                mpv_destroy(handle);
                return;
            }
            m_mpv.reset(handle, [](mpv_handle *h) {
                mpv_set_wakeup_callback(h, nullptr, nullptr);
                mpv_terminate_destroy(h);
            });
            mpv_set_wakeup_callback(handle, &Pronouncer::wakeup, this);
        }
        const QByteArray uri = url.toUtf8();
        const char *cmd[] = {"loadfile", uri.constData(), "replace", nullptr};
        mpv_command(m_mpv.get(), cmd);
    }

private:
    Pronouncer() = default;

    static void wakeup(void *self)
    {
        QMetaObject::invokeMethod(static_cast<Pronouncer *>(self), &Pronouncer::drain, Qt::QueuedConnection);
    }

    void drain()
    {
        if (!m_mpv)
            return;
        for (;;) {
            mpv_event *event = mpv_wait_event(m_mpv.get(), 0);
            if (event->event_id == MPV_EVENT_NONE)
                break;
        }
    }

    std::shared_ptr<mpv_handle> m_mpv;
};

} // namespace

// ── WordLookup ──────────────────────────────────────────────────────────────

WordLookup::WordLookup(TranslationService *service, QObject *parent)
    : QObject(parent)
    , m_service(service)
{}

void WordLookup::lookup(const QString &word, const QString &studyLang, const QString &nativeLang)
{
    const int serial = ++m_serial;
    m_word = word;
    m_lang = studyLang;
    m_phonetic.clear();
    m_audioUrl.clear();
    m_translation.clear();
    m_entries.clear();
    m_translating = m_lookingUp = true;
    emit changed();

    m_service->translate(
        word, studyLang, nativeLang, this, [this, serial](const QString &result, const QString &error) {
            if (serial != m_serial)
                return;
            m_translation = result.isEmpty() ? (error.isEmpty() ? tr("(No translation available)") : error) : result;
            m_translating = false;
            emit changed();
        });
    m_service->lookup(word, studyLang, this, [this, serial](const TranslationService::DictResult &r) {
        if (serial != m_serial)
            return;
        m_phonetic = r.phonetic;
        m_audioUrl = r.audioUrl;
        for (const auto &e : r.entries)
            m_entries << QVariantMap{{"pos", e.partOfSpeech}, {"defs", e.definitions}, {"examples", e.examples}};
        m_lookingUp = false;
        emit changed();
        if (m_speakWhenLookedUp) {
            m_speakWhenLookedUp = false;
            speak();
        }
        emit pronunciationReady();
    });
}

QString WordLookup::definitionText() const
{
    QStringList blocks;
    for (const QVariant &value : m_entries) {
        const QVariantMap map = value.toMap();
        const QString pos = map.value(QStringLiteral("pos")).toString();
        const QStringList defs = map.value(QStringLiteral("defs")).toStringList();
        QString block = pos;
        for (int i = 0; i < defs.size(); ++i) {
            if (!block.isEmpty())
                block += u'\n';
            block += QString::number(i + 1) + QStringLiteral(". ") + defs.at(i);
        }
        if (!block.isEmpty())
            blocks << block;
    }
    return blocks.join(QStringLiteral("\n"));
}

QString WordLookup::wiktionaryUrl() const
{
    const QString name = Languages::displayName(m_lang);
    return QStringLiteral("https://en.wiktionary.org/wiki/%1#%2")
        .arg(QString::fromLatin1(QUrl::toPercentEncoding(m_word.toLower())), name);
}

namespace {

QString speechLangBase(const QString &lang)
{
    const QString base = lang.section(u'-', 0, 0).section(u'_', 0, 0).toLower();
    return base.isEmpty() ? QStringLiteral("en") : base;
}

QString googleVoiceLanguage(const QString &lang)
{
    const QString base = speechLangBase(lang);
    static const QHash<QString, QString> map{
        {"en", "en-US"}, {"bn", "bn-IN"}, {"es", "es-ES"}, {"fr", "fr-FR"}, {"de", "de-DE"},
        {"it", "it-IT"}, {"pt", "pt-BR"}, {"ru", "ru-RU"}, {"ja", "ja-JP"}, {"ko", "ko-KR"},
        {"zh", "cmn-CN"}, {"hi", "hi-IN"}, {"ar", "ar-XA"}, {"tr", "tr-TR"}, {"nl", "nl-NL"},
        {"pl", "pl-PL"}, {"sv", "sv-SE"}, {"id", "id-ID"}, {"vi", "vi-VN"}, {"th", "th-TH"},
    };
    return map.value(base, base);
}

QByteArray hmacSha256(const QByteArray &key, const QByteArray &data)
{
    return QMessageAuthenticationCode::hash(data, key, QCryptographicHash::Sha256);
}

QString xmlEscape(QString text)
{
    return text.replace(u'&', QStringLiteral("&amp;")).replace(u'<', QStringLiteral("&lt;"))
        .replace(u'>', QStringLiteral("&gt;")).replace(u'"', QStringLiteral("&quot;"))
        .replace(u'\'', QStringLiteral("&apos;"));
}

QString replyError(QNetworkReply *reply)
{
    const QByteArray body = reply->readAll();
    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    QString message = obj.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString();
    if (message.isEmpty())
        message = obj.value(QStringLiteral("message")).toString();
    if (message.isEmpty())
        message = obj.value(QStringLiteral("Message")).toString();
    return message.isEmpty() ? reply->errorString() : message;
}

} // namespace

void WordLookup::setSpeechError(const QString &text)
{
    if (m_speechError == text)
        return;
    m_speechError = text;
    emit speechErrorChanged();
}

void WordLookup::playAudioData(const QByteArray &bytes, const QString &suffix)
{
    if (bytes.isEmpty()) {
        setSpeechError(tr("The speech service returned no audio."));
        return;
    }
    const QString path = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                         + QStringLiteral("/langplayer-speech.") + suffix;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(bytes) != bytes.size()) {
        setSpeechError(tr("Couldn't save the speech audio."));
        return;
    }
    file.close();
    Pronouncer::instance()->play(path);
}

void WordLookup::speakWord(const QString &word, const QString &studyLang)
{
    const QString trimmed = word.trimmed();
    if (trimmed.isEmpty())
        return;
    const QString source = AppSettings::instance()->speechSource();
    const bool needsDictionary = source == u"dictionary" || source == u"espeak"
                                 || (source == u"custom"
                                     && (AppSettings::instance()->speechCustomUrl().contains(QStringLiteral("{ipa}"))
                                         || AppSettings::instance()->speechCustomBody().contains(QStringLiteral("{ipa}"))));
    if (m_word == trimmed && (!needsDictionary || !m_lookingUp) && (m_lang.isEmpty() || m_lang == studyLang)) {
        speak();
        return;
    }
    if (!needsDictionary) {
        ++m_serial;
        m_speakWhenLookedUp = false;
        m_word = trimmed;
        m_lang = studyLang;
        m_phonetic.clear();
        m_audioUrl.clear();
        m_lookingUp = false;
        speak();
        return;
    }
    m_speakWhenLookedUp = true;
    lookup(trimmed, studyLang, studyLang);
}

void WordLookup::speak()
{
    if (m_word.trimmed().isEmpty())
        return;
    setSpeechError({});
    const QString source = AppSettings::instance()->speechSource();
    if (source == u"tts") {
        if (!speakWithTts())
            setSpeechError(tr("Qt text-to-speech is not available on this computer."));
    } else if (source == u"espeak") {
        speakWithEspeak();
    } else if (source == u"google") {
        speakWithGoogle();
    } else if (source == u"azure") {
        speakWithAzure();
    } else if (source == u"polly") {
        speakWithPolly();
    } else if (source == u"custom") {
        speakWithCustomApi();
    } else {
        if (m_audioUrl.isEmpty())
            setSpeechError(m_lookingUp ? tr("Still looking up the pronunciation.")
                                       : tr("The dictionary has no audio for this word."));
        else
            Pronouncer::instance()->play(m_audioUrl);
    }
}

bool WordLookup::speakWithTts()
{
    static QTextToSpeech *tts = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (!QTextToSpeech::availableEngines().isEmpty())
            tts = new QTextToSpeech();
    }
    if (!tts)
        return false;
    const QLocale locale(speechLangBase(m_lang));
    const QList<QVoice> voices = tts->availableVoices();
    bool matched = false;
    for (const QVoice &voice : voices) {
        if (voice.locale().language() == locale.language()) {
            tts->setLocale(voice.locale());
            tts->setVoice(voice);
            matched = true;
            break;
        }
    }
    if (!matched)
        tts->setLocale(locale);
    tts->say(m_word);
    return true;
}

void WordLookup::speakWithEspeak()
{
    QString program = QStandardPaths::findExecutable(QStringLiteral("espeak-ng"));
    if (program.isEmpty())
        program = QStandardPaths::findExecutable(QStringLiteral("espeak"));
    if (program.isEmpty()) {
        setSpeechError(tr("espeak-ng is not installed."));
        return;
    }
    QString ipa = m_phonetic.trimmed();
    for (const QString &mark : {QStringLiteral("/"), QStringLiteral("["), QStringLiteral("]")})
        ipa.remove(mark);
    QStringList args;
    QString text;
    if (!ipa.isEmpty()) {
        // espeak-ng reads IPA phonemes written between [[ ]].
        args << QStringLiteral("-q");
        text = QStringLiteral("[[") + ipa + QStringLiteral("]]");
    } else {
        args << QStringLiteral("-v") << speechLangBase(m_lang);
        text = m_word;
    }
    const QString wav = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                        + QStringLiteral("/langplayer-espeak.wav");
    args << QStringLiteral("-w") << wav << text;
    auto *proc = new QProcess(this);
    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            setSpeechError(tr("Couldn't start espeak-ng."));
        proc->deleteLater();
    });
    connect(proc, &QProcess::finished, this, [this, proc, wav](int code, QProcess::ExitStatus status) {
        proc->deleteLater();
        if (status != QProcess::NormalExit || code != 0 || !QFileInfo::exists(wav)) {
            setSpeechError(tr("espeak-ng could not speak this word."));
            return;
        }
        Pronouncer::instance()->play(wav);
    });
    proc->start(program, args);
}

void WordLookup::speakWithGoogle()
{
    const QString key = AppSettings::instance()->speechGoogleKey().trimmed();
    if (key.isEmpty()) {
        setSpeechError(tr("Add a Google Cloud Text-to-Speech API key in Settings → Dictionary."));
        return;
    }
    QUrl url(QStringLiteral("https://texttospeech.googleapis.com/v1/text:synthesize"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("key"), key);
    url.setQuery(query);
    const QString language = googleVoiceLanguage(m_lang);
    const QJsonObject body{
        {"input", QJsonObject{{"text", m_word}}},
        {"voice", QJsonObject{{"languageCode", language}}},
        {"audioConfig", QJsonObject{{"audioEncoding", "MP3"}}},
    };
    QNetworkRequest req{url};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_service->network()->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            setSpeechError(tr("Google Text-to-Speech: %1").arg(replyError(reply)));
            return;
        }
        const QByteArray audio = QByteArray::fromBase64(
            QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("audioContent")).toString().toLatin1());
        playAudioData(audio, QStringLiteral("mp3"));
    });
}

void WordLookup::speakWithAzure()
{
    AppSettings *settings = AppSettings::instance();
    const QString key = settings->speechAzureKey().trimmed();
    const QString region = settings->speechAzureRegion().trimmed();
    if (key.isEmpty() || region.isEmpty()) {
        setSpeechError(tr("Add the Azure Speech key and region in Settings → Dictionary."));
        return;
    }
    QString voice = settings->speechAzureVoice().trimmed();
    QString locale = googleVoiceLanguage(m_lang);
    if (voice.isEmpty())
        voice = locale + QStringLiteral("-Standard-A");
    else
        locale = voice.section(u'-', 0, 1);
    const QString ssml = QStringLiteral("<speak version='1.0' xml:lang='%1'><voice name='%2'>%3</voice></speak>")
                             .arg(xmlEscape(locale), xmlEscape(voice), xmlEscape(m_word));
    QNetworkRequest req{QUrl(QStringLiteral("https://%1.tts.speech.microsoft.com/cognitiveservices/v1").arg(region))};
    req.setRawHeader("Ocp-Apim-Subscription-Key", key.toUtf8());
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/ssml+xml"));
    req.setRawHeader("X-Microsoft-OutputFormat", "audio-24khz-48kbitrate-mono-mp3");
    req.setRawHeader("User-Agent", "LangPlayer");
    QNetworkReply *reply = m_service->network()->post(req, ssml.toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            setSpeechError(tr("Azure Speech: %1").arg(replyError(reply)));
            return;
        }
        playAudioData(reply->readAll(), QStringLiteral("mp3"));
    });
}

void WordLookup::speakWithPolly()
{
    AppSettings *settings = AppSettings::instance();
    const QString access = settings->speechPollyAccessKey().trimmed();
    const QString secret = settings->speechPollySecretKey().trimmed();
    QString region = settings->speechPollyRegion().trimmed();
    QString voice = settings->speechPollyVoice().trimmed();
    if (region.isEmpty())
        region = QStringLiteral("us-east-1");
    if (voice.isEmpty())
        voice = QStringLiteral("Joanna");
    if (access.isEmpty() || secret.isEmpty()) {
        setSpeechError(tr("Add the Amazon Polly access key and secret key in Settings → Dictionary."));
        return;
    }
    const QByteArray payload = QJsonDocument(QJsonObject{
        {"Text", m_word}, {"OutputFormat", "mp3"}, {"VoiceId", voice}, {"Engine", "standard"},
    }).toJson(QJsonDocument::Compact);
    const QString host = QStringLiteral("polly.%1.amazonaws.com").arg(region);
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const QByteArray amzDate = now.toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'")).toLatin1();
    const QByteArray dateStamp = now.toString(QStringLiteral("yyyyMMdd")).toLatin1();
    const QByteArray canonicalHeaders = "content-type:application/json\nhost:" + host.toLatin1()
                                        + "\nx-amz-date:" + amzDate + "\n";
    const QByteArray signedHeaders = "content-type;host;x-amz-date";
    const QByteArray payloadHash = QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();
    const QByteArray canonicalRequest = "POST\n/v1/speech\n\n" + canonicalHeaders + "\n" + signedHeaders + "\n" + payloadHash;
    const QByteArray scope = dateStamp + "/" + region.toLatin1() + "/polly/aws4_request";
    const QByteArray stringToSign = "AWS4-HMAC-SHA256\n" + amzDate + "\n" + scope + "\n"
                                    + QCryptographicHash::hash(canonicalRequest, QCryptographicHash::Sha256).toHex();
    QByteArray kDate = hmacSha256("AWS4" + secret.toUtf8(), dateStamp);
    QByteArray kRegion = hmacSha256(kDate, region.toLatin1());
    QByteArray kService = hmacSha256(kRegion, "polly");
    QByteArray kSigning = hmacSha256(kService, "aws4_request");
    const QByteArray signature = hmacSha256(kSigning, stringToSign).toHex();
    const QByteArray authorization = "AWS4-HMAC-SHA256 Credential=" + access.toUtf8() + "/" + scope
                                     + ", SignedHeaders=" + signedHeaders + ", Signature=" + signature;
    QNetworkRequest req{QUrl(QStringLiteral("https://%1/v1/speech").arg(host))};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("X-Amz-Date", amzDate);
    req.setRawHeader("Authorization", authorization);
    QNetworkReply *reply = m_service->network()->post(req, payload);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            setSpeechError(tr("Amazon Polly: %1").arg(replyError(reply)));
            return;
        }
        playAudioData(reply->readAll(), QStringLiteral("mp3"));
    });
}

void WordLookup::speakWithCustomApi()
{
    AppSettings *settings = AppSettings::instance();
    QString urlText = settings->speechCustomUrl().trimmed();
    if (urlText.isEmpty()) {
        setSpeechError(tr("Add the custom speech API URL in Settings → Dictionary."));
        return;
    }
    const auto fill = [&](QString text, bool encode) {
        const auto value = [&](const QString &v) {
            return encode ? QString::fromLatin1(QUrl::toPercentEncoding(v)) : v;
        };
        return text.replace(QStringLiteral("{word}"), value(m_word))
            .replace(QStringLiteral("{lang}"), value(speechLangBase(m_lang)))
            .replace(QStringLiteral("{ipa}"), value(m_phonetic));
    };
    QNetworkRequest req{QUrl(fill(urlText, true))};
    for (const QString &line : settings->speechCustomHeaders().split(u'\n')) {
        const int colon = line.indexOf(u':');
        if (colon > 0)
            req.setRawHeader(line.left(colon).trimmed().toUtf8(), line.mid(colon + 1).trimmed().toUtf8());
    }
    QNetworkReply *reply = nullptr;
    if (settings->speechCustomMethod().trimmed().toUpper() == u"POST") {
        QString body = fill(settings->speechCustomBody(), false);
        if (!req.header(QNetworkRequest::ContentTypeHeader).isValid())
            req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        reply = m_service->network()->post(req, body.toUtf8());
    } else {
        reply = m_service->network()->get(req);
    }
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            setSpeechError(tr("Custom speech API: %1").arg(replyError(reply)));
            return;
        }
        const QByteArray data = reply->readAll();
        const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString();
        if (type.contains(QStringLiteral("json"))) {
            // Accept {"audioContent": "<base64>"} or {"audio_url": "..."} / {"url": "..."}.
            const QJsonObject obj = QJsonDocument::fromJson(data).object();
            const QString b64 = obj.value(QStringLiteral("audioContent")).toString();
            if (!b64.isEmpty()) {
                playAudioData(QByteArray::fromBase64(b64.toLatin1()), QStringLiteral("mp3"));
                return;
            }
            QString link = obj.value(QStringLiteral("audio_url")).toString();
            if (link.isEmpty())
                link = obj.value(QStringLiteral("url")).toString();
            if (!link.isEmpty()) {
                Pronouncer::instance()->play(link);
                return;
            }
            setSpeechError(tr("The custom speech API returned JSON without audio."));
            return;
        }
        QString suffix = QStringLiteral("mp3");
        if (type.contains(QStringLiteral("wav")))
            suffix = QStringLiteral("wav");
        else if (type.contains(QStringLiteral("ogg")))
            suffix = QStringLiteral("ogg");
        playAudioData(data, suffix);
    });
}
