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
#include <QPointer>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTextToSpeech>
#include <QUrl>
#include <QVariant>
#include <QVoice>

#include <algorithm>
#include <memory>

namespace {

constexpr int kMaxCache = 4000;

QString cachePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/translations.json");
}

} // namespace

TranslationService::TranslationService(QObject *parent)
    : QObject(parent)
{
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

QString TranslationService::cacheKey(const QString &provider, const QString &from, const QString &to,
                                     const QString &text) const
{
    return provider + u'|' + from + u'|' + to + u'|' + text;
}

void TranslationService::translate(const QString &input, const QString &from, const QString &to, QObject *context,
                                   TranslateCallback callback, bool priority)
{
    translateMany(
        {input}, from, to, context,
        [callback](const QStringList &results, const QString &error) { callback(results.value(0), error); }, {},
        priority);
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
    // add-on was later removed. Cache keys end with "|from|to|text";
    // the suffix index (#180) finds them without scanning the cache.
    const QString suffix = u'|' + from + u'|' + to + u'|' + trimmed;
    for (const QString &key : m_cacheBySuffix.value(suffix)) {
        const QString value = m_cache.value(key);
        if (!value.isEmpty())
            return value;
    }
    return {};
}

void TranslationService::translateMany(const QStringList &texts, const QString &from, const QString &to,
                                       QObject *context, TranslateManyCallback callback, TranslateManyCallback progress,
                                       bool priority)
{
    QPointer<QObject> guard(context);
    auto deliver = [guard, callback](const QStringList &results, const QString &error) {
        if (guard)
            callback(results, error);
    };
    auto report = [guard, progress](const QStringList &results) {
        if (guard && progress)
            progress(results, QString());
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

    constexpr int limit = 10;           // Session sends batches of 10; keep the limit aligned.
    constexpr int maxBatchChars = 8000; // One provider call must stay a sane size.
    int offset = 0;
    auto shared = std::make_shared<QStringList>(results);
    auto errorShared = std::make_shared<QString>();
    auto remaining = std::make_shared<int>(0);

    auto finishChunk = [deliver, shared, errorShared, remaining]() {
        if (--(*remaining) > 0)
            return;
        deliver(*shared, *errorShared);
    };
    // Lines already cached show at once, before the add-on answers (#175).
    if (std::any_of(shared->cbegin(), shared->cend(), [](const QString &r) { return !r.isEmpty(); }))
        report(*shared);

    while (offset < missing.size()) {
        int n = 0;
        int chars = 0;
        while (offset + n < missing.size() && n < limit &&
               (n == 0 || chars + missing[offset + n].size() <= maxBatchChars)) {
            chars += missing[offset + n].size();
            ++n;
        }
        QStringList chunk = missing.mid(offset, n);
        QList<int> chunkAt = missingAt.mid(offset, n);
        offset += n;
        ++(*remaining);
        auto job = std::make_shared<Job>();
        job->texts = chunk;
        job->results = QStringList(chunk.size());
        job->from = from;
        job->to = to;
        job->context = context;
        job->priority = priority;
        job->callback = [shared, errorShared, chunkAt, finishChunk](const QStringList &part, const QString &error) {
            for (int i = 0; i < chunkAt.size() && i < part.size(); ++i)
                (*shared)[chunkAt[i]] = part[i];
            if (!error.isEmpty() && errorShared->isEmpty())
                *errorShared = error;
            finishChunk();
        };
        job->progress = [shared, chunkAt, report](const QStringList &part, const QString &) {
            for (int i = 0; i < chunkAt.size() && i < part.size(); ++i)
                if (!part[i].isEmpty())
                    (*shared)[chunkAt[i]] = part[i];
            report(*shared);
        };
        enqueue(job);
    }
}

void TranslationService::enqueue(JobPtr job)
{
    if (job->priority) {
        // Ahead of queued lookahead, behind words clicked earlier (#175).
        qsizetype at = 0;
        while (at < m_queue.size() && m_queue.at(at)->priority)
            ++at;
        m_queue.insert(at, job);
    } else {
        m_queue.append(job);
    }
    pump();
}

void TranslationService::pump()
{
    if (m_active || m_queue.isEmpty())
        return;
    JobPtr job = m_queue.takeFirst();
    if (!job->context) {
        pump();
        return;
    }
    m_active = job;
    dispatch(job);
}

void TranslationService::completeJob(JobPtr job, const QString &error)
{
    if (m_active == job)
        m_active.reset();
    if (job->context && job->callback)
        job->callback(job->results, error);
    pump();
}

void TranslationService::reportProgress(const JobPtr &job)
{
    if (job->context && job->progress)
        job->progress(job->results, QString());
}

bool TranslationService::yieldToPriority(const JobPtr &job)
{
    if (job->priority)
        return false;
    bool waiting = false;
    for (const JobPtr &queued : m_queue)
        waiting = waiting || queued->priority;
    if (!waiting)
        return false;
    // Pause this lookahead batch between lines; it resumes right after
    // the clicked word, ahead of other queued lookahead, so playback
    // translation is delayed by one word, never starved (#175).
    if (m_active == job)
        m_active.reset();
    // Paused, not failed: the same provider resumes this job.
    job->triedAddonIds.clear();
    qsizetype at = 0;
    while (at < m_queue.size() && m_queue.at(at)->priority)
        ++at;
    m_queue.insert(at, job);
    pump();
    return true;
}

void TranslationService::dispatch(JobPtr job)
{
    // Add-on only (issue #131): provider fixes ship as an add-on update,
    // not a LangPlayer release, and there is no built-in provider behind
    // it. The add-on is looked up for every job, so installing or
    // updating one takes effect for new lines without restarting.
    // Preferred provider for the pair first; providers already tried
    // for this job are skipped, so a failure falls through to the
    // next enabled provider before any plain error (#227).
    const QString pair = QStringLiteral("translate:") + job->from.trimmed().toLower() + u'>' +
                         job->to.trimmed().toLower();
    for (const Plugins::Plugin &addon : Plugins::instance()->providersFor(pair)) {
        if (job->triedAddonIds.contains(addon.id))
            continue;
        if (!Plugins::languageMatches(addon.languages, job->from) ||
            !Plugins::languageMatches(addon.languages, job->to))
            continue;
        job->triedAddonIds << addon.id;
        dispatchViaAddon(job, addon.id);
        return;
    }
    completeJob(job, job->triedAddonIds.isEmpty()
                         ? tr("Install a translation add-on in Settings → Add-ons to translate new lines.")
                         : tr("The translation add-on could not translate that. Check it in "
                              "Settings → Add-ons, or try again."));
}

void TranslationService::dispatchViaAddon(JobPtr job, const QString &addonId)
{
    const Plugins::Plugin *found = Plugins::instance()->pluginOfType(QStringLiteral("translate"), addonId);
    if (!found) {
        dispatch(job); // removed mid-job: next provider, or plain error
        return;
    }
    // One line, or an older add-on with no batch support: the original
    // one-line-at-a-time contract, unchanged.
    if (job->texts.size() <= 1 || !found->batchTranslate) {
        dispatchViaAddonSequential(job, addonId);
        return;
    }
    const Plugins::Plugin plugin = *found;
    const QStringList texts = job->texts;
    const QString from = job->from;
    const QString to = job->to;
    // The active line is first in the batch, and one provider call for
    // ten lines answers about as fast as one call for the active line
    // alone, so batching does not delay what is on screen. A clicked
    // word queued during this one call runs next, ahead of lookahead.
    Plugins::instance()->translateMany(
        plugin, texts, from, to, [this, job, addonId](const QStringList &translated, const QString &error) {
            if (!error.isEmpty() || translated.size() != job->texts.size()) {
                // Mismatch, provider failure or an add-on that claimed
                // batch support but cannot do it: same lines, one by
                // one, exactly as before batching existed.
                dispatchViaAddonSequential(job, addonId);
                return;
            }
            job->results = translated;
            job->next = job->texts.size();
            for (qsizetype i = 0; i < translated.size(); ++i)
                finishTranslation(cacheKey(QStringLiteral("addon:") + addonId, job->from, job->to, job->texts[i]),
                                  translated[i]);
            completeJob(job, QString());
        });
}

void TranslationService::dispatchViaAddonSequential(JobPtr job, const QString &addonId)
{
    if (!job->context || job->next >= job->texts.size()) {
        completeJob(job, QString());
        return;
    }
    if (yieldToPriority(job))
        return;
    const Plugins::Plugin *found = Plugins::instance()->pluginOfType(QStringLiteral("translate"), addonId);
    if (!found) {
        dispatch(job);
        return;
    }
    const Plugins::Plugin plugin = *found;
    const qsizetype at = job->next;
    Plugins::instance()->translate(
        plugin, job->texts[at], job->from, job->to,
        [this, job, at, addonId](const QString &translated, const QString &error) {
            if (!error.isEmpty() || translated.isEmpty()) {
                // Try the next enabled provider for the remaining
                // lines; lines already done stay cached and shown.
                dispatch(job);
                return;
            }
            job->results[at] = translated;
            finishTranslation(cacheKey(QStringLiteral("addon:") + addonId, job->from, job->to, job->texts[at]),
                              translated);
            job->next = at + 1;
            // Show this line now; do not wait for the rest (#175).
            reportProgress(job);
            dispatchViaAddonSequential(job, addonId);
        });
}

// The indexable part of a cache key: everything from the first '|'
// ("|from|to|text"). Providers never contain '|', and the text may.
static QString cacheSuffix(const QString &key)
{
    const qsizetype at = key.indexOf(u'|');
    return at < 0 ? QString() : key.mid(at);
}

void TranslationService::indexCacheEntry(const QString &key)
{
    const QString suffix = cacheSuffix(key);
    if (!suffix.isEmpty() && !m_cacheBySuffix[suffix].contains(key))
        m_cacheBySuffix[suffix] << key;
}

void TranslationService::unindexCacheEntry(const QString &key)
{
    const QString suffix = cacheSuffix(key);
    auto it = m_cacheBySuffix.find(suffix);
    if (it == m_cacheBySuffix.end())
        return;
    it->removeAll(key);
    if (it->isEmpty())
        m_cacheBySuffix.erase(it);
}

void TranslationService::finishTranslation(const QString &key, const QString &result)
{
    if (!m_cache.contains(key)) {
        m_cacheOrder << key;
        indexCacheEntry(key);
    }
    m_cache.insert(key, result);
    while (m_cacheOrder.size() > kMaxCache) {
        const QString evicted = m_cacheOrder.takeFirst();
        m_cache.remove(evicted);
        unindexCacheEntry(evicted);
    }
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
        if (!m_cache.contains(key)) {
            m_cacheOrder << key;
            indexCacheEntry(key);
        }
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

void TranslationService::lookup(const QString &input, const QString &lang, const QString &nativeLang, QObject *context,
                                LookupCallback callback)
{
    const QString word = input.trimmed().toLower();
    if (word.isEmpty()) {
        callback({});
        return;
    }
    // Offline pack first (separate download, data only). Online lookup
    // is a dictionary add-on (#142): no provider code or endpoint stays
    // in core, and no add-on means no online lookup (offline packs and
    // cached/saved data keep working).
    const bool offlineOnly = AppSettings::instance()->offlineDictionary();
    const auto offline = DictionaryPacks::instance()->lookup(word, lang, nativeLang);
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
    if (offlineOnly) {
        DictResult result;
        result.offline = true;
        callback(result);
        return;
    }
    // Language routing (#227): providers naming the study/native
    // languages beat claim-all ones; preferred first; failure tries
    // the next. nativeLang rides along so meanings can come back in
    // the user's language.
    const QString pair = QStringLiteral("dictionary:") + lang.trimmed().toLower() + u'>' +
                         nativeLang.trimmed().toLower();
    QList<Plugins::Plugin> addons = Plugins::instance()->providersFor(pair);
    if (addons.isEmpty())
        // Old manifests may name only the study language; they still
        // answer, after any provider naming the pair.
        addons = Plugins::instance()->providersFor(QStringLiteral("dictionary"));
    if (addons.isEmpty()) {
        callback({});
        return;
    }
    QPointer<QObject> guard(context);
    auto tryNext = std::make_shared<std::function<void(int)>>();
    *tryNext = [this, guard, callback, addons, word, lang, nativeLang, tryNext](int index) {
        if (index >= addons.size()) {
            if (guard)
                callback({});
            return;
        }
        const Plugins::Plugin plugin = addons.at(index);
        const QJsonObject request{{QStringLiteral("action"), QStringLiteral("lookup")},
                                  {QStringLiteral("word"), word},
                                  {QStringLiteral("lang"), lang},
                                  {QStringLiteral("nativeLang"), nativeLang}};
        Plugins::instance()->runTyped(
            plugin, request, Plugins::kDictionaryTimeoutMs,
            [guard, callback, plugin, index, tryNext](const QJsonObject &json, const QString &error) {
                if (!guard)
                    return;
                DictResult result;
                if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool()) {
                    (*tryNext)(index + 1);
                    return;
                }
                result.phonetic = json.value(QStringLiteral("phonetic")).toString().left(200);
                result.source = json.value(QStringLiteral("source")).toString().left(120);
                if (result.source.isEmpty())
                    result.source = plugin.name;
                for (const QJsonValue &item : json.value(QStringLiteral("entries")).toArray()) {
                    if (result.entries.size() >= 3)
                        break;
                    const QJsonObject entry = item.toObject();
                    DictEntry e;
                    e.partOfSpeech = entry.value(QStringLiteral("pos")).toString().left(80);
                    const QJsonArray defs = entry.value(QStringLiteral("definitions")).toArray();
                    const QJsonArray examples = entry.value(QStringLiteral("examples")).toArray();
                    for (int i = 0; i < defs.size() && e.definitions.size() < 2; ++i) {
                        const QString def = defs[i].toString().trimmed().left(2000);
                        if (def.isEmpty())
                            continue;
                        e.definitions << def;
                        e.examples << (i < examples.size() ? examples[i].toString() : QString()).trimmed().left(1000);
                    }
                    if (!e.definitions.isEmpty())
                        result.entries << e;
                }
                if (result.entries.isEmpty()) {
                    (*tryNext)(index + 1);
                    return;
                }
                callback(result);
            });
    };
    (*tryNext)(0);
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
    m_translationError.clear();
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
            word, studyLang, nativeLang, this,
            [this, serial](const QString &result, const QString &error) {
                if (serial != m_serial)
                    return;
                m_translation = result;
                m_translationError =
                    result.isEmpty() ? (error.isEmpty() ? tr("(No translation available)") : error) : QString();
                m_translating = false;
                emit changed();
            },
            true); // clicked word jumps ahead of lookahead lines (#175)
    }
    m_service->lookup(word, studyLang, nativeLang, this, [this, serial](const TranslationService::DictResult &r) {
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

    // Who speaks is the user's choice in Settings → Dictionary →
    // Pronunciation (#161). Computer voice means Qt text-to-speech
    // only: the voice add-on is never called, even when installed.
    // Voice means the voice add-on speaks; if it was removed or
    // switched off, the computer voice speaks instead and the choice
    // is kept for when it returns.
    Plugins *plugins = Plugins::instance();
    if (AppSettings::instance()->speechProvider() != QStringLiteral("system")) {
        const Plugins::Plugin *voice = plugins->voicePluginFor(lang);
        if (!voice)
            voice = plugins->voicePlugin();
        if (voice) {
            // The add-on runs as a separate program and answers in its
            // own time, so the word and serial are captured: a late
            // failure for an old word must not report an error for the
            // word now on screen. A failure here is reported, not
            // silently covered by the computer voice: the usual cause
            // is that this language voice is not downloaded yet, and
            // speaking must never download it on its own.
            const Plugins::Plugin plugin = *voice;
            plugins->speak(plugin, word, lang, [this, serial](bool spoken, const QString &message) {
                if (serial != m_speechSerial || spoken)
                    return;
                if (message.startsWith(QStringLiteral("voice-not-downloaded")) ||
                    message.contains(QStringLiteral("download"), Qt::CaseInsensitive))
                    setSpeechError(tr("This downloaded voice is not downloaded yet. Download it in "
                                      "Settings → Installed plugins, then try again."));
                else
                    setSpeechError(tr("The downloaded voice could not speak this word. Check the "
                                      "downloaded voices in Settings → Installed plugins."));
            });
            return;
        }
        // Downloaded voice chosen but no voice add-on installed and switched on:
        // fall through to the computer voice.
    }
    if (!speakWithTts(word, lang))
        setSpeechError(tr("Could not speak this word. No voice is available for this language "
                          "on this computer."));
}

bool WordLookup::speakWithTts(const QString &word, const QString &lang)
{
    QTextToSpeech *tts = systemTts();
    // An engine that failed to load (state Error) would accept say()
    // and stay silent; report no voice instead.
    if (!tts || tts->state() == QTextToSpeech::Error)
        return false;
    const QLocale locale(lang.trimmed().replace(u'_', u'-'));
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
