#pragma once

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QtQml/qqmlregistration.h>
#include <QUrl>
#include <QVariantList>

#include <functional>

// Sentence translation (free providers or your own API key) and dictionary lookups, with an
// on-disk cache so a repeated line never costs a second request.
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
        QString audioUrl; // Pronunciation from the free dictionary API, when it provides one.
        QVector<DictEntry> entries;
    };
    using TranslateCallback = std::function<void(const QString &translation, const QString &error)>;
    // Parallel results for each input text (empty string on failure for that slot).
    using TranslateManyCallback = std::function<void(const QStringList &translations, const QString &error)>;
    using LookupCallback = std::function<void(const DictResult &result)>;

    explicit TranslationService(QObject *parent = nullptr);
    ~TranslationService() override;

    // The callback runs on this object's thread, unless context is destroyed first.
    void translate(const QString &text, const QString &from, const QString &to, QObject *context,
                   TranslateCallback callback);
    // Translates several lines in as few HTTP requests as the provider allows (lookahead batches).
    void translateMany(const QStringList &texts, const QString &from, const QString &to, QObject *context,
                       TranslateManyCallback callback);
    void lookup(const QString &word, const QString &lang, QObject *context, LookupCallback callback);

    // For tests: requests go here instead of the real services.
    void setBaseUrlOverride(const QString &url) { m_baseOverride = url; }
    QNetworkAccessManager *network() { return &m_nam; }

    static QString deeplLanguage(const QString &code, bool target);

    // Public so tests can check the MyMemory `de` parameter. An empty email omits `de`.
    static QUrl myMemoryRequestUrl(const QString &query, const QString &from, const QString &to, const QString &email);

private:
    struct Job {
        QStringList texts;
        QString from;
        QString to;
        QPointer<QObject> context;
        TranslateManyCallback callback;
        int attempt = 0;
    };

    QUrl endpoint(const QString &real) const;
    void finishTranslation(const QString &key, const QString &result);
    void loadCache();
    void saveCache();
    void wiktionary(const QString &word, const QString &lang, QObject *context, LookupCallback callback);

    QString cacheKey(const QString &provider, const QString &from, const QString &to, const QString &text) const;
    void enqueue(Job job);
    void pump();
    void dispatch(Job job);
    void completeJob(Job job, const QStringList &results, const QString &error);
    void scheduleRetry(Job job, int retryAfterMs);
    QStringList parseNumbered(const QString &body, int expected) const;
    int maxBatchSize(const QString &provider) const;

    QNetworkAccessManager m_nam;
    QHash<QString, QString> m_cache;
    QStringList m_cacheOrder;
    QTimer m_saveTimer;
    QTimer m_retryTimer;
    QString m_baseOverride;
    QList<Job> m_queue;
    bool m_busy = false;
    int m_backoffMs = 0;
};

// What the dictionary popup shows: a word, its translation and its definitions.
class WordLookup : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by Session")
    Q_PROPERTY(QString word READ word NOTIFY changed)
    Q_PROPERTY(QString phonetic READ phonetic NOTIFY changed)
    Q_PROPERTY(QString audioUrl READ audioUrl NOTIFY changed)
    Q_PROPERTY(QString translation READ translation NOTIFY changed)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(bool translating READ translating NOTIFY changed)
    Q_PROPERTY(bool lookingUp READ lookingUp NOTIFY changed)
    Q_PROPERTY(QString definitionText READ definitionText NOTIFY changed)
    // Why the chosen speech source could not speak the last word (empty when it spoke).
    Q_PROPERTY(QString speechError READ speechError NOTIFY speechErrorChanged)

public:
    WordLookup(TranslationService *service, QObject *parent = nullptr);

    QString word() const { return m_word; }
    QString phonetic() const { return m_phonetic; }
    QString audioUrl() const { return m_audioUrl; }
    QString translation() const { return m_translation; }
    QVariantList entries() const { return m_entries; }
    QString definitionText() const;
    bool translating() const { return m_translating; }
    bool lookingUp() const { return m_lookingUp; }
    QString speechError() const { return m_speechError; }

    Q_INVOKABLE void lookup(const QString &word, const QString &studyLang, const QString &nativeLang);
    Q_INVOKABLE QString wiktionaryUrl() const;
    // Speaks with exactly the source chosen in Settings → Dictionary. Never falls back to
    // another source; a failure is reported through speechError.
    Q_INVOKABLE void speak();
    // Speaks another word (learning screens) with the source chosen in Settings.
    // Sources that need the dictionary audio or IPA look the word up first.
    Q_INVOKABLE void speakWord(const QString &word, const QString &studyLang);
    // Alias for speak(); kept for existing QML call sites.
    Q_INVOKABLE void playAudio() { speak(); }

signals:
    void changed();
    void speechErrorChanged();
    // Fired once after a lookup finishes (auto-play uses speak cascade).
    void pronunciationReady();

private:
    void setSpeechError(const QString &text);
    bool speakWithTts();
    void speakWithEspeak();
    void speakWithGoogle();
    void speakWithAzure();
    void speakWithPolly();
    void speakWithCustomApi();
    // Plays audio bytes (mp3/ogg/wav) returned by a speech API.
    void playAudioData(const QByteArray &bytes, const QString &suffix);


    TranslationService *m_service;
    QString m_word;
    QString m_lang;
    QString m_phonetic;
    QString m_audioUrl;
    QString m_speechError;
    bool m_speakWhenLookedUp = false;
    QString m_translation;
    QVariantList m_entries;
    bool m_translating = false;
    bool m_lookingUp = false;
    int m_serial = 0;
};
