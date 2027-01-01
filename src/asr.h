#pragma once

#include "livestatus.h"
#include "subtitles.h"

#include <QFuture>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QtQml/qqmlregistration.h>
#include <QVariantList>

#include <atomic>
#include <memory>

class MpvItem;

namespace StreamDownload {
class Download;
}

// On-demand whisper.cpp models + progressive transcription. Models live under
// AppDataLocation/models/whisper/ and are never bundled in the installer.
class AsrEngine : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by Session")

    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool downloading READ downloading NOTIFY busyChanged)
    Q_PROPERTY(bool transcribing READ transcribing NOTIFY busyChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY errorTextChanged)
    // Model and language downloads only, for the status line in
    // Settings: statusText also follows the video being subtitled.
    Q_PROPERTY(QVariantMap downloadStatus READ downloadStatus NOTIFY downloadStatusChanged)
    Q_PROPERTY(QString currentModel READ currentModel NOTIFY currentModelChanged)
    Q_PROPERTY(QVariantList models READ models NOTIFY modelsChanged)
    Q_PROPERTY(bool pluginInstalled READ pluginInstalled NOTIFY pluginChanged)
    // Speech add-ons the user can pick (#226): [{id, name, engine}].
    Q_PROPERTY(QVariantList engines READ engines NOTIFY pluginChanged)
    Q_PROPERTY(QString currentEngine READ currentEngine NOTIFY currentEngineChanged)
    // Session add-on downloadable languages: [{code, name, sizeBytes,
    // downloaded, alsoIncludes}], downloaded first then A-Z.
    Q_PROPERTY(QVariantList languages READ languages NOTIFY languagesChanged)
    Q_PROPERTY(bool languageBusy READ languageBusy NOTIFY languagesChanged)
    Q_PROPERTY(QString selectedLanguage READ selectedLanguage NOTIFY languagesChanged)

public:
    explicit AsrEngine(QObject *parent = nullptr);
    ~AsrEngine() override;

    bool busy() const { return m_downloading || m_transcribing || m_languageBusy; }
    bool downloading() const { return m_downloading; }
    bool transcribing() const { return m_transcribing; }
    double progress() const { return m_progress; }
    QString statusText() const { return m_statusText; }
    QString errorText() const { return m_errorText; }
    QVariantMap downloadStatus() const { return m_downloadLive.toMap(); }
    QString currentModel() const;
    QVariantList models() const;
    bool pluginInstalled() const;
    Q_INVOKABLE void refreshPlugin();
    QVariantList engines() const;
    QString currentEngine() const;
    Q_INVOKABLE void setCurrentEngine(const QString &id);
    QVariantList languages() const { return m_languages; }
    bool languageBusy() const { return m_languageBusy; }
    Q_INVOKABLE void refreshLanguages();
    Q_INVOKABLE void downloadLanguage(const QString &code);
    Q_INVOKABLE void removeLanguage(const QString &code);
    QString selectedLanguage() const;
    Q_INVOKABLE void setSelectedLanguage(const QString &code);

    Q_INVOKABLE void setCurrentModel(const QString &id);
    Q_INVOKABLE void downloadModel(const QString &id);
    Q_INVOKABLE void deleteModel(const QString &id);
    Q_INVOKABLE void cancel();
    // Optional: used for streamed media so ASR only processes ranges already buffered.
    void setPlayer(MpvItem *player);

    // Progressive ASR from startSeconds through media end. audioTrackId is mpv aid (0 = auto).
    // streaming=true: wait for demuxer cache / playback and only transcribe what's available.
    Q_INVOKABLE void generate(const QString &mediaPath, double startSeconds, double durationSeconds,
                              const QString &language, int audioTrackId = 0, bool streaming = false,
                              const QStringList &httpHeaders = {});

signals:
    void busyChanged();
    void progressChanged();
    void statusTextChanged();
    void errorTextChanged();
    void downloadStatusChanged();
    void currentModelChanged();
    void modelsChanged();
    void pluginChanged();
    void currentEngineChanged();
    void languagesChanged();
    // Emitted for each finished chunk so Session can stream cues live.
    void cuesReady(const QVariantList &cues, bool replace);
    void finished();
    void failed(const QString &message);

private:
    struct ModelInfo {
        QString id;
        QString label;
        QString fileName;
        QString url;
        qint64 bytes = 0;
        QString sha256;
    };

    static const QList<ModelInfo> &legacyCatalog();
    // Effective catalogue: the selected speech add-on's declared
    // modelCatalogue, or the legacy Whisper list for old manifests.
    QList<ModelInfo> catalog() const;
    QString modelsDir() const;
    QString modelPath(const QString &id) const;
    bool findModel(const QString &id, ModelInfo *out) const;
    bool modelInstalled(const QString &id) const;

    void setStatus(const QString &text);
    void setError(const QString &text);
    void setProgress(double p);
    void setDownloadStatus(const QString &text, LiveStatus::Kind kind);
    QString languageName(const QString &code) const;
    void setDownloading(bool on);
    void setTranscribing(bool on);

    void startDownload(const ModelInfo &info);
    void startTranscription(const QString &mediaPath, double startSeconds, double durationSeconds,
                            const QString &language, const QString &modelFile, int audioTrackId, bool streaming,
                            const QStringList &httpHeaders = {});
    void transcribeNextChunk();
    void runChunk(double chunkStart, double span);
    // Returns how many seconds from `from` are safely available (buffered or already played).
    double availableSpan(double from, double want) const;
    void waitForBufferThenRun();
    // Jump cursor to playhead on big seeks; skip already-transcribed ranges. Returns true if cursor moved.
    bool followPlayhead();
    void markCovered(double from, double to);
    double skipCovered(double t) const;
    bool isCovered(double from, double to) const;
    void onPlayerSeekSettled();
    CueList runChunkPlugin(const QString &modelFile, const QVector<float> &pcm, double offsetSec,
                           const QString &language, const std::shared_ptr<std::atomic_bool> &cancel);
    // Session speech add-ons (#226/#228): one process per generation,
    // model loaded once, chunks fed as extracted, cues stream back
    // line by line, process exits after generation (RAM only active).
    bool sessionSelected() const;
    QString selectedSpeechPath() const;
    QString speechDataDir() const;
    void runLanguageAction(const QString &action, const QString &code, bool thenGenerate);
    void refreshSelectedFlags();
    void startTinySession();
    void stopTinySession(bool sendDone);
    void sendTinyChunk(const QVector<float> &pcm, double chunkStart, double span, int epoch);
    void onTinyReadyRead();
    void finishTinyChunk(const CueList &cues, bool ok);
    QVector<float> extractPcm(const QString &mediaPath, double startSec, double durationSec, int audioTrackId,
                              const QStringList &httpHeaders, const std::shared_ptr<std::atomic_bool> &cancel);

    struct Interval {
        double a = 0;
        double b = 0;
    };

    // In-flight model download, streamed to a partial file (#179).
    QPointer<StreamDownload::Download> m_download;
    QPointer<MpvItem> m_player;
    QTimer m_bufferWaitTimer;
    std::shared_ptr<std::atomic_bool> m_cancel;
    // The in-flight transcription chunk; the destructor cancels and
    // waits for it so the job never outlives this object (#174).
    QFuture<void> m_chunkFuture;

    bool m_downloading = false;
    bool m_transcribing = false;
    double m_progress = 0;
    QString m_statusText;
    QString m_errorText;
    LiveStatus m_downloadLive;

    QString m_mediaPath;
    QString m_language;
    QString m_modelFile;
    int m_audioTrackId = 0;
    bool m_streaming = false;
    QStringList m_httpHeaders;
    double m_cursor = 0;
    double m_origin = 0;
    double m_end = 0;
    bool m_firstChunk = true;
    bool m_extractInFlight = false;
    int m_chunkEpoch = 0;
    // Bumped on every start/cancel (#247): callbacks from a previous
    // video's generation must never emit cues or touch state.
    int m_generation = 0;
    int m_tinyGeneration = 0;
    int m_cuesEmitted = 0;
    int m_extractFailures = 0;
    int m_bufferWaitTicks = 0;
    bool m_generateAfterDownload = false;
    double m_pendingStart = 0;
    double m_pendingDuration = 0;
    int m_pendingAudioTrackId = 0;
    bool m_pendingStreaming = false;
    QString m_pendingMedia;
    QString m_pendingLang;
    QStringList m_pendingHeaders;
    QVector<Interval> m_covered;
    QVariantList m_languages;
    bool m_languageBusy = false;
    QPointer<QProcess> m_tinyProc;
    QPointer<QProcess> m_languageProc;
    QByteArray m_tinyBuffer;
    int m_tinyChunkId = 0;
    int m_tinyPendingId = -1;
    double m_tinyPendingStart = 0;
    double m_tinyPendingSpan = 0;
    int m_tinyPendingEpoch = 0;
    QString m_tinyTempPcm;
    static constexpr double kLocalChunkSec = 90.0;
    static constexpr double kStreamChunkSec = 30.0;
    // Treat playhead moves larger than this as seeks ASR must follow.
    static constexpr double kSeekJumpSec = 15.0;
};
