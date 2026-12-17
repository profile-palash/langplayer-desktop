#include "translation.h"

#include "appsettings.h"
#include "languages.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QNetworkReply>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QVariant>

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

void TranslationService::translate(const QString &input, const QString &from, const QString &to, QObject *context,
                                   TranslateCallback callback)
{
    const QString text = input.trimmed();
    QPointer<QObject> guard(context);
    auto deliver = [guard, callback](const QString &result, const QString &error) {
        if (guard)
            callback(result, error);
    };
    if (text.isEmpty()) {
        deliver(QString(), QString());
        return;
    }
    if (Languages::sameLanguage(from, to)) {
        deliver(text, QString());
        return;
    }

    AppSettings *settings = AppSettings::instance();
    const QString provider = settings->translationProvider();
    const QString apiKey = settings->apiKey().trimmed();
    const QString key = provider + u'|' + from + u'|' + to + u'|' + text;
    if (const auto it = m_cache.constFind(key); it != m_cache.cend()) {
        deliver(*it, QString());
        return;
    }

    QNetworkReply *reply = nullptr;
    std::function<QString(const QJsonDocument &)> parse;
    const bool needsKey = provider == u"gemini" || provider == u"openai" || provider == u"deepl";
    if (needsKey && apiKey.isEmpty()) {
        deliver(QString(), tr("This translation provider needs an API key (Settings)."));
        return;
    }

    if (provider == u"mymemory") {
        QUrl url = endpoint(QStringLiteral("https://api.mymemory.translated.net/get"));
        url.setQuery(QString::fromLatin1(formEncode({{"q", text}, {"langpair", from + u'|' + to}})));
        reply = m_nam.get(QNetworkRequest(url));
        parse = [](const QJsonDocument &d) {
            return d.object().value("responseData").toObject().value("translatedText").toString();
        };
    } else if (provider == u"gemini") {
        QNetworkRequest req(endpoint(QStringLiteral(
            "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent")));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setRawHeader("x-goog-api-key", apiKey.toUtf8());
        const QString prompt = QStringLiteral("Translate the following %1 subtitle line concisely into %2. "
                                              "Return only the translation:\n%3")
                                   .arg(Languages::displayName(from), Languages::displayName(to), text);
        const QJsonObject body{
            {"contents", QJsonArray{QJsonObject{{"parts", QJsonArray{QJsonObject{{"text", prompt}}}}}}}};
        reply = m_nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
        parse = [](const QJsonDocument &d) {
            return d.object()["candidates"]
                .toArray()
                .at(0)
                .toObject()["content"]
                .toObject()["parts"]
                .toArray()
                .at(0)
                .toObject()["text"]
                .toString()
                .trimmed();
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
                             {"content", QStringLiteral("Translate from %1 to %2. Reply only with the translation.")
                                             .arg(Languages::displayName(from), Languages::displayName(to))}},
                 QJsonObject{{"role", "user"}, {"content", text}},
             }},
        };
        reply = m_nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
        parse = [](const QJsonDocument &d) {
            return d.object()["choices"]
                .toArray()
                .at(0)
                .toObject()["message"]
                .toObject()["content"]
                .toString()
                .trimmed();
        };
    } else if (provider == u"deepl") {
        // Free-tier keys end in ":fx" and use their own host.
        const QString host = apiKey.endsWith(QStringLiteral(":fx")) ? QStringLiteral("https://api-free.deepl.com")
                                                                    : QStringLiteral("https://api.deepl.com");
        QNetworkRequest req(endpoint(host + QStringLiteral("/v2/translate")));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
        req.setRawHeader("Authorization", "DeepL-Auth-Key " + apiKey.toUtf8());
        reply = m_nam.post(req, formEncode({{"text", text},
                                            {"source_lang", deeplLanguage(from, false)},
                                            {"target_lang", deeplLanguage(to, true)}}));
        parse = [](const QJsonDocument &d) {
            return d.object()["translations"].toArray().at(0).toObject()["text"].toString();
        };
    } else {
        QUrl url = endpoint(QStringLiteral("https://translate.googleapis.com/translate_a/single"));
        url.setQuery(
            QString::fromLatin1(formEncode({{"client", "gtx"}, {"sl", from}, {"tl", to}, {"dt", "t"}, {"q", text}})));
        reply = m_nam.get(QNetworkRequest(url));
        parse = [](const QJsonDocument &d) {
            QString out;
            for (const QJsonValue &seg : d.array().at(0).toArray())
                out += seg.toArray().at(0).toString();
            return out;
        };
    }

    connect(reply, &QNetworkReply::finished, this, [this, reply, parse, deliver, key] {
        reply->deleteLater();
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        if (reply->error() != QNetworkReply::NoError) {
            deliver(QString(), replyError(reply, doc));
            return;
        }
        const QString result = parse(doc);
        if (result.isEmpty()) {
            deliver(QString(), tr("The translation service returned nothing."));
            return;
        }
        finishTranslation(key, result);
        deliver(result, QString());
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
        if (!m_audioUrl.isEmpty())
            emit pronunciationReady();
    });
}

QString WordLookup::wiktionaryUrl() const
{
    const QString name = Languages::displayName(m_lang);
    return QStringLiteral("https://en.wiktionary.org/wiki/%1#%2")
        .arg(QString::fromLatin1(QUrl::toPercentEncoding(m_word.toLower())), name);
}

void WordLookup::playAudio()
{
    Pronouncer::instance()->play(m_audioUrl);
}
