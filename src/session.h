#pragma once

#include "asr.h"
#include "contextai.h"
#include "cuemodel.h"
#include "mpvitem.h"
#include "plugins.h"
#include "subtitles.h"
#include "subtitlesearch.h"
#include "translation.h"

#include <QByteArray>
#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <QThread>
#include <QtQml/qqmlregistration.h>
#include <QUrl>
#include <QVariantList>

#include <atomic>
#include <memory>
#include <optional>

class MkvTap;
class QNetworkAccessManager;
class QNetworkReply;

// One playback session: what is open, which subtitles are shown, the active cue, translation,
// and the study tools (previous / repeat / next subtitle, auto repeat, subtitle delay).
//
// Subtitle text comes from one of three places:
//  - "tap": embedded Matroska text tracks, demuxed from the same bytes mpv plays (plus a background
//    scan of the Cues index, so the whole transcript is there early);
//  - "live": any other text track mpv can decode, collected cue by cue as it plays;
//  - "file": an external .srt / .vtt / .ass file.
// Bitmap subtitles (PGS, VobSub) can't be read as text, so mpv draws them itself.
class Session : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(MpvItem *player READ player WRITE setPlayer NOTIFY playerChanged)
    Q_PROPERTY(CueModel *cues READ cues CONSTANT)
    Q_PROPERTY(WordLookup *lookup READ lookup CONSTANT)
    Q_PROPERTY(ContextAi *contextAi READ contextAi CONSTANT)
    Q_PROPERTY(bool dictionaryOpen READ dictionaryOpen NOTIFY dictionaryOpenChanged)
    Q_PROPERTY(bool wordSaved READ wordSaved NOTIFY wordSavedChanged)
    Q_PROPERTY(QStringList contextLines READ contextLines NOTIFY contextLinesChanged)
    Q_PROPERTY(SubtitleSearchClient *subtitleSearch READ subtitleSearch CONSTANT)
    Q_PROPERTY(AsrEngine *asr READ asr CONSTANT)
    Q_PROPERTY(bool hasMedia READ hasMedia NOTIFY mediaChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY mediaChanged)
    Q_PROPERTY(QString mediaName READ mediaName NOTIFY mediaChanged)
    Q_PROPERTY(QString location READ location NOTIFY mediaChanged)
    Q_PROPERTY(bool podcast READ podcast NOTIFY mediaChanged)
    Q_PROPERTY(QString podcastSource READ podcastSource NOTIFY mediaChanged)
    Q_PROPERTY(bool streamEngine READ streamEngine NOTIFY mediaChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY errorTextChanged)
    Q_PROPERTY(int activeIndex READ activeIndex NOTIFY activeCueChanged)
    // Row highlighted in the transcript: the study cue, or the translation
    // cue when the transcript is showing the translation track itself.
    Q_PROPERTY(int transcriptActiveIndex READ transcriptActiveIndex NOTIFY activeCueChanged)
    Q_PROPERTY(QString activeText READ activeText NOTIFY activeCueChanged)
    Q_PROPERTY(QString activeTranslation READ activeTranslation NOTIFY activeTranslationChanged)
    Q_PROPERTY(bool translateEnabled READ translateEnabled WRITE setTranslateEnabled NOTIFY translateEnabledChanged)
    Q_PROPERTY(bool autoRepeat READ autoRepeat WRITE setAutoRepeat NOTIFY autoRepeatChanged)
    Q_PROPERTY(int syncOffsetMs READ syncOffsetMs WRITE setSyncOffsetMs NOTIFY syncOffsetMsChanged)
    Q_PROPERTY(QVariantList subtitleOptions READ subtitleOptions NOTIFY tracksChanged)
    Q_PROPERTY(QVariantList audioOptions READ audioOptions NOTIFY tracksChanged)
    Q_PROPERTY(QVariantList qualityOptions READ qualityOptions NOTIFY qualityChanged)
    Q_PROPERTY(int qualityHeight READ qualityHeight NOTIFY qualityChanged)
    Q_PROPERTY(QString subtitleKey READ subtitleKey NOTIFY tracksChanged)
    Q_PROPERTY(QString subtitleLabel READ subtitleLabel NOTIFY tracksChanged)
    Q_PROPERTY(QString subtitleSource READ subtitleSource NOTIFY tracksChanged)
    Q_PROPERTY(QString subtitleStatus READ subtitleStatus NOTIFY subtitleStatusChanged)
    // "auto" (automatic translation of the study cue) or the subtitle key the
    // user chose with "Use as translation" ("mpv:<id>", "file:<index>", or
    // "plugin:<index>" while that language is still downloading).
    Q_PROPERTY(QString translationKey READ translationKey NOTIFY tracksChanged)
    Q_PROPERTY(QString translationLabel READ translationLabel NOTIFY tracksChanged)
    // Label of the plugin subtitle/translation track still downloading,
    // empty when none is. Downloading can take tens of seconds, so the
    // player shows this until the track loads or fails instead of a
    // notice that disappears after a moment (issue #123).
    Q_PROPERTY(QString subtitleLoadingLabel READ subtitleLoadingLabel NOTIFY tracksChanged)
    // Full loading notice for the player pill and footer:
    // "Loading subtitles: <track>…" until it loads or fails.
    Q_PROPERTY(QString subtitleLoadingText READ subtitleLoadingText NOTIFY tracksChanged)

public:
    explicit Session(QObject *parent = nullptr);
    ~Session() override;

    MpvItem *player() const { return m_player; }
    void setPlayer(MpvItem *player);
    CueModel *cues() { return &m_cueModel; }
    WordLookup *lookup() { return &m_lookup; }
    ContextAi *contextAi() { return &m_context; }
    bool dictionaryOpen() const { return m_dictionaryOpen; }
    bool wordSaved() const { return m_wordSaved; }
    QStringList contextLines() const { return m_contextLines; }
    SubtitleSearchClient *subtitleSearch() { return &m_subtitleSearch; }
    AsrEngine *asr() { return &m_asr; }
    bool hasMedia() const { return m_hasMedia; }
    bool loaded() const { return m_loaded; }
    QString mediaName() const { return m_mediaName; }
    QString location() const { return m_location; }
    bool podcast() const { return m_podcast; }
    QString podcastSource() const { return m_podcastSource; }
    bool streamEngine() const { return bool(m_tap); }
    QString errorText() const { return m_errorText; }
    int activeIndex() const { return m_activeIndex; }
    int transcriptActiveIndex() const { return m_transcriptActiveIndex; }
    QString activeText() const;
    QString activeTranslation() const { return m_activeTranslation; }
    bool translateEnabled() const { return m_translateEnabled; }
    void setTranslateEnabled(bool on);
    bool autoRepeat() const { return m_autoRepeat; }
    void setAutoRepeat(bool on);
    int syncOffsetMs() const { return m_syncOffsetMs; }
    void setSyncOffsetMs(int ms);
    QVariantList subtitleOptions() const;
    QVariantList audioOptions() const;
    QVariantList qualityOptions() const;
    int qualityHeight() const { return m_qualityHeight; }
    QString subtitleKey() const { return m_subKey; }
    QString subtitleLabel() const;
    QString subtitleSource() const { return m_subSource; }
    QString subtitleStatus() const;
    QString translationKey() const { return m_translationKey; }
    QString translationLabel() const;
    QString subtitleLoadingLabel() const;
    QString subtitleLoadingText() const;

    // A path, a file:// URL or an http(s) URL.
    Q_INVOKABLE void open(const QString &input);
    Q_INVOKABLE void openUrl(const QUrl &url);
    // Play a validated add-on stream directly (podcast episode, #149):
    // title/source label ride along, subtitle URL is queued as external.
    Q_INVOKABLE void openStream(const QString &url, const QString &title, const QString &subtitleUrl,
                                const QString &sourceName);
    Q_INVOKABLE void close();
    Q_INVOKABLE bool loadSubtitleFile(const QUrl &url);
    // Load a subtitle file and use it as the translation subtitle.
    Q_INVOKABLE bool loadTranslationFile(const QUrl &url);
    // Load already-fetched subtitle text (e.g. from a subtitle-search add-on).
    Q_INVOKABLE bool loadSubtitleData(const QString &name, const QString &text);
    // "off", "mpv:<track id>" or "file:<index>".
    Q_INVOKABLE void selectSubtitle(const QString &key);
    // "auto" for automatic translation, otherwise a subtitleOptions key to
    // use as the translation subtitle. Remembered per video.
    Q_INVOKABLE void selectTranslation(const QString &key);
    Q_INVOKABLE void cycleSubtitle();
    Q_INVOKABLE void selectAudio(int trackId);
    Q_INVOKABLE void cycleAudio();
    Q_INVOKABLE void setQuality(int height);
    Q_INVOKABLE void stepSubtitle(int delta);
    Q_INVOKABLE void repeatSubtitle();
    Q_INVOKABLE void seekToCue(int index);
    Q_INVOKABLE void adjustSync(int deltaMs);
    Q_INVOKABLE void retranslate();
    // Cues overlapping [fromMs, toMs] in media time: [{ index, startMs, endMs }].
    Q_INVOKABLE QVariantList cuesBetween(double fromMs, double toMs) const;
    Q_INVOKABLE int cueIndexAt(double mediaMs) const;
    Q_INVOKABLE QString wordHtml(const QString &text, int hoveredIndex, const QColor &color) const;
    Q_INVOKABLE QString wordAt(const QString &text, int index) const;
    // cueIndex < 0 uses the active subtitle. The clicked cue is line 3 of the context window.
    Q_INVOKABLE void lookupWord(const QString &word, int cueIndex = -1);
    Q_INVOKABLE void closeDictionary();
    Q_INVOKABLE void saveCurrentWord();
    Q_INVOKABLE QString formatTime(double seconds) const;
    // Progressive local ASR from the current playhead (or 0 near the start).
    // audioTrackId is mpv's aid; 0 means the currently selected / default track.
    Q_INVOKABLE void generateSubtitlesLocal(int audioTrackId = 0);

    // For tests: drive the clock and the subtitle source without mpv.
    void setCuesForTesting(const CueList &cues, const QString &location = QString());
    void setPluginSubtitlesForTesting(const Plugins::Plugin &plugin, const QJsonArray &subtitles,
                                      const QString &location);
    void updateTime(double seconds);

signals:
    void playerChanged();
    void mediaChanged();
    void errorTextChanged();
    void activeCueChanged();
    void activeTranslationChanged();
    void translateEnabledChanged();
    void autoRepeatChanged();
    void syncOffsetMsChanged();
    void tracksChanged();
    void qualityChanged();
    void subtitleStatusChanged();
    void dictionaryOpenChanged();
    void wordSavedChanged();
    void contextLinesChanged();
    // A short message for the on-screen display. Failures pass a
    // longer duration so they are not missed while looking elsewhere.
    void osd(const QString &message, int durationMs = 1600);
    // Media time to seek to, for tests and anything without a player.
    void seekRequested(double seconds);

private:
    struct Track {
        int id = 0;
        int srcId = 0;
        QString type;
        QString title;
        QString lang;
        QString codec;
        bool isDefault = false;
        bool forced = false;
        bool external = false;
        bool isText = true;
    };
    struct ExternalSub {
        QString name;
        CueList cues;
        int pluginIndex = -1; // index into m_pluginSubs, -1 = user file/ASR
    };
    // Every audio/subtitle choice a source plugin returned. Audio streams
    // are separate URLs, so choosing one reloads at the same position;
    // subtitles download lazily when chosen.
    struct PluginAudio {
        QString url;
        QString label;
        QString language;
        bool original = false;
    };
    struct PluginSub {
        QString url;
        QString label;
        QString language;
        bool autoGenerated = false;
        // The plugin must download this track itself; a plain app
        // fetch of its URL can return an empty body.
        bool impersonate = false;
        // Auto-translated track kept because the site serves it
        // directly through its caption playlist. Tlang-only
        // translated entries with no such playlist are hidden at
        // resolve time instead of offered as dead menu choices
        // (issue #123).
        bool translated = false;
        QString sourceLanguage;
    };

    void onTracks();
    void onPlayerSubText();
    void onTapCues(const QList<int> &tracks);
    void onLoadFailed(const QString &message);
    // Use the real media title (online videos) as display/history name once known.
    void applyMediaTitle(const QString &title, bool fromPlugin = false);
    // Source plugin resolution: link -> streams/subtitles/title/qualities.
    void resolveWithPlugin(int qualityHeight, double position, bool paused);
    // Stream URLs from a plugin can expire or be refused (403) mid-playback.
    // Re-ask the plugin for fresh URLs and resume where playback dropped.
    // Returns false when no retry is left (or one is already pending).
    bool schedulePluginRetry();
    void onPluginResolved(const QJsonObject &json, const QString &error, int generation, double position, bool paused);
    void queuePluginSubtitles(const QJsonArray &subtitles);
    void fetchPluginSubtitle(int index, bool forTranslation = false);
    // "Use as translation": a second subtitle track/language shown as the
    // translation, following its own cue timing. The choice is stored per
    // video (source link/path) as a descriptor that can be matched again
    // when the same video is reopened, even if track numbers change.
    QString translationDescriptorForKey(const QString &key) const;
    QString translationKeyForDescriptor(const QString &descriptor) const;
    void applyTranslationKey(const QString &key, bool announce);
    void tryRestoreTranslation();
    void refreshTranslationCues();
    // Put the chosen translation track under each transcript line (by time
    // overlap), or restore the automatic translations when back on auto.
    void syncTranscriptTranslations();
    void updateTranscriptActive();
    void updateTranslationText();
    bool addSubtitleData(const QString &name, const QString &text, bool forTranslation);
    void autoPickSubtitle();
    void applySubtitle(const QString &key, bool announce);
    void refreshCues();
    void updateActive(int index);
    void translateActive();
    // Lookahead batch of up to 10 cues in one add-on run when the
    // add-on supports batch translation (#167); next batch only after
    // the playhead advances 8 cues.
    void requestNextTranslationBatch();
    void startScan(const QString &location, bool isUrl);
    void stopScan();
    void seekMedia(double seconds, bool play);
    // preserveRepeatCount is for Auto replaying the same cue; a manual jump starts its count again.
    void seekToCue(int index, bool preserveRepeatCount);
    void setError(const QString &text);
    void setScanStatus(const QString &text);
    QString trackLabel(const Track &t, int ordinal) const;
    const Track *findTrack(int id) const;
    double nowMs() const;

    QPointer<MpvItem> m_player;
    CueModel m_cueModel;
    TranslationService m_translation;
    WordLookup m_lookup;
    ContextAi m_context;
    SubtitleSearchClient m_subtitleSearch;
    AsrEngine m_asr;
    int m_asrExternalIndex = -1;

    bool m_hasMedia = false;
    bool m_loaded = false;
    QString m_mediaName;
    QString m_location;
    bool m_locationIsUrl = false;
    bool m_podcast = false;
    QString m_podcastSource;
    QString m_streamUri;
    QString m_errorText;
    std::shared_ptr<MkvTap> m_tap;
    QThread *m_scanThread = nullptr;
    std::shared_ptr<std::atomic_bool> m_scanCancel;
    QString m_scanStatus;

    QVector<Track> m_subTracks;
    QVector<Track> m_audioTracks;
    QVector<ExternalSub> m_external;
    QHash<int, CueList> m_liveCues;
    QString m_subKey = QStringLiteral("off");
    QString m_subSource;
    bool m_userPicked = false;
    QList<int> m_qualityHeights;
    int m_qualityHeight = 0; // 0 = Auto
    std::optional<Plugins::Plugin> m_plugin;
    QStringList m_pluginCandidates; // source providers for this host, preferred first (#230)
    int m_pluginGeneration = 0;
    // Separate audio stream from a source plugin (e.g. YouTube): ASR must
    // decode this, not the page link in m_location.
    QString m_pluginAudioUrl;
    QStringList m_pluginHeaders;
    QString m_pluginVideoUrl;
    QVector<PluginAudio> m_pluginAudios;
    int m_pluginAudioIndex = -1;
    QVector<PluginSub> m_pluginSubs;
    int m_pendingPluginSub = -1;
    // Tracks with a download in flight, wanted or not: picking another
    // track clears the pending (wanted) flag, but re-picking this one
    // must reuse the download instead of starting a second one.
    QSet<int> m_pluginSubsDownloading;
    QString m_translationKey = QStringLiteral("auto");
    QString m_translationDescriptor;  // descriptor of the chosen track, empty = automatic
    QString m_savedTranslationChoice; // remembered choice for this video, not yet matched
    bool m_translationRestoreDone = true;
    int m_pendingTranslationPlugin = -1;
    CueList m_translationCues;
    // Where the current plugin stream was asked to start, so a retry after a
    // failed load resumes there instead of at 0. Retry count resets once
    // playback has moved well past the last drop.
    double m_pluginPosition = 0;
    bool m_pluginPaused = false;
    int m_pluginRetries = 0;
    bool m_pluginRetryPending = false;
    double m_pluginLastRetryPosition = -1e9;

    CueList m_cues;
    int m_activeIndex = -1;
    int m_transcriptActiveIndex = -1;
    qint64 m_activeId = -1;
    // Auto repeat: which cue is being replayed and how many times it has played, counting the
    // play in progress. The limit itself lives in Settings (0 = keep repeating).
    qint64 m_repeatCueId = -1;
    int m_repeatPlays = 0;
    double m_timeSeconds = 0;
    // While a cue seek is in flight, positions from before it are ignored.
    double m_seekTarget = -1;
    QElapsedTimer m_seekClock;
    QString m_activeTranslation;
    QHash<qint64, QString> m_translations;
    QSet<qint64> m_translatingIds;
    // Active cue index when the last translation batch was enqueued (-1 = none yet).
    int m_translationPrefetchAt = -1;
    bool m_translateEnabled = false;
    bool m_autoRepeat = false;
    int m_syncOffsetMs = 0;
    bool m_dictionaryOpen = false;
    bool m_wordSaved = false;
    qint64 m_savedId = -1;
    QStringList m_contextLines;
    int m_contextCue = -1;

    void rememberSavedDetails();

    QNetworkAccessManager *m_nam = nullptr;
    QNetworkReply *m_autoCaptionReply = nullptr;
    bool m_autoCaptionsChecked = false;
    int m_autoCaptionGeneration = 0;
};
