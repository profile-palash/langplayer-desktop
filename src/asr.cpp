#include "asr.h"

#include "addonprocess.h"
#include "apppaths.h"
#include "appsettings.h"
#include "mpvitem.h"
#include "network.h"
#include "plugins.h"
#include "proservice.h"
#include "streamdownload.h"
#include "streamregistry.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QtConcurrent>
#include <QTemporaryFile>
#include <QtEndian>

#include <mpv/client.h>
#include <mpv/stream_cb.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace {

QString langCode(const QString &any)
{
    const QString base = any.section(u'-', 0, 0).section(u'_', 0, 0).toLower();
    return base.isEmpty() ? QStringLiteral("en") : base;
}

} // namespace

AsrEngine::AsrEngine(QObject *parent)
    : QObject(parent)
{
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_bufferWaitTimer.setInterval(400);
    connect(&m_bufferWaitTimer, &QTimer::timeout, this, &AsrEngine::waitForBufferThenRun);
    connect(Plugins::instance(), &Plugins::changed, this, &AsrEngine::pluginChanged);
}

AsrEngine::~AsrEngine()
{
    cancel();
    if (m_languageProc && m_languageProc->state() != QProcess::NotRunning) {
        AddonProcess::killTree(m_languageProc);
        m_languageProc->waitForFinished(2000);
    }
    // The chunk job captures this; wait for it to notice the cancel
    // flag and finish before members are destroyed (#174).
    if (m_chunkFuture.isRunning())
        m_chunkFuture.waitForFinished();
}

void AsrEngine::setPlayer(MpvItem *player)
{
    if (m_player)
        disconnect(m_player, nullptr, this, nullptr);
    m_player = player;
    if (!m_player)
        return;
    // After a scrub/seek settles, retarget ASR to the new playhead.
    connect(m_player, &MpvItem::seekingChanged, this, [this] {
        if (!m_player || m_player->seeking())
            return;
        onPlayerSeekSettled();
    });
}

const QList<AsrEngine::ModelInfo> &AsrEngine::legacyCatalog()
{
    // Quantized ggml models from the official whisper.cpp Hugging Face repo.
    static const QList<ModelInfo> list = {
        {QStringLiteral("tiny"), QStringLiteral("Tiny (fast, ~31 MiB q5)"), QStringLiteral("ggml-tiny-q5_1.bin"),
         QStringLiteral("https://huggingface.co/ggerganov/whisper.cpp/resolve/5359861c739e955e79d9a303bcbc70fb988958b1/"
                        "ggml-tiny-q5_1.bin"),
         32152673, QStringLiteral("818710568da3ca15689e31a743197b520007872ff9576237bda97bd1b469c3d7")},
        {QStringLiteral("base"), QStringLiteral("Base (default, ~57 MiB q5)"), QStringLiteral("ggml-base-q5_1.bin"),
         QStringLiteral("https://huggingface.co/ggerganov/whisper.cpp/resolve/5359861c739e955e79d9a303bcbc70fb988958b1/"
                        "ggml-base-q5_1.bin"),
         59707625, QStringLiteral("422f1ae452ade6f30a004d7e5c6a43195e4433bc370bf23fac9cc591f01a8898")},
        {QStringLiteral("small"), QStringLiteral("Small (~181 MiB q5)"), QStringLiteral("ggml-small-q5_1.bin"),
         QStringLiteral("https://huggingface.co/ggerganov/whisper.cpp/resolve/5359861c739e955e79d9a303bcbc70fb988958b1/"
                        "ggml-small-q5_1.bin"),
         190085487, QStringLiteral("ae85e4a935d7a567bd102fe55afc16bb595bdb618e11b2fc7591bc08120411bb")},
        {QStringLiteral("medium"), QStringLiteral("Medium (~514 MiB q5)"), QStringLiteral("ggml-medium-q5_0.bin"),
         QStringLiteral("https://huggingface.co/ggerganov/whisper.cpp/resolve/5359861c739e955e79d9a303bcbc70fb988958b1/"
                        "ggml-medium-q5_0.bin"),
         539212467, QStringLiteral("19fea4b380c3a618ec4723c3eef2eb785ffba0d0538cf43f8f235e7b3b34220f")},
    };
    return list;
}

QList<AsrEngine::ModelInfo> AsrEngine::catalog() const
{
    const QString id = currentEngine();
    for (const Plugins::SpeechPluginInfo &info : Plugins::instance()->speechPlugins()) {
        if (info.id != id || info.modelCatalogue.isEmpty())
            continue;
        QList<ModelInfo> out;
        for (const QJsonValue &item : info.modelCatalogue) {
            const QJsonObject row = item.toObject();
            const qint64 bytes = row.value(QStringLiteral("sizeBytes")).toVariant().toLongLong();
            QString label = row.value(QStringLiteral("label")).toString();
            // The picker shows only the label, and a model can be
            // hundreds of MB: say so before the user downloads it.
            if (bytes > 0)
                label = tr("%1 · %2 MB").arg(label, QString::number(double(bytes) / 1048576, 'f', 0));
            out << ModelInfo{
                row.value(QStringLiteral("id")).toString(),  label, row.value(QStringLiteral("file")).toString(),
                row.value(QStringLiteral("url")).toString(), bytes, row.value(QStringLiteral("sha256")).toString()};
        }
        if (!out.isEmpty())
            return out;
    }
    return legacyCatalog();
}

QString AsrEngine::modelsDir() const
{
    const QString id = currentEngine();
    return AppPaths::dataDir() + QStringLiteral("/plugin-data/") + (id.isEmpty() ? QStringLiteral("speech") : id) +
           QStringLiteral("/models");
}

QString AsrEngine::modelPath(const QString &id) const
{
    ModelInfo model;
    if (!findModel(id, &model))
        return {};
    const QString path = modelsDir() + u'/' + model.fileName;
    if (QFileInfo::exists(path))
        return path;
    // Dual-read legacy Whisper models (#228): never force a
    // re-download of a model already on disk.
    const QString legacy = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                           QStringLiteral("/models/whisper/") + model.fileName;
    return QFileInfo::exists(legacy) ? legacy : path;
}

bool AsrEngine::findModel(const QString &id, ModelInfo *out) const
{
    for (const ModelInfo &m : catalog()) {
        if (m.id == id) {
            if (out)
                *out = m;
            return true;
        }
    }
    return false;
}

bool AsrEngine::modelInstalled(const QString &id) const
{
    const QString path = modelPath(id);
    return !path.isEmpty() && QFileInfo::exists(path) && QFileInfo(path).size() > 1'000'000;
}

QString AsrEngine::currentModel() const
{
    return AppSettings::instance()->asrModel();
}

QVariantList AsrEngine::models() const
{
    QVariantList out;
    for (const ModelInfo &m : catalog()) {
        out << QVariantMap{
            {"id", m.id}, {"label", m.label}, {"installed", modelInstalled(m.id)}, {"bytes", double(m.bytes)}};
    }
    return out;
}

void AsrEngine::setCurrentModel(const QString &id)
{
    if (!findModel(id, nullptr))
        return;
    AppSettings::instance()->setAsrModel(id);
    emit currentModelChanged();
}

void AsrEngine::setStatus(const QString &text)
{
    if (m_statusText == text)
        return;
    m_statusText = text;
    emit statusTextChanged();
}

void AsrEngine::setError(const QString &text)
{
    if (m_errorText == text)
        return;
    m_errorText = text;
    emit errorTextChanged();
}

void AsrEngine::setDownloadStatus(const QString &text, LiveStatus::Kind kind)
{
    m_downloadLive.set(text, kind);
    emit downloadStatusChanged();
}

QString AsrEngine::languageName(const QString &code) const
{
    for (const QVariant &v : m_languages)
        if (v.toMap().value(QStringLiteral("code")).toString() == code)
            return v.toMap().value(QStringLiteral("name")).toString();
    return code;
}

void AsrEngine::setProgress(double p)
{
    p = qBound(0.0, p, 1.0);
    if (qFuzzyCompare(m_progress, p))
        return;
    m_progress = p;
    emit progressChanged();
}

void AsrEngine::setDownloading(bool on)
{
    if (m_downloading == on)
        return;
    m_downloading = on;
    emit busyChanged();
}

void AsrEngine::setTranscribing(bool on)
{
    if (m_transcribing == on)
        return;
    m_transcribing = on;
    emit busyChanged();
}

void AsrEngine::cancel()
{
    const bool wasBusy = busy() || m_languageBusy || m_generateAfterDownload;
    // Invalidate every in-flight callback first (#247): switching
    // video must free the app at once, and the old generation must
    // never emit cues into the new video or keep it busy.
    ++m_generation;
    m_cancel->store(true);
    m_generateAfterDownload = false;
    m_extractInFlight = false;
    ++m_chunkEpoch;
    m_bufferWaitTimer.stop();
    stopTinySession(false);
    if (m_languageProc && m_languageProc->state() != QProcess::NotRunning) {
        QProcess *proc = m_languageProc;
        m_languageProc.clear();
        AddonProcess::killTree(proc);
        proc->waitForFinished(2000);
        proc->deleteLater();
    }
    m_languageBusy = false;
    emit languagesChanged();
    if (m_download)
        m_download->abort();
    setDownloading(false);
    setTranscribing(false);
    setProgress(0);
    if (m_downloadLive.kind == LiveStatus::Kind::Working)
        setDownloadStatus({}, LiveStatus::Kind::Done);
    if (wasBusy)
        setStatus(tr("Subtitle making stopped."));
}

void AsrEngine::downloadModel(const QString &id)
{
    if (!ProService::instance()->isActive()) {
        setError(ProService::lockedMessage());
        return;
    }
    ModelInfo found;
    if (!findModel(id, &found)) {
        setError(tr("Unknown model."));
        return;
    }
    const ModelInfo *info = &found;
    if (busy()) {
        setError(tr("Already busy."));
        return;
    }
    if (modelInstalled(id)) {
        setCurrentModel(id);
        setStatus(tr("Model already downloaded."));
        emit modelsChanged();
        return;
    }
    startDownload(*info);
}

void AsrEngine::deleteModel(const QString &id)
{
    ModelInfo model;
    if (findModel(id, &model)) {
        QFile::remove(modelsDir() + u'/' + model.fileName);
        QFile::remove(modelsDir() + u'/' + model.fileName + QStringLiteral(".part"));
        const QString legacy = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                               QStringLiteral("/models/whisper/") + model.fileName;
        QFile::remove(legacy);
        QFile::remove(legacy + QStringLiteral(".part"));
    }
    emit modelsChanged();
    setStatus(tr("Model removed."));
}

void AsrEngine::startDownload(const ModelInfo &info)
{
    const int generation = ++m_generation;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    auto cancel = m_cancel;
    setError({});
    setDownloading(true);
    setProgress(0);
    setStatus(tr("Downloading %1…").arg(info.label));
    setDownloadStatus(m_statusText, LiveStatus::Kind::Working);
    QDir().mkpath(modelsDir());

    // Stream the model to a partial file beside its destination,
    // hashing as it arrives (#179): the medium model is ~514 MiB and
    // must never be held whole in memory. The partial file only
    // becomes the model after its size and SHA-256 verify; a
    // cancelled or failed download removes it, so it can never be
    // mistaken for an installed model.
    const QString path = modelPath(info.id);
    const QString partial = path + QStringLiteral(".part");
    QNetworkRequest req(QUrl(info.url));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    m_download = StreamDownload::Download::start(
        Network::shared(), req, partial, info.bytes, this,
        [this, info, path, partial, generation, cancel](const StreamDownload::Result &result) {
            if (generation != m_generation)
                return; // stale download from a previous video (#247)
            m_download.clear();
            setDownloading(false);
            if (cancel->load() || result.cancelled) {
                setStatus(tr("Download cancelled."));
                setDownloadStatus(m_statusText, LiveStatus::Kind::Done);
                setProgress(0);
                return;
            }
            if (result.tooLarge || (result.ok && (result.bytes != info.bytes || result.sha256 != info.sha256))) {
                QFile::remove(partial);
                setError(tr("Model download did not match its checksum. Try again."));
                setDownloadStatus(m_errorText, LiveStatus::Kind::Problem);
                emit failed(m_errorText);
                return;
            }
            if (!result.ok) {
                setError(result.errorString);
                setDownloadStatus(m_errorText, LiveStatus::Kind::Problem);
                emit failed(result.errorString);
                return;
            }
            QString saveError;
            if (!StreamDownload::replaceFile(partial, path, &saveError)) {
                setError(tr("Couldn't save model to %1").arg(path));
                setDownloadStatus(m_errorText, LiveStatus::Kind::Problem);
                emit failed(m_errorText);
                return;
            }
            setProgress(1);
            setStatus(tr("Downloaded %1.").arg(info.label));
            setDownloadStatus(m_statusText, LiveStatus::Kind::Done);
            setCurrentModel(info.id);
            emit modelsChanged();
            if (m_generateAfterDownload) {
                m_generateAfterDownload = false;
                startTranscription(m_pendingMedia, m_pendingStart, m_pendingDuration, m_pendingLang, modelPath(info.id),
                                   m_pendingAudioTrackId, m_pendingStreaming, m_pendingHeaders);
            }
        },
        [this](qint64 received, qint64 total) {
            if (total > 0)
                setProgress(double(received) / double(total));
            if (m_downloadLive.setProgress(received, total))
                emit downloadStatusChanged();
        });
}

void AsrEngine::generate(const QString &mediaPath, double startSeconds, double durationSeconds, const QString &language,
                         int audioTrackId, bool streaming, const QStringList &httpHeaders)
{
    if (!ProService::instance()->isActive()) {
        setError(ProService::lockedMessage());
        emit failed(m_errorText);
        return;
    }
    if (busy()) {
        setError(tr("Already busy."));
        return;
    }
    if (mediaPath.isEmpty()) {
        setError(tr("No media open."));
        emit failed(m_errorText);
        return;
    }
    if (sessionSelected()) {
        ++m_generation;
        m_cancel = std::make_shared<std::atomic_bool>(false);
        // Language pack downloads to storage first (no-op when already
        // there), then one session process makes subtitles chunk by chunk.
        m_generateAfterDownload = true;
        m_pendingMedia = mediaPath;
        m_pendingStart = startSeconds;
        m_pendingDuration = durationSeconds;
        m_pendingLang = selectedLanguage();
        m_pendingAudioTrackId = audioTrackId;
        m_pendingStreaming = streaming;
        m_pendingHeaders = httpHeaders;
        runLanguageAction(QStringLiteral("download"), m_pendingLang, true);
        return;
    }
    const QString id = currentModel();
    ModelInfo found;
    if (!findModel(id, &found)) {
        setError(tr("Pick an ASR model in Settings."));
        emit failed(m_errorText);
        return;
    }
    if (!modelInstalled(id)) {
        m_generateAfterDownload = true;
        m_pendingMedia = mediaPath;
        m_pendingStart = startSeconds;
        m_pendingDuration = durationSeconds;
        m_pendingLang = language;
        m_pendingAudioTrackId = audioTrackId;
        m_pendingStreaming = streaming;
        m_pendingHeaders = httpHeaders;
        startDownload(found);
        return;
    }
    startTranscription(mediaPath, startSeconds, durationSeconds, language, modelPath(id), audioTrackId, streaming,
                       httpHeaders);
}

void AsrEngine::startTranscription(const QString &mediaPath, double startSeconds, double durationSeconds,
                                   const QString &language, const QString &modelFile, int audioTrackId, bool streaming,
                                   const QStringList &httpHeaders)
{
    ++m_generation;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    setError({});
    m_mediaPath = mediaPath;
    m_language = langCode(language);
    m_modelFile = modelFile;
    m_audioTrackId = audioTrackId;
    m_streaming = streaming;
    m_httpHeaders = httpHeaders;
    m_cursor = qMax(0.0, startSeconds);
    m_origin = m_cursor;
    m_end = durationSeconds > 0 ? durationSeconds : m_cursor + 3600.0;
    if (m_end <= m_cursor)
        m_end = m_cursor + 60.0;
    m_firstChunk = true;
    m_extractInFlight = false;
    ++m_chunkEpoch;
    m_cuesEmitted = 0;
    m_extractFailures = 0;
    m_bufferWaitTicks = 0;
    m_covered.clear();
    setTranscribing(true);
    setProgress(0);
    if (sessionSelected())
        startTinySession();
    setStatus(streaming ? tr("Waiting for stream buffer…") : tr("Extracting audio…"));
    followPlayhead();
    transcribeNextChunk();
}

void AsrEngine::markCovered(double from, double to)
{
    if (to <= from + 0.05)
        return;
    m_covered.push_back({from, to});
    std::sort(m_covered.begin(), m_covered.end(), [](const Interval &x, const Interval &y) { return x.a < y.a; });
    QVector<Interval> merged;
    for (const Interval &iv : m_covered) {
        if (merged.isEmpty() || iv.a > merged.last().b + 0.75)
            merged.push_back(iv);
        else
            merged.last().b = qMax(merged.last().b, iv.b);
    }
    m_covered = merged;
}

double AsrEngine::skipCovered(double t) const
{
    for (const Interval &iv : m_covered) {
        if (iv.b <= t)
            continue;
        if (iv.a > t)
            break;
        t = iv.b;
    }
    return t;
}

bool AsrEngine::isCovered(double from, double to) const
{
    if (to <= from)
        return true;
    double t = from;
    for (const Interval &iv : m_covered) {
        if (iv.b <= t)
            continue;
        if (iv.a > t)
            return false;
        t = iv.b;
        if (t >= to - 0.05)
            return true;
    }
    return t >= to - 0.05;
}

bool AsrEngine::followPlayhead()
{
    if (!m_player)
        return false;
    const double pos = qMax(0.0, m_player->position());
    double target = m_cursor;
    bool jumped = false;
    // Big scrub forward/back — leave the old region and chase where the user is watching.
    if (pos > m_cursor + kSeekJumpSec || pos + kSeekJumpSec < m_cursor) {
        target = pos;
        jumped = true;
    }
    const double next = skipCovered(qBound(0.0, target, m_end));
    if (qAbs(next - m_cursor) > 0.5) {
        m_cursor = next;
        jumped = true;
        m_extractFailures = 0;
        m_bufferWaitTicks = 0;
    }
    return jumped;
}

void AsrEngine::onPlayerSeekSettled()
{
    if (!m_transcribing || m_cancel->load())
        return;
    if (!followPlayhead())
        return;
    ++m_chunkEpoch; // in-flight chunk may still emit cues, but must not pin the cursor
    setStatus(tr("Following playhead to %1 s…").arg(int(m_cursor)));
    if (m_extractInFlight)
        return; // completion handler will retarget
    m_bufferWaitTimer.stop();
    transcribeNextChunk();
}

double AsrEngine::availableSpan(double from, double want) const
{
    if (!m_streaming || !m_player)
        return want;

    // Prefer audio the main player has already played/decoded — that's what "video cache" means.
    double coveredTo = from;
    const double pos = m_player->position();
    if (pos > from)
        coveredTo = pos;
    // Plus a little forward demuxer cache ahead of the playhead.
    const double cacheEnd = pos + qMax(0.0, m_player->cacheDuration());
    if (cacheEnd > coveredTo)
        coveredTo = cacheEnd;
    for (const QVariant &v : m_player->bufferedRanges()) {
        const QVariantMap m = v.toMap();
        const double a = m.value(QStringLiteral("start")).toDouble();
        const double b = m.value(QStringLiteral("end")).toDouble();
        if (b <= from || a >= from + want)
            continue;
        if (a <= coveredTo + 1.0)
            coveredTo = qMax(coveredTo, b);
    }
    return qBound(0.0, coveredTo - from, want);
}

void AsrEngine::waitForBufferThenRun()
{
    if (m_cancel->load()) {
        m_bufferWaitTimer.stop();
        setTranscribing(false);
        setStatus(tr("Cancelled."));
        return;
    }
    if (m_extractInFlight)
        return;

    followPlayhead();

    if (m_cursor >= m_end - 0.25) {
        // Caught up through end from here — keep watching for seeks into unfinished holes.
        m_bufferWaitTicks = 0;
        const double pos = m_player ? m_player->position() : m_cursor;
        if (isCovered(0, m_end) || (m_cuesEmitted > 0 && isCovered(qMax(0.0, pos - 1.0), qMin(m_end, pos + 30.0)))) {
            setStatus(tr("Caught up at playhead (%1 lines). Seek to continue unfinished parts.").arg(m_cuesEmitted));
        } else {
            setStatus(tr("Caught up at playhead. Seek to an unfinished part to continue."));
        }
        return;
    }

    if (isCovered(m_cursor, m_cursor + 5.0)) {
        m_cursor = skipCovered(m_cursor);
        m_bufferWaitTicks = 0;
        transcribeNextChunk();
        return;
    }

    const double want = qMin(m_streaming ? kStreamChunkSec : kLocalChunkSec, m_end - m_cursor);
    const double have = availableSpan(m_cursor, want);
    // ~5s is enough for a whisper chunk once the playhead has moved through it.
    const double minSpan = qMin(5.0, want);
    if (have >= minSpan) {
        m_bufferWaitTimer.stop();
        m_bufferWaitTicks = 0;
        runChunk(m_cursor, have);
        return;
    }
    ++m_bufferWaitTicks;
    const double pos = m_player ? m_player->position() : 0;
    setStatus(tr("Waiting for played/cached audio at %1 s… (now at %2 s)").arg(int(m_cursor)).arg(int(pos)));
    if (m_bufferWaitTicks > 450) {
        // Don't die on a seek gap — keep following the playhead instead.
        m_bufferWaitTicks = 0;
        followPlayhead();
        setStatus(tr("Still waiting at %1 s — keep playing, or seek elsewhere.").arg(int(m_cursor)));
    }
}

void AsrEngine::transcribeNextChunk()
{
    if (m_cancel->load()) {
        m_bufferWaitTimer.stop();
        setTranscribing(false);
        setStatus(tr("Cancelled."));
        setProgress(0);
        return;
    }
    if (m_extractInFlight)
        return;

    followPlayhead();

    if (m_cursor >= m_end - 0.25) {
        m_bufferWaitTicks = 0;
        setProgress(qBound(0.0, (m_cursor - m_origin) / qMax(1.0, m_end - m_origin), 1.0));
        if (m_cuesEmitted == 0 && isCovered(m_origin, m_end)) {
            m_bufferWaitTimer.stop();
            setTranscribing(false);
            const QString msg = tr("No speech found. Try another audio track, or let the stream buffer further.");
            setError(msg);
            setStatus(msg);
            emit failed(msg);
            return;
        }
        if (!m_streaming) {
            // Local file done: end the TinyASR session so its RAM is
            // freed; Whisper has no process to stop.
            stopTinySession(true);
            setTranscribing(false);
            setProgress(1);
            setStatus(tr("Subtitles ready (%1 lines).").arg(m_cuesEmitted));
            emit finished();
            return;
        }
        // Stay alive so a later seek into an unfinished hole can resume.
        setStatus(m_cuesEmitted > 0
                      ? tr("Caught up at playhead (%1 lines). Seek to continue unfinished parts.").arg(m_cuesEmitted)
                      : tr("Caught up at playhead. Seek to an unfinished part to continue."));
        if (!m_bufferWaitTimer.isActive())
            m_bufferWaitTimer.start();
        return;
    }

    // Cap this chunk so we don't re-enter already-done territory.
    double want = qMin(m_streaming ? kStreamChunkSec : kLocalChunkSec, m_end - m_cursor);
    for (const Interval &iv : m_covered) {
        if (iv.a > m_cursor && iv.a < m_cursor + want)
            want = iv.a - m_cursor;
    }
    if (want < 1.0) {
        m_cursor = skipCovered(m_cursor);
        transcribeNextChunk();
        return;
    }

    if (m_streaming) {
        const double have = availableSpan(m_cursor, want);
        if (have < qMin(5.0, want)) {
            m_bufferWaitTicks = 0;
            const double pos = m_player ? m_player->position() : 0;
            setStatus(tr("Waiting for played/cached audio at %1 s… (now at %2 s)").arg(int(m_cursor)).arg(int(pos)));
            if (!m_bufferWaitTimer.isActive())
                m_bufferWaitTimer.start();
            return;
        }
        runChunk(m_cursor, have);
        return;
    }
    runChunk(m_cursor, want);
}

void AsrEngine::runChunk(double chunkStart, double span)
{
    if (span < 1.0) {
        m_cursor = skipCovered(chunkStart + qMax(span, 1.0));
        transcribeNextChunk();
        return;
    }
    if (isCovered(chunkStart, chunkStart + span)) {
        m_cursor = skipCovered(chunkStart + span);
        transcribeNextChunk();
        return;
    }

    const QString media = m_mediaPath;
    const QString model = m_modelFile;
    const QString lang = m_language;
    const int aid = m_audioTrackId;
    const QStringList headers = m_httpHeaders;
    auto cancel = m_cancel;
    const int epoch = m_chunkEpoch;
    const int generation = m_generation;

    m_extractInFlight = true;
    setStatus(tr("Transcribing %1–%2 s…").arg(int(chunkStart)).arg(int(chunkStart + span)));

    m_chunkFuture = QtConcurrent::run([this, media, model, lang, aid, headers, chunkStart, span, cancel, epoch,
                                       generation] {
        if (cancel->load())
            return;
        const QVector<float> pcm = extractPcm(media, chunkStart, span, aid, headers, cancel);
        const bool extractOk = !pcm.isEmpty();
        CueList cues;
        const bool tiny = sessionSelected();
        if (extractOk && !cancel->load() && !tiny)
            cues = runChunkPlugin(model, pcm, chunkStart, lang, cancel);

        QMetaObject::invokeMethod(
            this,
            [this, cues, pcm, tiny, extractOk, chunkStart, span, cancel, epoch, generation] {
                if (generation != m_generation)
                    return; // previous video's chunk (#247): drop silently
                if (tiny && extractOk && !cancel->load()) {
                    // Session process lives on the main thread; cues come
                    // back line by line in onTinyReadyRead().
                    sendTinyChunk(pcm, chunkStart, span, epoch);
                    return;
                }
                m_extractInFlight = false;
                if (cancel->load()) {
                    setTranscribing(false);
                    setStatus(tr("Cancelled."));
                    return;
                }
                if (!extractOk) {
                    ++m_extractFailures;
                    if (epoch != m_chunkEpoch) {
                        followPlayhead();
                        transcribeNextChunk();
                        return;
                    }
                    if (m_streaming) {
                        // If the playhead already moved past this chunk, skip it instead of stalling.
                        const double pos = m_player ? m_player->position() : 0;
                        if (pos > chunkStart + span + 2.0 && m_extractFailures >= 2) {
                            setStatus(tr("Skipped unreadable chunk at %1 s").arg(int(chunkStart)));
                            m_extractFailures = 0;
                            // Don't mark covered — user can seek back later to retry.
                            if (epoch == m_chunkEpoch)
                                m_cursor = skipCovered(chunkStart + span);
                            followPlayhead();
                            setProgress((m_cursor - m_origin) / qMax(1.0, m_end - m_origin));
                            transcribeNextChunk();
                            return;
                        }
                        setStatus(tr("Chunk not ready at %1 s — waiting for playhead…").arg(int(chunkStart)));
                        m_bufferWaitTicks = 0;
                        if (!m_bufferWaitTimer.isActive())
                            m_bufferWaitTimer.start();
                        return;
                    }
                    if (m_extractFailures >= 2 && m_cuesEmitted == 0) {
                        setTranscribing(false);
                        const QString msg = tr("Couldn't decode audio with libmpv. Try another track or a local file.");
                        setError(msg);
                        setStatus(msg);
                        emit failed(msg);
                        return;
                    }
                } else {
                    m_extractFailures = 0;
                    markCovered(chunkStart, chunkStart + span);
                }

                QVariantList list;
                for (const Cue &c : cues) {
                    list << QVariantMap{{"startMs", double(c.startMs)}, {"endMs", double(c.endMs)}, {"text", c.text}};
                }
                if (!list.isEmpty()) {
                    const bool replace = m_firstChunk;
                    m_firstChunk = false;
                    m_cuesEmitted += list.size();
                    emit cuesReady(list, replace);
                }

                // Stale chunk after a seek: keep its cues/coverage, but don't drag the cursor back.
                if (epoch == m_chunkEpoch)
                    m_cursor = skipCovered(chunkStart + span);
                followPlayhead();
                setProgress((m_cursor - m_origin) / qMax(1.0, m_end - m_origin));
                transcribeNextChunk();
            },
            Qt::QueuedConnection);
    });
}

QVector<float> AsrEngine::extractPcm(const QString &mediaPath, double startSec, double durationSec, int audioTrackId,
                                     const QStringList &httpHeaders, const std::shared_ptr<std::atomic_bool> &cancel)
{
    // Decode a slice to 16 kHz mono s16 via a throwaway libmpv instance.
    QTemporaryFile tmp(QDir::temp().filePath(QStringLiteral("langplayer-asr-XXXXXX.wav")));
    tmp.setAutoRemove(true);
    if (!tmp.open())
        return {};
    const QString outPath = tmp.fileName();
    tmp.close();

    mpv_handle *mpv = mpv_create();
    if (!mpv)
        return {};

    auto setOpt = [mpv](const char *name, const QByteArray &value) {
        mpv_set_option_string(mpv, name, value.constData());
    };
    setOpt("vid", "no");
    setOpt("vo", "null");
    setOpt("terminal", "no");
    setOpt("msg-level", "all=error");
    setOpt("audio-display", "no");
    setOpt("ao", "pcm");
    setOpt("ao-pcm-file", outPath.toUtf8());
    setOpt("ao-pcm-waveheader", "yes");
    setOpt("audio-channels", "mono");
    setOpt("audio-samplerate", "16000");
    setOpt("audio-format", "s16");
    setOpt("hr-seek", "yes");
    setOpt("ytdl", "no");
    if (!httpHeaders.isEmpty()) {
        // Node array form: header values may contain commas.
        std::vector<QByteArray> storage;
        std::vector<mpv_node> values;
        for (const QString &header : httpHeaders) {
            storage.push_back(header.toUtf8());
            mpv_node value{};
            value.format = MPV_FORMAT_STRING;
            value.u.string = storage.back().data();
            values.push_back(value);
        }
        mpv_node list{};
        list.format = MPV_FORMAT_NODE_ARRAY;
        mpv_node_list array{};
        array.num = int(values.size());
        array.values = values.data();
        list.u.list = &array;
        mpv_set_option(mpv, "http-header-fields", MPV_FORMAT_NODE, &list);
    }
    setOpt("keep-open", "no");
    setOpt("idle", "once");
    setOpt("pause", "no");
    if (audioTrackId > 0)
        setOpt("aid", QByteArray::number(audioTrackId));

    // For mid-stream slices, seek after load — more reliable than --start on HTTP.
    // Length is enforced by stopping when time-pos reaches the end.
    const bool seekAfterLoad = startSec > 0.25;
    if (!seekAfterLoad) {
        setOpt("start", QByteArray::number(startSec, 'f', 3));
        setOpt("length", QByteArray::number(durationSec, 'f', 3));
    }

    if (mpv_initialize(mpv) < 0) {
        mpv_destroy(mpv);
        return {};
    }
    // Same lpstream:// protocol the main player uses (HTTP Range via StreamRegistry).
    mpv_stream_cb_add_ro(mpv, StreamRegistry::kProtocol, nullptr, &StreamRegistry::openCallback);

    const QByteArray uri = mediaPath.toUtf8();
    const char *loadCmd[] = {"loadfile", uri.constData(), "replace", nullptr};
    if (mpv_command(mpv, loadCmd) < 0) {
        mpv_terminate_destroy(mpv);
        return {};
    }

    bool loaded = !seekAfterLoad;
    const double endAt = startSec + durationSec;
    for (;;) {
        if (cancel->load()) {
            mpv_command_string(mpv, "stop");
            break;
        }
        mpv_event *ev = mpv_wait_event(mpv, 0.2);
        if (ev->event_id == MPV_EVENT_FILE_LOADED && seekAfterLoad && !loaded) {
            loaded = true;
            const QByteArray startStr = QByteArray::number(startSec, 'f', 3);
            const char *seekCmd[] = {"seek", startStr.constData(), "absolute", "exact", nullptr};
            mpv_command(mpv, seekCmd);
            continue;
        }
        if (ev->event_id == MPV_EVENT_END_FILE || ev->event_id == MPV_EVENT_SHUTDOWN)
            break;
        if (seekAfterLoad && loaded) {
            double pos = 0;
            if (mpv_get_property(mpv, "time-pos", MPV_FORMAT_DOUBLE, &pos) >= 0 && pos >= endAt - 0.15) {
                mpv_command_string(mpv, "stop");
                break;
            }
        }
    }
    mpv_terminate_destroy(mpv);

    if (cancel->load()) {
        QFile::remove(outPath);
        return {};
    }

    QFile file(outPath);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray wav = file.readAll();
    file.close();
    QFile::remove(outPath);

    // Accept shorter slices for stream chunks (~3s minimum).
    if (wav.size() < 44 + 16000 * 3 * 2 || !wav.startsWith("RIFF"))
        return {};
    int dataPos = -1;
    int dataSize = 0;
    int bitsPerSample = 16;
    int audioFormat = 1;
    for (int i = 12; i + 8 <= wav.size();) {
        const char *id = wav.constData() + i;
        const quint32 size = qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(wav.constData() + i + 4));
        if (qstrncmp(id, "fmt ", 4) == 0 && size >= 16) {
            audioFormat = qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(wav.constData() + i + 8));
            bitsPerSample = qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(wav.constData() + i + 22));
        } else if (qstrncmp(id, "data", 4) == 0) {
            dataPos = i + 8;
            dataSize = int(size);
            break;
        }
        i += 8 + int(size) + int(size & 1);
    }
    if (dataPos < 0 || dataPos + dataSize > wav.size() || dataSize <= 0)
        return {};

    QVector<float> pcm;
    if (bitsPerSample == 16 || audioFormat == 1) {
        const int n = dataSize / 2;
        if (n < 16000 * 2) // < ~2s
            return {};
        pcm.resize(n);
        for (int i = 0; i < n; ++i) {
            const qint16 sample =
                qFromLittleEndian<qint16>(reinterpret_cast<const uchar *>(wav.constData() + dataPos + i * 2));
            pcm[i] = sample / 32768.0f;
        }
    } else if (bitsPerSample == 32 || audioFormat == 3) {
        const int n = dataSize / int(sizeof(float));
        if (n < 16000 * 2)
            return {};
        pcm.resize(n);
        memcpy(pcm.data(), wav.constData() + dataPos, size_t(n) * sizeof(float));
    }
    return pcm;
}

bool AsrEngine::pluginInstalled() const
{
    return Plugins::instance()->speechAvailable();
}

void AsrEngine::refreshPlugin()
{
    emit pluginChanged();
}

// ---- Speech add-on picker + TinyASR (#226) ----

QVariantList AsrEngine::engines() const
{
    QVariantList out;
    for (const Plugins::SpeechPluginInfo &info : Plugins::instance()->speechPlugins())
        out << QVariantMap{{"id", info.id},
                           {"name", info.name},
                           {"engine", info.engine},
                           {"sessionMode", info.sessionMode},
                           {"catalogueSize", int(info.modelCatalogue.size())}};
    return out;
}

QString AsrEngine::currentEngine() const
{
    QString wanted = AppSettings::instance()->preferredProvider(QStringLiteral("speech"));
    if (wanted.isEmpty())
        wanted = AppSettings::instance()->asrPluginId();
    const auto list = Plugins::instance()->speechPlugins();
    for (const Plugins::SpeechPluginInfo &info : list)
        if (info.id == wanted)
            return info.id;
    // Default: Whisper when present (existing users see no change).
    for (const Plugins::SpeechPluginInfo &info : list)
        if (info.engine == QStringLiteral("whisper"))
            return info.id;
    return list.isEmpty() ? QString() : list.first().id;
}

void AsrEngine::setCurrentEngine(const QString &id)
{
    for (const Plugins::SpeechPluginInfo &info : Plugins::instance()->speechPlugins()) {
        if (info.id == id) {
            AppSettings::instance()->setAsrPluginId(id);
            Plugins::instance()->setPreferredProvider(QStringLiteral("speech"), id);
            emit currentEngineChanged();
            emit modelsChanged();
            if (info.sessionMode == QStringLiteral("session"))
                refreshLanguages();
            return;
        }
    }
}

bool AsrEngine::sessionSelected() const
{
    // Declared contract, not engine name (#248): any session-mode
    // speech add-on uses the session flow, any chunk-mode add-on
    // (Whisper today) uses per-chunk calls.
    const QString id = currentEngine();
    for (const Plugins::SpeechPluginInfo &info : Plugins::instance()->speechPlugins())
        if (info.id == id)
            return info.sessionMode == QStringLiteral("session");
    return false;
}

QString AsrEngine::selectedSpeechPath() const
{
    // The selected add-on's own executable (#248). Returning another
    // engine's binary made Whisper run TinyASR (or nothing) and
    // produce zero cues.
    const QString id = currentEngine();
    for (const Plugins::SpeechPluginInfo &info : Plugins::instance()->speechPlugins())
        if (info.id == id)
            return info.path;
    return {};
}

QString AsrEngine::speechDataDir() const
{
    // Downloaded language packs live in storage, never in RAM; the
    // model only loads while subtitles are being made.
    const QString id = currentEngine();
    return AppPaths::dataDir() + QStringLiteral("/plugin-data/") + (id.isEmpty() ? QStringLiteral("speech") : id);
}

QString AsrEngine::selectedLanguage() const
{
    // Persisted choice wins while its pack is downloaded; otherwise
    // the learning language, then any downloaded pack (#250). With
    // no list yet, the stored/learning code is the honest default.
    const QString stored = AppSettings::instance()->asrLanguage();
    const QString learning = langCode(AppSettings::instance()->studyLang());
    if (m_languages.isEmpty())
        return stored.isEmpty() ? learning : stored;
    QString firstDownloaded;
    bool learningDownloaded = false;
    for (const QVariant &v : m_languages) {
        const QVariantMap row = v.toMap();
        if (!row.value(QStringLiteral("downloaded")).toBool())
            continue;
        const QString code = row.value(QStringLiteral("code")).toString();
        if (code == stored)
            return stored;
        if (firstDownloaded.isEmpty())
            firstDownloaded = code;
        if (code == learning)
            learningDownloaded = true;
    }
    if (learningDownloaded)
        return learning;
    return firstDownloaded.isEmpty() ? learning : firstDownloaded;
}

void AsrEngine::setSelectedLanguage(const QString &code)
{
    const QString clean = langCode(code);
    for (const QVariant &v : m_languages) {
        const QVariantMap row = v.toMap();
        if (row.value(QStringLiteral("code")).toString() == clean && row.value(QStringLiteral("downloaded")).toBool()) {
            AppSettings::instance()->setAsrLanguage(clean);
            refreshSelectedFlags();
            emit languagesChanged();
            setStatus(tr("Language selected."));
            return;
        }
    }
}

void AsrEngine::refreshSelectedFlags()
{
    const QString selected = selectedLanguage();
    for (QVariant &v : m_languages) {
        QVariantMap row = v.toMap();
        row[QStringLiteral("selected")] = row.value(QStringLiteral("code")).toString() == selected &&
                                          row.value(QStringLiteral("downloaded")).toBool();
        v = row;
    }
}

void AsrEngine::refreshLanguages()
{
    if (!m_languageBusy && sessionSelected() && !selectedSpeechPath().isEmpty())
        runLanguageAction(QStringLiteral("status"), {}, false);
}

void AsrEngine::downloadLanguage(const QString &code)
{
    if (!ProService::instance()->isActive()) {
        setError(ProService::lockedMessage());
        setDownloadStatus(m_errorText, LiveStatus::Kind::Problem);
        return;
    }
    runLanguageAction(QStringLiteral("download"), code, false);
}

void AsrEngine::removeLanguage(const QString &code)
{
    runLanguageAction(QStringLiteral("remove"), code, false);
}

void AsrEngine::runLanguageAction(const QString &action, const QString &code, bool thenGenerate)
{
    const QString plugin = selectedSpeechPath();
    if (plugin.isEmpty() || m_languageBusy || !sessionSelected())
        return;
    const int generation = m_generation;
    m_languageBusy = true;
    emit languagesChanged();
    const QString name = languageName(code);
    if (action == QStringLiteral("download")) {
        setDownloading(true);
        setStatus(tr("Downloading language pack…"));
    }
    // Making subtitles asks for the pack every time, mostly to find it
    // is already here: only the buttons in the list report it.
    if (!thenGenerate && action == QStringLiteral("download"))
        setDownloadStatus(tr("Downloading %1 for subtitles…").arg(name), LiveStatus::Kind::Working);
    else if (!thenGenerate && action == QStringLiteral("remove"))
        setDownloadStatus(tr("Removing %1…").arg(name), LiveStatus::Kind::Working);
    auto *proc = new QProcess(this);
    m_languageProc = proc;
    AddonProcess::prepare(proc);
    QStringList args{QStringLiteral("--action"), action, QStringLiteral("--data-dir"), speechDataDir()};
    if (!code.isEmpty())
        args << QStringLiteral("--lang") << code;
    connect(proc, &QProcess::finished, this,
            [this, proc, action, code, name, thenGenerate, generation](int exitCode, QProcess::ExitStatus) {
                if (generation != m_generation) {
                    proc->deleteLater();
                    return; // cancelled by a video switch (#247)
                }
                const QByteArray out = proc->readAllStandardOutput();
                const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                proc->deleteLater();
                m_languageBusy = false;
                setDownloading(false);
                const QJsonObject json = QJsonDocument::fromJson(out).object();
                if (action == QStringLiteral("status") && json.value(QStringLiteral("ok")).toBool()) {
                    QVariantList rows;
                    const int supported = json.value(QStringLiteral("supportedVersion")).toInt(0);
                    for (const QJsonValue &v : json.value(QStringLiteral("languages")).toArray()) {
                        const QJsonObject o = v.toObject();
                        // Newer packs than this add-on build understands stay
                        // hidden (#226); the add-on also filters its own list.
                        const int minVersion =
                            o.value(QStringLiteral("minVersion")).toInt(o.value(QStringLiteral("version")).toInt(0));
                        if (supported > 0 && minVersion > supported)
                            continue;
                        if (o.value(QStringLiteral("code")).toString().isEmpty())
                            continue;
                        rows << QVariantMap{{"code", o.value(QStringLiteral("code")).toString()},
                                            {"name", o.value(QStringLiteral("name")).toString()},
                                            {"sizeBytes", o.value(QStringLiteral("sizeBytes")).toVariant()},
                                            {"downloaded", o.value(QStringLiteral("downloaded")).toBool()},
                                            {"alsoIncludes", o.value(QStringLiteral("alsoIncludes")).toString()}};
                    }
                    m_languages = rows;
                    refreshSelectedFlags();
                }
                emit languagesChanged();
                if (exitCode != 0) {
                    const QString msg = err.isEmpty() ? tr("Language pack download failed. Try again.") : err;
                    setError(msg);
                    setDownloadStatus(msg, LiveStatus::Kind::Problem);
                    if (thenGenerate) {
                        m_generateAfterDownload = false;
                        emit failed(msg);
                    }
                    return;
                }
                if (action != QStringLiteral("status")) {
                    setStatus(action == QStringLiteral("download") ? tr("Language pack ready.")
                                                                   : tr("Language pack removed."));
                    if (!thenGenerate)
                        setDownloadStatus(action == QStringLiteral("download")
                                              ? tr("%1 is ready for making subtitles.").arg(name)
                                              : tr("%1 was removed.").arg(name),
                                          LiveStatus::Kind::Done);
                    if (action == QStringLiteral("download") && !code.isEmpty())
                        AppSettings::instance()->setAsrLanguage(langCode(code));
                    if (action == QStringLiteral("remove") && AppSettings::instance()->asrLanguage() == langCode(code))
                        AppSettings::instance()->setAsrLanguage({});
                    refreshLanguages();
                }
                if (thenGenerate && m_generateAfterDownload) {
                    m_generateAfterDownload = false;
                    startTranscription(m_pendingMedia, m_pendingStart, m_pendingDuration, m_pendingLang, {},
                                       m_pendingAudioTrackId, m_pendingStreaming, m_pendingHeaders);
                }
            });
    proc->start(plugin, args);
}

void AsrEngine::startTinySession()
{
    stopTinySession(false);
    const QString plugin = selectedSpeechPath();
    if (plugin.isEmpty())
        return;
    m_tinyProc = new QProcess(this);
    AddonProcess::prepare(m_tinyProc);
    connect(m_tinyProc, &QProcess::readyReadStandardOutput, this, &AsrEngine::onTinyReadyRead);
    const int generation = m_generation;
    connect(m_tinyProc, &QProcess::finished, this, [this, generation](int, QProcess::ExitStatus) {
        if (generation != m_generation)
            return;
        if (m_tinyPendingId >= 0 && m_transcribing && !m_cancel->load()) {
            m_tinyPendingId = -1;
            m_extractInFlight = false;
            setTranscribing(false);
            const QString msg = tr("The speech add-on stopped. Try again, or pick another speech add-on.");
            setError(msg);
            emit failed(msg);
        }
    });
    m_tinyBuffer.clear();
    m_tinyPendingId = -1;
    m_tinyGeneration = m_generation;
    m_tinyProc->start(plugin, {QStringLiteral("--session"), QStringLiteral("--language"), m_language,
                               QStringLiteral("--data-dir"), speechDataDir()});
}

void AsrEngine::stopTinySession(bool sendDone)
{
    if (!m_tinyProc)
        return;
    QProcess *proc = m_tinyProc;
    m_tinyProc.clear();
    m_tinyPendingId = -1;
    if (!m_tinyTempPcm.isEmpty()) {
        QFile::remove(m_tinyTempPcm);
        m_tinyTempPcm.clear();
    }
    if (proc->state() == QProcess::NotRunning) {
        proc->deleteLater();
        return;
    }
    if (sendDone) {
        proc->write("{\"cmd\":\"done\"}\n");
        proc->closeWriteChannel();
        if (!proc->waitForFinished(3000))
            AddonProcess::killTree(proc);
    } else {
        AddonProcess::killTree(proc);
        proc->waitForFinished(2000);
    }
    proc->deleteLater();
}

void AsrEngine::sendTinyChunk(const QVector<float> &pcm, double chunkStart, double span, int epoch)
{
    if (!m_tinyProc || m_tinyProc->state() == QProcess::NotRunning) {
        m_extractInFlight = false;
        setTranscribing(false);
        const QString msg = tr("The speech add-on is not running. Download the language pack first.");
        setError(msg);
        emit failed(msg);
        return;
    }
    QTemporaryFile pcmFile(QDir::tempPath() + QStringLiteral("/langplayer-tinyasr-XXXXXX.raw"));
    pcmFile.setAutoRemove(false);
    if (!pcmFile.open()) {
        finishTinyChunk({}, false);
        return;
    }
    pcmFile.write(reinterpret_cast<const char *>(pcm.constData()), qint64(pcm.size()) * qint64(sizeof(float)));
    pcmFile.close();
    m_tinyTempPcm = pcmFile.fileName();
    m_tinyPendingId = ++m_tinyChunkId;
    m_tinyPendingStart = chunkStart;
    m_tinyPendingSpan = span;
    m_tinyPendingEpoch = epoch;
    const QJsonObject cmd{{QStringLiteral("cmd"), QStringLiteral("chunk")},
                          {QStringLiteral("id"), m_tinyPendingId},
                          {QStringLiteral("offset"), chunkStart},
                          {QStringLiteral("pcm"), m_tinyTempPcm}};
    m_tinyProc->write(QJsonDocument(cmd).toJson(QJsonDocument::Compact) + '\n');
}

void AsrEngine::onTinyReadyRead()
{
    if (!m_tinyProc)
        return;
    m_tinyBuffer += m_tinyProc->readAllStandardOutput();
    if (m_tinyBuffer.size() > 8 * 1024 * 1024) { // same cap as Whisper (#184)
        stopTinySession(false);
        finishTinyChunk({}, false);
        return;
    }
    int nl;
    while ((nl = m_tinyBuffer.indexOf('\n')) >= 0) {
        const QByteArray line = m_tinyBuffer.left(nl);
        m_tinyBuffer.remove(0, nl + 1);
        const QJsonObject json = QJsonDocument::fromJson(line).object();
        const QString event = json.value(QStringLiteral("event")).toString();
        if (event == QStringLiteral("cues") && json.value(QStringLiteral("id")).toInt() == m_tinyPendingId) {
            CueList cues;
            int i = 0;
            for (const QJsonValue &v : json.value(QStringLiteral("cues")).toArray()) {
                const QJsonObject o = v.toObject();
                const QString text = o.value(QStringLiteral("text")).toString().trimmed();
                if (text.isEmpty())
                    continue;
                Cue c;
                c.id = qint64(m_tinyPendingStart * 1000) + i++;
                c.startMs = qint64(o.value(QStringLiteral("start")).toDouble() * 1000.0);
                c.endMs = qint64(o.value(QStringLiteral("end")).toDouble() * 1000.0);
                if (c.endMs <= c.startMs)
                    c.endMs = c.startMs + 500;
                c.text = text;
                cues << c;
            }
            finishTinyChunk(cues, true);
        } else if (event == QStringLiteral("error") && m_tinyPendingId >= 0) {
            finishTinyChunk({}, false);
        }
    }
}

void AsrEngine::finishTinyChunk(const CueList &cues, bool ok)
{
    if (m_tinyGeneration != m_generation)
        return; // previous video's session (#247)
    const double chunkStart = m_tinyPendingStart;
    const double span = m_tinyPendingSpan;
    const int epoch = m_tinyPendingEpoch;
    m_tinyPendingId = -1;
    m_extractInFlight = false;
    if (!m_tinyTempPcm.isEmpty()) {
        QFile::remove(m_tinyTempPcm);
        m_tinyTempPcm.clear();
    }
    if (m_cancel->load()) {
        setTranscribing(false);
        setStatus(tr("Cancelled."));
        return;
    }
    if (ok)
        markCovered(chunkStart, chunkStart + span);
    QVariantList list;
    for (const Cue &c : cues)
        list << QVariantMap{{"startMs", double(c.startMs)}, {"endMs", double(c.endMs)}, {"text", c.text}};
    if (!list.isEmpty()) {
        const bool replace = m_firstChunk;
        m_firstChunk = false;
        m_cuesEmitted += list.size();
        emit cuesReady(list, replace);
    }
    if (epoch == m_chunkEpoch)
        m_cursor = skipCovered(chunkStart + span);
    followPlayhead();
    setProgress((m_cursor - m_origin) / qMax(1.0, m_end - m_origin));
    if (!ok && m_cuesEmitted == 0 && epoch == m_chunkEpoch) {
        // One failed chunk with nothing yet: keep going like Whisper
        // does for unreadable chunks; the next chunk may work.
        setStatus(tr("Chunk at %1 s gave no subtitles, continuing…").arg(int(chunkStart)));
    }
    transcribeNextChunk();
}

// Transcription runs in the separate Speech add-on (Whisper plugin), never in
// this binary. Contract: langplayer-whisper-plugin --model <path>
// --language <code|auto> --offset <seconds> --pcm <float32le 16kHz mono file>
// prints {"cues":[{"start":s,"end":s,"text":"..."}]} on stdout.
CueList AsrEngine::runChunkPlugin(const QString &modelFile, const QVector<float> &pcm, double offsetSec,
                                  const QString &language, const std::shared_ptr<std::atomic_bool> &cancel)
{
    CueList out;
    if (!ProService::instance()->isActive())
        return out;
    const QString plugin = selectedSpeechPath();
    if (pcm.isEmpty() || modelFile.isEmpty() || plugin.isEmpty())
        return out;
    QTemporaryFile pcmFile(QDir::tempPath() + QStringLiteral("/langplayer-asr-XXXXXX.raw"));
    if (!pcmFile.open())
        return out;
    pcmFile.write(reinterpret_cast<const char *>(pcm.constData()), qint64(pcm.size()) * qint64(sizeof(float)));
    pcmFile.flush();
    QProcess proc;
    AddonProcess::prepare(&proc);
    proc.start(plugin, {QStringLiteral("--model"), modelFile, QStringLiteral("--language"),
                        language.isEmpty() ? QStringLiteral("auto") : language, QStringLiteral("--offset"),
                        QString::number(offsetSec, 'f', 3), QStringLiteral("--pcm"), pcmFile.fileName()});
    if (!proc.waitForStarted(10000))
        return out;
    // Drain stdout/stderr while the add-on runs, capped (#184): a
    // buggy speech add-on must not fill memory before anyone looks at
    // its answer. Chunks are at most 90s of audio; allow generous CPU
    // time, honour cancel, and kill the whole tree either way.
    constexpr qint64 kMaxWhisperOutputBytes = 8 * 1024 * 1024;
    QByteArray answer;
    qint64 stderrBytes = 0;
    bool tooLarge = false;
    const auto drain = [&] {
        const QByteArray chunk = proc.readAllStandardOutput();
        if (answer.size() + chunk.size() > kMaxWhisperOutputBytes)
            tooLarge = true;
        else
            answer += chunk;
        stderrBytes += proc.readAllStandardError().size();
        if (stderrBytes > kMaxWhisperOutputBytes)
            tooLarge = true;
    };
    while (proc.state() != QProcess::NotRunning) {
        if (cancel && cancel->load()) {
            AddonProcess::killTree(&proc);
            proc.waitForFinished(2000);
            return out;
        }
        proc.waitForReadyRead(200);
        drain();
        if (tooLarge) {
            AddonProcess::killTree(&proc);
            proc.waitForFinished(2000);
            return out;
        }
    }
    drain();
    if (tooLarge || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
        return out;
    const QJsonArray cues = QJsonDocument::fromJson(answer).object().value(QStringLiteral("cues")).toArray();
    int i = 0;
    for (const QJsonValue &v : cues) {
        const QJsonObject o = v.toObject();
        QString line = o.value(QStringLiteral("text")).toString().trimmed();
        line.remove(QRegularExpression(QStringLiteral("^\\[.*?\\]\\s*")));
        if (line.isEmpty())
            continue;
        Cue c;
        c.id = qint64(offsetSec * 1000) + i++;
        c.startMs = qint64(o.value(QStringLiteral("start")).toDouble() * 1000.0);
        c.endMs = qint64(o.value(QStringLiteral("end")).toDouble() * 1000.0);
        if (c.endMs <= c.startMs)
            c.endMs = c.startMs + 500;
        c.text = line;
        out << c;
    }
    return out;
}
