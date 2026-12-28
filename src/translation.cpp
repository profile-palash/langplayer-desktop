#include "translation.h"

#include "appsettings.h"
#include "dictionarypacks.h"
#include "languages.h"
#include "plugins.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkReply>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTextToSpeech>
#include <QUrl>
#include <QVariant>
#include <QVoice>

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

QString TranslationService::cachedTranslation(const QString &text, const QString &from, const QString &to) const
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return {};
    if (Languages::sameLanguage(from, to))
        return trimmed;
    const QString provider = AppSettings::instance()->translationProvider();
    const QString own = m_cache.value(cacheKey(provider, from, to, trimmed));
    if (!own.isEmpty())
        return own;
    // A translation already shown may have come from a translate add-on
    // (cached under "addon:<id>"); it stays usable offline and when saving,
    // even if the add-on was later removed.
    const QString suffix = u'|' + from + u'|' + to + u'|' + trimmed;
    for (auto it = m_cache.constBegin(); it != m_cache.constEnd(); ++it) {
        if (it.key().endsWith(suffix) && !it.value().isEmpty())
            return it.value();
    }
    return {};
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
    if (provider.startsWith(QStringLiteral("api:")) && api.isEmpty() && m_baseOverride.isEmpty() &&
        !Plugins::instance()->translatePluginFor(from, to)) {
        deliver(QStringList(trimmed.size(), QString()),
                tr("The AI API chosen for translation no longer exists (Settings)."));
        return;
    }
    // An installed translate add-on is tried first, so a missing built-in
    // API key must not block it; the key only matters for the fallback.
    const bool hasAddon = m_baseOverride.isEmpty() && Plugins::instance()->translatePluginFor(from, to) != nullptr;
    const bool needsKey = !api.isEmpty() && !hasAddon;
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
        // Already-shown translations count, whichever provider or add-on
        // made them, so a repeated line never costs a second request.
        const QString cached = cachedTranslation(trimmed[i], from, to);
        if (!cached.isEmpty()) {
            results[i] = cached;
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
    // An installed translate add-on goes first (issue #98): provider fixes
    // then ship as an add-on update, not a LangPlayer release. The built-in
    // providers below stay as the fallback for now, so translation keeps
    // working with no add-on installed. Tests point the built-ins at a
    // local server (base override), so they never reach an add-on.
    if (m_baseOverride.isEmpty()) {
        if (const Plugins::Plugin *addon = Plugins::instance()->translatePluginFor(job.from, job.to)) {
            dispatchViaAddon(std::move(job), addon->id);
            return;
        }
    }
    dispatchBuiltin(std::move(job));
}

void TranslationService::dispatchViaAddon(Job job, const QString &addonId)
{
    struct State {
        Job job;
        QStringList results;
        qsizetype at = 0;
    };
    auto state = std::make_shared<State>();
    state->results = QStringList(job.texts.size());
    state->job = std::move(job);
    // One line at a time: the contract is a single word or line per run,
    // and lookahead batches must not spawn a process per line at once.
    auto step = std::make_shared<std::function<void()>>();
    *step = [this, state, step, addonId]() {
        if (state->at >= state->job.texts.size()) {
            completeJob(std::move(state->job), state->results, QString());
            return;
        }
        const Plugins::Plugin *found = Plugins::instance()->translatePluginFor(state->job.from, state->job.to);
        if (!found || found->id != addonId) {
            // Removed or switched off mid-batch: built-ins take the job.
            dispatchBuiltin(std::move(state->job));
            return;
        }
        const Plugins::Plugin plugin = *found;
        const qsizetype at = state->at;
        Plugins::instance()->translate(
            plugin, state->job.texts[at], state->job.from, state->job.to,
            [this, state, step, at, addonId](const QString &translated, const QString &error) {
                if (!error.isEmpty() || translated.isEmpty()) {
                    // Plain fallback, no error shown: lines already done
                    // stay cached, the built-in providers redo the job.
                    dispatchBuiltin(std::move(state->job));
                    return;
                }
                state->results[at] = translated;
                finishTranslation(
                    cacheKey(QStringLiteral("addon:") + addonId, state->job.from, state->job.to, state->job.texts[at]),
                    translated);
                state->at = at + 1;
                (*step)();
            });
    };
    (*step)();
}

void TranslationService::dispatchBuiltin(Job job)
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
            {"model", api.value(QStringLiteral("model")).toString().isEmpty()
                          ? QStringLiteral("gpt-4o-mini")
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
            // Plain words, whatever the service said: the offline
            // dictionary and already-shown translations keep working, and
            // a translation add-on can be installed without an app update.
            Q_UNUSED(doc);
            completeJob(std::move(job), QStringList(job.texts.size(), QString()),
                        tr("Could not translate. Check your internet, or install a translation "
                           "add-on in Settings → Add-ons."));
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
                        tr("Could not translate. Check your internet, or install a translation "
                           "add-on in Settings → Add-ons."));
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
    // Offline pack first (separate download, data only); online is the
    // fallback unless offline dictionary only is on, in which case no
    // outside service is asked at all.
    const bool offlineOnly = AppSettings::instance()->offlineDictionary();
    if (m_baseOverride.isEmpty() || offlineOnly) {
        const auto offline = DictionaryPacks::instance()->lookup(word, lang);
        if (offline.found()) {
            DictResult result;
            result.phonetic = offline.phonetic;
            result.source = offline.packName;
            result.offline = true;
            for (const auto &e : offline.entries)
                result.entries << DictEntry{e.partOfSpeech, e.definitions, e.examples};
            callback(result);
            return;
        }
    }
    if (offlineOnly) {
        DictResult result;
        result.offline = true;
        callback(result);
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
                if (result.phonetic.isEmpty())
                    result.phonetic = p.toObject().value("text").toString();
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
        if (result.entries.isEmpty()) {
            wiktionary(word, lang, guard, callback);
        } else {
            result.source = tr("Online dictionary");
            callback(result);
        }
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
        if (!result.entries.isEmpty())
            result.source = tr("Online dictionary");
        callback(result);
    });
}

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
    m_translation.clear();
    m_source.clear();
    m_offline = false;
    m_entries.clear();
    m_translating = m_lookingUp = true;
    emit changed();

    if (AppSettings::instance()->offlineDictionary()) {
        // Offline: the dictionary content comes from a downloaded pack and
        // the translation is only one already shown before (cached). No new
        // outside service is asked, so saving keeps exactly what is shown.
        m_translation = m_service->cachedTranslation(word, studyLang, nativeLang);
        m_translating = false;
        emit changed();
    } else {
        m_service->translate(
            word, studyLang, nativeLang, this, [this, serial](const QString &result, const QString &error) {
                if (serial != m_serial)
                    return;
                m_translation =
                    result.isEmpty() ? (error.isEmpty() ? tr("(No translation available)") : error) : result;
                m_translating = false;
                emit changed();
            });
    }
    m_service->lookup(word, studyLang, this, [this, serial](const TranslationService::DictResult &r) {
        if (serial != m_serial)
            return;
        m_phonetic = r.phonetic;
        m_source = r.source;
        m_offline = r.offline;
        for (const auto &e : r.entries)
            m_entries << QVariantMap{{"pos", e.partOfSpeech}, {"defs", e.definitions}, {"examples", e.examples}};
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

namespace {

QString speechLangBase(const QString &lang)
{
    const QString base = lang.section(u'-', 0, 0).section(u'_', 0, 0).toLower();
    return base.isEmpty() ? QStringLiteral("en") : base;
}

// The one built-in voice engine, created on first use. Null when this
// computer has no system text-to-speech at all.
QTextToSpeech *systemTts()
{
    static QTextToSpeech *tts = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (!QTextToSpeech::availableEngines().isEmpty())
            tts = new QTextToSpeech();
    }
    return tts;
}

} // namespace

void WordLookup::setSpeechError(const QString &text)
{
    if (m_speechError == text)
        return;
    m_speechError = text;
    emit speechErrorChanged();
}

QVariantList WordLookup::systemVoices()
{
    QVariantList out;
    QTextToSpeech *tts = systemTts();
    if (!tts)
        return out;
    // Some engines list their voices only once ready; refresh Settings then.
    if (!m_voicesWatched) {
        m_voicesWatched = true;
        connect(tts, &QTextToSpeech::stateChanged, this, [this](QTextToSpeech::State state) {
            if (state == QTextToSpeech::Ready)
                emit systemVoicesChanged();
        });
    }
    QSet<QString> seen;
    for (const QVoice &voice : tts->availableVoices()) {
        const QString name = voice.name().trimmed();
        const QString locale = voice.locale().name().replace(u'_', u'-');
        if (name.isEmpty() || seen.contains(name + u'|' + locale))
            continue;
        seen.insert(name + u'|' + locale);
        out << QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("locale"), locale}};
    }
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap x = a.toMap();
        const QVariantMap y = b.toMap();
        const int byLocale =
            x.value(QStringLiteral("locale")).toString().compare(y.value(QStringLiteral("locale")).toString());
        if (byLocale != 0)
            return byLocale < 0;
        return x.value(QStringLiteral("name")).toString() < y.value(QStringLiteral("name")).toString();
    });
    return out;
}

void WordLookup::speakWord(const QString &word, const QString &studyLang)
{
    const QString trimmed = word.trimmed();
    if (trimmed.isEmpty())
        return;
    if (m_word != trimmed || (!m_lang.isEmpty() && m_lang != studyLang)) {
        ++m_serial;
        m_word = trimmed;
        m_lang = studyLang;
        m_phonetic.clear();
        m_lookingUp = false;
    }
    speak();
}

void WordLookup::speak()
{
    const QString word = m_word.trimmed();
    if (word.isEmpty())
        return;
    const QString lang = m_lang;
    const int serial = ++m_speechSerial;
    setSpeechError({});

    // A downloaded voice for this language speaks first. It runs as a
    // separate program and answers in its own time, so the word, language
    // and serial are captured: a late failure for an old word must not
    // speak over, or report an error for, the word now on screen.
    Plugins *plugins = Plugins::instance();
    if (const Plugins::Plugin *voice = plugins->voicePluginFor(speechLangBase(lang))) {
        const Plugins::Plugin plugin = *voice;
        plugins->speak(plugin, word, lang, [this, serial, word, lang](bool spoken, const QString &) {
            if (serial != m_speechSerial || spoken)
                return;
            if (!speakWithTts(word, lang))
                setSpeechError(tr("Could not speak this word. No voice is available for this language "
                                  "on this computer."));
        });
        return;
    }
    if (!speakWithTts(word, lang))
        setSpeechError(tr("Could not speak this word. No voice is available for this language "
                          "on this computer."));
}

bool WordLookup::speakWithTts(const QString &word, const QString &lang)
{
    QTextToSpeech *tts = systemTts();
    if (!tts)
        return false;
    const QLocale locale(speechLangBase(lang));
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
    tts->say(word);
    return true;
}
