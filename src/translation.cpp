#include "translation.h"

#include "appsettings.h"
#include "googleauth.h"
#include "languages.h"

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
    const QString apiKey = settings->apiKey().trimmed();
    const bool needsKey = provider == u"gemini" || provider == u"openai" || provider == u"deepl";
    if (needsKey && apiKey.isEmpty()) {
        deliver(QStringList(trimmed.size(), QString()), tr("This translation provider needs an API key (Settings)."));
        return;
    }
    // Channel 1 (Google Translate free) and Channel 2 (MyMemory) stay off until Google sign-in.
    if ((provider == u"gtx" || provider == u"mymemory") && !GoogleAuth::instance()->signedIn()) {
        deliver(QStringList(trimmed.size(), QString()), tr("Sign in with Google to use this translation channel."));
        return;
    }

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
    const QString apiKey = settings->apiKey().trimmed();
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
        // `de` is the signed-in email. Signed out (or Channel 1) never sends it.
        const QString email = GoogleAuth::instance()->signedIn() ? GoogleAuth::instance()->email() : QString();
        QUrl url = myMemoryRequestUrl(numbered, from, to, email);
        if (!m_baseOverride.isEmpty())
            url = endpoint(url.toString());
        reply = m_nam.get(QNetworkRequest(url));
        parse = [this, n = texts.size()](const QJsonDocument &d) {
            const QString raw = d.object().value("responseData").toObject().value("translatedText").toString();
            return parseNumbered(raw, n);
        };
    } else if (provider == u"gemini") {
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
    } else if (provider == u"openai") {
        QString base = settings->openaiBaseUrl().trimmed();
        while (base.endsWith(u'/'))
            base.chop(1);
        QNetworkRequest req(endpoint(base + QStringLiteral("/chat/completions")));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setRawHeader("Authorization", "Bearer " + apiKey.toUtf8());
        const QJsonObject body{
            {"model", settings->openaiModel()},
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
    } else if (provider == u"deepl") {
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
        parse = [n = texts.size()](const QJsonDocument &d) {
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
                for (const QJsonValue &d : m.toObject().value("definitions").toArray()) {
                    if (e.definitions.size() >= 2)
                        break;
                    e.definitions << d.toObject().value("definition").toString();
                }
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
            for (const QJsonValue &d : item.toObject().value("definitions").toArray()) {
                if (e.definitions.size() >= 2)
                    break;
                const QString def = d.toObject().value("definition").toString().remove(tags).trimmed();
                if (!def.isEmpty())
                    e.definitions << def;
            }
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
            m_entries << QVariantMap{{"pos", e.partOfSpeech}, {"defs", e.definitions}};
        m_lookingUp = false;
        emit changed();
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

void WordLookup::speak()
{
    if (m_word.trimmed().isEmpty())
        return;
    if (!m_audioUrl.isEmpty()) {
        Pronouncer::instance()->play(m_audioUrl);
        return;
    }
    speakWithTts();
}

void WordLookup::speakWithTts()
{
    static QTextToSpeech *tts = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (!QTextToSpeech::availableEngines().isEmpty())
            tts = new QTextToSpeech();
    }
    if (tts) {
        const QString base = m_lang.section(u'-', 0, 0).section(u'_', 0, 0);
        const QLocale locale(base.isEmpty() ? QStringLiteral("en") : base);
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
        return;
    }
    speakWithTranslateTts();
}

void WordLookup::speakWithTranslateTts()
{
    const QString tl = m_lang.section(u'-', 0, 0).section(u'_', 0, 0);
    QUrl url(QStringLiteral("https://translate.google.com/translate_tts"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("ie"), QStringLiteral("UTF-8"));
    query.addQueryItem(QStringLiteral("client"), QStringLiteral("tw-ob"));
    query.addQueryItem(QStringLiteral("tl"), tl.isEmpty() ? QStringLiteral("en") : tl);
    query.addQueryItem(QStringLiteral("q"), m_word.left(200));
    url.setQuery(query);
    Pronouncer::instance()->play(url.toString(QUrl::FullyEncoded));
}
