#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QtQml/qqmlregistration.h>
#include <QUrl>
#include <QVariantList>

#include <functional>
#include <memory>

// Sentence translation and dictionary lookups, with an on-disk cache so a
// repeated line never costs a second request. Translation itself is
// add-on only (plugin type "translate", issues #98/#131): provider code
// lives in the add-on, so a provider change ships as an add-on update,
// never a LangPlayer release. With no enabled add-on for the language
// pair, new lines get one plain install message; cached translations
// and dictionary lookups keep working.
class TranslationService : public QObject
{
    Q_OBJECT

public:
    struct DictEntry {
        QString partOfSpeech;
        QStringList definitions;
        QStringList examples; // Example sentences, parallel to definitions (empty when none).
    };
    struct DictResult {
        QString phonetic;
        // Where the entries came from: an offline pack name, or an online dictionary add-on.
        // Empty when nothing was found. Saved with the word.
        QString source;
        bool offline = false;
        QVector<DictEntry> entries;
    };
    using TranslateCallback = std::function<void(const QString &translation, const QString &error)>;
    // Parallel results for each input text (empty string on failure for that slot).
    using TranslateManyCallback = std::function<void(const QStringList &translations, const QString &error)>;
    using LookupCallback = std::function<void(const DictResult &result)>;

    explicit TranslationService(QObject *parent = nullptr);
    ~TranslationService() override;

    // The callback runs on this object's thread, unless context is destroyed first.
    // priority=true is for a word the user just clicked (#175): it jumps
    // ahead of queued lookahead lines, and a sequential lookahead batch
    // pauses between lines to let it through, then resumes.
    void translate(const QString &text, const QString &from, const QString &to, QObject *context,
                   TranslateCallback callback, bool priority = false);
    // Translates several lines through the add-on (lookahead batches of
    // up to 10): one batch run when the add-on declares batch support,
    // otherwise one line at a time. Results stay parallel to the input.
    // progress (optional) runs as each line arrives with the results so
    // far (empty slot = not yet), so the transcript/active line update
    // per line instead of waiting for the whole batch (#175). The final
    // callback still runs once with the complete results and any error.
    void translateMany(const QStringList &texts, const QString &from, const QString &to, QObject *context,
                       TranslateManyCallback callback, TranslateManyCallback progress = {}, bool priority = false);
    void lookup(const QString &word, const QString &lang, const QString &nativeLang, QObject *context,
                LookupCallback callback);
    // A translation already made and cached, or empty. Never asks a service:
    // this is what offline dictionary mode may show and save.
    QString cachedTranslation(const QString &text, const QString &from, const QString &to) const;

private:
    // One queued translation job. Shared so a sequential batch can pause
    // between lines for a priority word and resume with its partial
    // results and callbacks intact.
    struct Job {
        QStringList texts;
        QStringList results; // parallel to texts, filled as lines arrive
        QString from;
        QString to;
        QStringList triedAddonIds; // fallback chain (#227)
        QPointer<QObject> context;
        TranslateManyCallback callback;
        TranslateManyCallback progress;
        bool priority = false;
        qsizetype next = 0; // next line a sequential add-on still owes
    };
    using JobPtr = std::shared_ptr<Job>;

    void finishTranslation(const QString &key, const QString &result);
    void loadCache();
    void saveCache();
    // Index maintenance for m_cacheBySuffix (#180).
    void indexCacheEntry(const QString &key);
    void unindexCacheEntry(const QString &key);

    QString cacheKey(const QString &provider, const QString &from, const QString &to, const QString &text) const;
    void enqueue(JobPtr job);
    void pump();
    void dispatch(JobPtr job);
    // One job through the installed translate add-on. A batch-capable
    // add-on gets all lines in one run (#167); an older add-on, or a
    // batch answer that fails validation, falls back to one line at a
    // time. Any final failure completes the job with one plain
    // message; there is no built-in provider to fall back to.
    void dispatchViaAddon(JobPtr job, const QString &addonId);
    void dispatchViaAddonSequential(JobPtr job, const QString &addonId);
    void completeJob(JobPtr job, const QString &error);
    void reportProgress(const JobPtr &job);
    // True when a priority word is waiting and this lookahead job should
    // pause (it is re-queued ahead of other lookahead, behind priority).
    bool yieldToPriority(const JobPtr &job);

    QHash<QString, QString> m_cache;
    QStringList m_cacheOrder; // insertion order, for eviction
    // "|from|to|text" -> cache keys with that suffix, oldest first.
    // cachedTranslation() is provider-agnostic (a line translated by
    // any add-on, even a removed one, still counts), which used to
    // mean scanning all 4,000 entries per lookup (#180).
    QHash<QString, QStringList> m_cacheBySuffix;
    QTimer m_saveTimer;
    QList<JobPtr> m_queue;
    JobPtr m_active;
};

// What the dictionary popup shows: a word, its translation and its definitions.
class WordLookup : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by Session")
    Q_PROPERTY(QString word READ word NOTIFY changed)
    Q_PROPERTY(QString phonetic READ phonetic NOTIFY changed)
    Q_PROPERTY(QString translation READ translation NOTIFY changed)
    // Plain message when translation failed; never saved as a translation (#169).
    Q_PROPERTY(QString translationError READ translationError NOTIFY changed)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(bool translating READ translating NOTIFY changed)
    // True when the shown translation was already cached, so the popup
    // may keep showing it after the translation add-on is removed.
    Q_PROPERTY(bool translationCached READ translationCached NOTIFY changed)
    Q_PROPERTY(bool lookingUp READ lookingUp NOTIFY changed)
    Q_PROPERTY(QString definitionText READ definitionText NOTIFY changed)
    // Active dictionary source for the word on screen (offline pack name or online).
    Q_PROPERTY(QString source READ source NOTIFY changed)
    Q_PROPERTY(bool offline READ offline NOTIFY changed)
    // Why the last word could not be spoken (empty when it spoke). Plain
    // words only, and only set when every voice failed.
    Q_PROPERTY(QString speechError READ speechError NOTIFY speechErrorChanged)
    // Built-in system voices for Settings: [{name, locale}, ...], sorted.
    Q_PROPERTY(QVariantList systemVoices READ systemVoices NOTIFY systemVoicesChanged)

public:
    WordLookup(TranslationService *service, QObject *parent = nullptr);

    QString word() const { return m_word; }
    QString phonetic() const { return m_phonetic; }
    QString translation() const { return m_translation; }
    QString translationError() const { return m_translationError; }
    QVariantList entries() const { return m_entries; }
    QString definitionText() const;
    QString source() const { return m_source; }
    bool offline() const { return m_offline; }
    bool translating() const { return m_translating; }
    bool translationCached() const { return m_translationCached; }
    bool lookingUp() const { return m_lookingUp; }
    QString speechError() const { return m_speechError; }
    QVariantList systemVoices();

    Q_INVOKABLE void lookup(const QString &word, const QString &studyLang, const QString &nativeLang);
    // Speaks the current word: an installed voice add-on for the language
    // first, then the built-in system voice. A failure of both is reported
    // through speechError.
    Q_INVOKABLE void speak();
    // Speaks another word (learning screens), same voices as speak().
    Q_INVOKABLE void speakWord(const QString &word, const QString &studyLang);
    // Alias for speak(); kept for existing QML call sites.
    Q_INVOKABLE void playAudio() { speak(); }

signals:
    void changed();
    void speechErrorChanged();
    void systemVoicesChanged();
    // Fired once after a lookup finishes (auto-play speaks the word then).
    void pronunciationReady();

private:
    void setSpeechError(const QString &text);
    bool speakWithTts(const QString &word, const QString &lang);

    TranslationService *m_service;
    QString m_word;
    QString m_lang;
    QString m_phonetic;
    QString m_speechError;
    QString m_translation;
    QString m_translationError;
    QString m_source;
    bool m_offline = false;
    QVariantList m_entries;
    bool m_translating = false;
    bool m_translationCached = false;
    bool m_lookingUp = false;
    int m_serial = 0;
    int m_speechSerial = 0;
    bool m_voicesWatched = false;
};
