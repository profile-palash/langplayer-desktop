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

QString TranslationService::cacheKey(const QString &provider, const QString &from, const QString &to,
                                     const QString &text) const
{
    return provider + u'|' + from + u'|' + to + u'|' + text;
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
    // A translation already shown stays usable offline and when saving,
    // whichever add-on (or older built-in provider) made it, even if that
    // add-on was later removed. Cache keys end with "|from|to|text".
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

    QStringList results(trimmed.size());
    QStringList missing;
    QList<int> missingAt;
    for (int i = 0; i < trimmed.size(); ++i) {
        if (trimmed[i].isEmpty())
            continue;
        // Already-shown translations count, whichever add-on made them,
        // so a repeated line never costs a second request.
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

    constexpr int limit = 10; // Session sends batches of 10; keep the limit aligned.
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
    Job job = m_queue.takeFirst();
    if (!job.context) {
        pump();
        return;
    }
    m_busy = true;
    dispatch(std::move(job));
}

void TranslationService::completeJob(Job job, const QStringList &results, const QString &error)
{
    m_busy = false;
    if (job.context && job.callback)
        job.callback(results, error);
    pump();
}

void TranslationService::dispatch(Job job)
{
    // Add-on only (issue #131): provider fixes ship as an add-on update,
    // not a LangPlayer release, and there is no built-in provider behind
    // it. The add-on is looked up for every job, so installing or
    // updating one takes effect for new lines without restarting.
    if (const Plugins::Plugin *addon = Plugins::instance()->translatePluginFor(job.from, job.to)) {
        dispatchViaAddon(std::move(job), addon->id);
        return;
    }
    completeJob(std::move(job), QStringList(job.texts.size(), QString()),
                tr("Install a translation add-on in Settings → Add-ons to translate new lines."));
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
            // Removed or switched off mid-batch: lines already done stay
            // cached, the rest get the plain install message.
            completeJob(std::move(state->job), state->results,
                        tr("Install a translation add-on in Settings → Add-ons to translate new lines."));
            return;
        }
        const Plugins::Plugin plugin = *found;
        const qsizetype at = state->at;
        Plugins::instance()->translate(
            plugin, state->job.texts[at], state->job.from, state->job.to,
            [this, state, step, at, addonId](const QString &translated, const QString &error) {
                if (!error.isEmpty() || translated.isEmpty()) {
                    // Plain message only, never the provider's own words:
                    // lines already done stay cached and shown.
                    completeJob(std::move(state->job), state->results,
                                tr("The translation add-on could not translate that. Check it in "
                                   "Settings → Add-ons, or try again."));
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
    m_translationCached = !m_service->cachedTranslation(word, studyLang, nativeLang).isEmpty();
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
