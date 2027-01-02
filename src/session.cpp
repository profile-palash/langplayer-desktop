#include "session.h"

#include "appsettings.h"
#include "backup.h"
#include "contextprompt.h"
#include "googleauth.h"
#include "languages.h"
#include "mkvtap.h"
#include "mpvitem.h"
#include "plugins.h"
#include "randomreader.h"
#include "streamregistry.h"
#include "wordstore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <functional>
#include <memory>

namespace {

constexpr qint64 kExternalIdBase = 1000000000;
// Cues become active this much early, so a frame-accurate seek to a cue's start always lands in it.
constexpr qint64 kLeadMs = 40;

bool isBitmapCodec(const QString &codec)
{
    static const QStringList bitmap = {QStringLiteral("hdmv_pgs_subtitle"), QStringLiteral("dvd_subtitle"),
                                       QStringLiteral("dvb_subtitle"),      QStringLiteral("xsub"),
                                       QStringLiteral("dvb_teletext"),      QStringLiteral("pgssub")};
    return bitmap.contains(codec.toLower());
}

QString scanResultText(MkvTap::ScanResult r)
{
    switch (r) {
    case MkvTap::ScanResult::IndexComplete:
    case MkvTap::ScanResult::WalkComplete:
        return Session::tr("all subtitles");
    case MkvTap::ScanResult::NoIndex:
        return Session::tr("subtitles fill in as the video loads");
    case MkvTap::ScanResult::Failed:
        return Session::tr("subtitle list not available");
    default:
        return {};
    }
}

} // namespace

Session::Session(QObject *parent)
    : QObject(parent)
    , m_lookup(&m_translation)
{
    AppSettings *settings = AppSettings::instance();
    auto resetTranslations = [this] {
        m_translations.clear();
        m_translatingIds.clear();
        m_translationPrefetchAt = -1;
        m_cueModel.clearTranslations();
        m_activeTranslation.clear();
        translateActive();
    };
    connect(settings, &AppSettings::studyLangChanged, this, resetTranslations);
    connect(settings, &AppSettings::nativeLangChanged, this, resetTranslations);
    connect(&m_subtitleSearch, &SubtitleSearchClient::subtitleReady, this,
            [this](const QString &name, const QString &text) { loadSubtitleData(name, text); });
    connect(&m_lookup, &WordLookup::changed, this, &Session::rememberSavedDetails);
    // Installed-only feature UI (#133): when an add-on is removed or
    // disabled, its live surface goes away at once. Manual translation
    // tracks are core and stay; automatic translation and Context do not.
    connect(Plugins::instance(), &Plugins::changed, this, [this] {
        Plugins *plugins = Plugins::instance();
        if (!plugins->contextAvailable())
            m_context.clear();
        if (!plugins->translationAvailable() && m_translationKey == u"auto") {
            m_cueModel.clearTranslations();
            if (!m_activeTranslation.isEmpty()) {
                m_activeTranslation.clear();
                emit activeTranslationChanged();
            }
        } else if (m_translationKey != u"auto") {
            updateTranslationText();
        } else if (plugins->translationAvailable()) {
            translateActive();
        }
    });
    connect(&m_context, &ContextAi::changed, this, &Session::rememberSavedDetails);
    // Construct the shared sign-in and backup scheduler with the session so a missed
    // backup can run even if the user never opens Settings.
    GoogleAuth::instance();
    BackupService::instance();
    WordStore::instance();
    connect(&m_asr, &AsrEngine::cuesReady, this, [this](const QVariantList &cues, bool replace) {
        CueList list;
        for (const QVariant &v : cues) {
            const QVariantMap m = v.toMap();
            Cue c;
            c.startMs = qint64(m.value(QStringLiteral("startMs")).toDouble());
            c.endMs = qint64(m.value(QStringLiteral("endMs")).toDouble());
            c.text = m.value(QStringLiteral("text")).toString();
            if (!c.text.isEmpty())
                list << c;
        }
        if (list.isEmpty())
            return;
        const QString name = tr("Made by LangPlayer");
        if (replace || m_asrExternalIndex < 0 || m_asrExternalIndex >= m_external.size()) {
            const qint64 base = kExternalIdBase + qint64(m_external.size()) * 1000000;
            for (int i = 0; i < list.size(); ++i)
                list[i].id = base + i;
            m_external << ExternalSub{name, list};
            m_asrExternalIndex = m_external.size() - 1;
            selectSubtitle(QStringLiteral("file:%1").arg(m_asrExternalIndex));
        } else {
            ExternalSub &track = m_external[m_asrExternalIndex];
            const qint64 base = kExternalIdBase + qint64(m_asrExternalIndex) * 1000000;
            int added = 0;
            for (Cue &c : list) {
                // Skip near-duplicates from overlapping / re-visited chunks.
                bool dup = false;
                for (const Cue &ex : track.cues) {
                    if (qAbs(ex.startMs - c.startMs) < 400 && ex.text == c.text) {
                        dup = true;
                        break;
                    }
                }
                if (dup)
                    continue;
                c.id = base + track.cues.size();
                const auto at = std::upper_bound(track.cues.begin(), track.cues.end(), c,
                                                 [](const Cue &a, const Cue &b) { return a.startMs < b.startMs; });
                track.cues.insert(at, c);
                ++added;
            }
            if (added == 0)
                return;
            if (m_subKey == QStringLiteral("file:%1").arg(m_asrExternalIndex))
                refreshCues();
            else
                selectSubtitle(QStringLiteral("file:%1").arg(m_asrExternalIndex));
            if (m_translationKey == QStringLiteral("file:%1").arg(m_asrExternalIndex))
                refreshCues();
        }
    });
    connect(&m_asr, &AsrEngine::failed, this, [this](const QString &message) { emit osd(message); });
    connect(&m_asr, &AsrEngine::finished, this, [this] { emit osd(tr("Subtitles ready")); });
}

Session::~Session()
{
    if (m_scanCancel)
        *m_scanCancel = true;
    if (m_scanThread) {
        m_scanThread->wait(5000);
        delete m_scanThread;
        m_scanThread = nullptr;
    }
    if (!m_streamUri.isEmpty())
        StreamRegistry::remove(m_streamUri);
}

void Session::setPlayer(MpvItem *player)
{
    if (m_player == player)
        return;
    if (m_player)
        disconnect(m_player, nullptr, this, nullptr);
    m_player = player;
    m_asr.setPlayer(player);
    if (player) {
        connect(player, &MpvItem::positionChanged, this, [this] { updateTime(m_player->position()); });
        connect(player, &MpvItem::tracksChanged, this, &Session::onTracks);
        connect(player, &MpvItem::audioIdChanged, this, &Session::tracksChanged);
        connect(player, &MpvItem::subTextChanged, this, &Session::onPlayerSubText);
        connect(player, &MpvItem::loadFailed, this, &Session::onLoadFailed);
        connect(player, &MpvItem::fileLoaded, this, [this] {
            m_loaded = true;
            // The entry was recorded when the link/file was opened; recording
            // it again here only moves it to the front. A stream that drops
            // later must not lose its history entry.
            if (m_hasMedia && !m_location.isEmpty()) {
                AppSettings::instance()->addRecent(m_location);
                if (m_plugin)
                    AppSettings::instance()->setRecentSource(m_location, QStringLiteral("plugin:") + m_plugin->id +
                                                                             u'|' + m_plugin->name);
            }
            // Title is only trustworthy for this file once it has loaded (mpv may still
            // report the previous file's title while the new one opens).
            applyMediaTitle(m_player->mediaTitle());
            emit mediaChanged();
        });
        connect(player, &MpvItem::mediaTitleChanged, this, [this] {
            if (m_loaded)
                applyMediaTitle(m_player->mediaTitle());
        });
        connect(player, &MpvItem::volumeChanged, this, [this] {
            if (m_loaded)
                AppSettings::instance()->setVolume(m_player->volume());
        });
    }
    emit playerChanged();
}

// ── Opening and closing ─────────────────────────────────────────────────────

void Session::openUrl(const QUrl &url)
{
    open(url.isLocalFile() ? url.toLocalFile() : url.toString());
}

void Session::openStream(const QString &url, const QString &title, const QString &subtitleUrl,
                         const QString &sourceName)
{
    if (!Plugins::safeStreamUrl(url)) {
        setError(tr("That episode link is not safe to play."));
        return;
    }
    close();
    setError(QString());
    m_location = url;
    m_locationIsUrl = true;
    m_podcast = true;
    m_podcastSource = sourceName.trimmed().left(80);
    m_mediaName = title.trimmed().left(300);
    m_savedTranslationChoice = AppSettings::instance()->translationChoice(m_location);
    m_translationRestoreDone = m_savedTranslationChoice.isEmpty();
    m_hasMedia = true;
    m_loaded = false;
    AppSettings::instance()->addRecent(m_location, m_mediaName);
    if (!sourceName.trimmed().isEmpty())
        AppSettings::instance()->setRecentSource(m_location, sourceName.trimmed().left(80));
    emit mediaChanged();
    emit tracksChanged();
    emit subtitleStatusChanged();
    if (Plugins::safeStreamUrl(subtitleUrl)) {
        QString format = QFileInfo(QUrl(subtitleUrl).path()).suffix().toLower();
        if (format != u"srt" && format != u"ass")
            format = QStringLiteral("vtt");
        queuePluginSubtitles(QJsonArray{QJsonObject{{QStringLiteral("url"), subtitleUrl},
                                                    {QStringLiteral("format"), format},
                                                    {QStringLiteral("language"), AppSettings::instance()->studyLang()},
                                                    {QStringLiteral("label"), tr("Episode subtitles")}}});
    }
    if (m_player)
        m_player->loadFile(url);
}

void Session::open(const QString &input)
{
    const QString text = input.trimmed();
    if (text.isEmpty())
        return;
    close();
    setError(QString());

    const QUrl url = QUrl::fromUserInput(text, QDir::currentPath(), QUrl::AssumeLocalFile);
    if (!url.isValid()) {
        setError(tr("That doesn't look like a file or a link."));
        return;
    }
    const bool local = url.isLocalFile();
    const bool http = url.scheme() == u"http" || url.scheme() == u"https";
    const QString path = local ? url.toLocalFile() : QString();
    if (local && !QFileInfo::exists(path)) {
        // History records what the user opened, even when it cannot play, so
        // they can find and retry it. A bare word typed in the link field is
        // not an opened file, so only record paths that look like one.
        static const QStringList mediaSuffixes = {QStringLiteral("mkv"), QStringLiteral("mp4"),  QStringLiteral("webm"),
                                                  QStringLiteral("mov"), QStringLiteral("m4v"),  QStringLiteral("avi"),
                                                  QStringLiteral("ts"),  QStringLiteral("m2ts"), QStringLiteral("mp3"),
                                                  QStringLiteral("mka"), QStringLiteral("flac"), QStringLiteral("ogg"),
                                                  QStringLiteral("opus")};
        if (text.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive) || text.contains(u'/') ||
            text.contains(u'\\') || mediaSuffixes.contains(QFileInfo(path).suffix().toLower()))
            AppSettings::instance()->addRecent(path);
        setError(tr("File not found: %1").arg(path));
        return;
    }
    const Plugins::Plugin *plugin = local ? nullptr : Plugins::instance()->match(url);
    if (!local && http && !plugin) {
        // A direct media link plays as Web; a video page needs a source plugin.
        const QString suffix = QFileInfo(url.path()).suffix().toLower();
        static const QStringList mediaSuffixes = {QStringLiteral("mkv"), QStringLiteral("mp4"),  QStringLiteral("webm"),
                                                  QStringLiteral("mov"), QStringLiteral("m4v"),  QStringLiteral("avi"),
                                                  QStringLiteral("ts"),  QStringLiteral("m2ts"), QStringLiteral("mp3"),
                                                  QStringLiteral("mka"), QStringLiteral("flac"), QStringLiteral("ogg"),
                                                  QStringLiteral("opus")};
        if (!mediaSuffixes.contains(suffix)) {
            // Recorded before it fails, like every other opened link, so the
            // user can retry it after adding a source plugin.
            AppSettings::instance()->addRecent(url.toString());
            setError(tr("LangPlayer needs an add-on to open this link. Add one in Settings \u2192 Add-ons."));
            return;
        }
    }

    m_location = local ? path : url.toString();
    m_locationIsUrl = !local;
    // The translation track chosen for this video last time, if any. It is
    // matched against the subtitle entries as they become available.
    m_savedTranslationChoice = AppSettings::instance()->translationChoice(m_location);
    m_translationRestoreDone = m_savedTranslationChoice.isEmpty();
    if (local)
        m_mediaName = QFileInfo(path).fileName();
    else
        // A title remembered from last time beats the URL basename ("watch" for YouTube);
        // the real title replaces it as soon as mpv/yt-dlp reports it.
        m_mediaName = AppSettings::instance()->recentLabel(m_location);

    if (plugin) {
        m_plugin = *plugin;
        m_pluginCandidates.clear();
        for (const Plugins::Plugin &candidate :
             Plugins::instance()->providersFor(QStringLiteral("source:") + url.host().toLower()))
            m_pluginCandidates << candidate.id;
        m_hasMedia = true;
        m_loaded = false;
        AppSettings::instance()->addRecent(m_location);
        AppSettings::instance()->setRecentSource(m_location,
                                                 QStringLiteral("plugin:") + plugin->id + u'|' + plugin->name);
        emit mediaChanged();
        emit tracksChanged();
        emit subtitleStatusChanged();
        m_qualityHeight = AppSettings::instance()->defaultQualityHeight();
        emit qualityChanged();
        m_pluginRetries = 0;
        m_pluginLastRetryPosition = -1e9;
        resolveWithPlugin(m_qualityHeight, 0, false);
        return;
    }

    static const QStringList matroskaSuffixes = {QStringLiteral("mkv"), QStringLiteral("mka"), QStringLiteral("mk3d"),
                                                 QStringLiteral("mks"), QStringLiteral("webm")};
    bool matroska = matroskaSuffixes.contains(QFileInfo(local ? path : url.path()).suffix().toLower());
    if (local && !matroska) {
        QFile f(path);
        matroska = f.open(QIODevice::ReadOnly) && f.read(4) == QByteArray("\x1a\x45\xdf\xa3", 4);
    }

    AppSettings *settings = AppSettings::instance();
    QString uri;
    if (settings->streamEngine() && matroska && (local || http)) {
        m_tap = MkvTap::create();
        connect(m_tap.get(), &MkvTap::cuesChanged, this, &Session::onTapCues);
        connect(m_tap.get(), &MkvTap::tracksParsed, this, [this] {
            refreshCues();
            emit tracksChanged();
        });
        m_streamUri = StreamRegistry::add(m_location, !local, m_tap);
        uri = m_streamUri;
        if (settings->prefetchTranscript())
            startScan(m_location, !local);
    } else {
        uri = local ? path : url.toString(QUrl::FullyEncoded);
    }

    m_hasMedia = true;
    m_loaded = false;
    settings->addRecent(m_location);
    emit mediaChanged();
    emit tracksChanged();
    emit subtitleStatusChanged();
    if (m_player)
        m_player->loadFile(uri);
}

void Session::close()
{
    if (m_player && m_hasMedia)
        m_player->stop();
    stopScan();
    if (!m_streamUri.isEmpty())
        StreamRegistry::remove(m_streamUri);
    m_streamUri.clear();
    if (m_tap)
        disconnect(m_tap.get(), nullptr, this, nullptr);
    m_tap.reset();

    m_subTracks.clear();
    m_audioTracks.clear();
    if (!m_qualityHeights.isEmpty() || m_qualityHeight != 0) {
        m_qualityHeights.clear();
        m_qualityHeight = 0;
        emit qualityChanged();
    }
    m_asr.cancel();
    ++m_pluginGeneration;
    m_plugin.reset();
    m_pluginCandidates.clear();
    m_pluginRetries = 0;
    m_pluginRetryPending = false;
    m_pluginPosition = 0;
    m_pluginPaused = false;
    m_pluginAudioUrl.clear();
    m_pluginHeaders.clear();
    m_pluginVideoUrl.clear();
    m_pluginAudios.clear();
    m_pluginAudioIndex = -1;
    m_pluginSubs.clear();
    m_pendingPluginSub = -1;
    m_pluginSubsDownloading.clear();
    if (m_player) {
        m_player->setMpvProperty(QStringLiteral("http-header-fields"), QStringList());
        m_player->setMpvProperty(QStringLiteral("audio-file"), QString());
    }
    ++m_autoCaptionGeneration;
    m_autoCaptionsChecked = false;
    if (m_autoCaptionReply) {
        m_autoCaptionReply->abort();
        m_autoCaptionReply = nullptr;
    }
    m_external.clear();
    m_asrExternalIndex = -1;
    m_liveCues.clear();
    m_translationKey = QStringLiteral("auto");
    m_translationDescriptor.clear();
    m_savedTranslationChoice.clear();
    m_translationRestoreDone = true;
    m_pendingTranslationPlugin = -1;
    m_translationCues.clear();
    m_subKey = QStringLiteral("off");
    m_subSource.clear();
    m_userPicked = false;
    m_cues.clear();
    m_cueModel.setCues({});
    m_cueModel.clearTranslations();
    m_translations.clear();
    m_translatingIds.clear();
    m_translationPrefetchAt = -1;
    m_activeIndex = -1;
    m_transcriptActiveIndex = -1;
    m_activeId = -1;
    m_repeatCueId = -1;
    m_repeatPlays = 0;
    m_timeSeconds = 0;
    m_seekTarget = -1;
    m_activeTranslation.clear();
    m_scanStatus.clear();

    const bool had = m_hasMedia;
    m_hasMedia = false;
    m_loaded = false;
    m_mediaName.clear();
    m_location.clear();
    m_podcast = false;
    m_podcastSource.clear();
    if (had) {
        emit mediaChanged();
        emit tracksChanged();
        emit activeCueChanged();
        emit activeTranslationChanged();
        emit subtitleStatusChanged();
    }
}

void Session::onLoadFailed(const QString &message)
{
    // A plugin stream that drops (expired/refused URL, network hiccup) gets
    // fresh URLs from the plugin and resumes, instead of ending playback.
    if (m_plugin && schedulePluginRetry())
        return;
    const QString detail = m_streamUri.isEmpty() ? QString() : StreamRegistry::lastError(m_streamUri);
    QString reason = detail.isEmpty() ? message : detail;
    if (reason.size() > 300)
        reason = reason.left(297) + QStringLiteral("\u2026");
    if (!m_loaded) {
        const QString name = m_mediaName;
        // History records what the user opened, even when it fails to play:
        // the entry stays so they can see and retry it.
        close();
        setError(tr("Couldn't open %1: %2").arg(name, reason));
    } else {
        setError(reason);
        emit osd(reason);
    }
}

void Session::applyMediaTitle(const QString &title, bool fromPlugin)
{
    const QString clean = title.trimmed();
    if (!m_hasMedia || !m_locationIsUrl || clean.isEmpty() || clean == m_mediaName || clean == m_location)
        return;
    // For plugin links the plugin's title is authoritative; mpv reports the
    // resolved stream URL as its media title, which must not replace it.
    if (m_plugin && !fromPlugin)
        return;
    // mpv falls back to the URL basename when it has no title; that is what we already show.
    if (clean == QUrl(m_location).fileName(QUrl::FullyDecoded))
        return;
    m_mediaName = clean;
    AppSettings::instance()->setRecentTitle(m_location, clean);
    emit mediaChanged();
}

void Session::setError(const QString &text)
{
    if (m_errorText == text)
        return;
    m_errorText = text;
    emit errorTextChanged();
}

// ── Background transcript scan ──────────────────────────────────────────────

void Session::startScan(const QString &location, bool isUrl)
{
    auto cancel = std::make_shared<std::atomic_bool>(false);
    auto result = std::make_shared<std::atomic_int>(int(MkvTap::ScanResult::Failed));
    std::shared_ptr<MkvTap> tap = m_tap;
    m_scanCancel = cancel;
    m_scanThread = QThread::create([tap, cancel, result, location, isUrl] {
        if (isUrl) {
            HttpRandomReader reader{QUrl(location), cancel.get()};
            *result = int(tap->scan(reader, *cancel, false));
        } else {
            FileRandomReader reader(location);
            if (reader.open())
                *result = int(tap->scan(reader, *cancel, true));
        }
    });
    m_scanThread->setObjectName(QStringLiteral("langplayer-scan"));
    QThread *thread = m_scanThread;
    connect(thread, &QThread::finished, this, [this, thread, result] {
        if (thread == m_scanThread) {
            m_scanThread = nullptr;
            setScanStatus(scanResultText(MkvTap::ScanResult(result->load())));
        }
        thread->deleteLater();
    });
    setScanStatus(tr("reading the subtitle list…"));
    thread->start(QThread::LowPriority);
}

void Session::stopScan()
{
    if (m_scanCancel)
        *m_scanCancel = true;
    m_scanCancel.reset();
    // The thread notices the cancel flag within a moment and deletes itself when it finishes.
    m_scanThread = nullptr;
}

void Session::setScanStatus(const QString &text)
{
    m_scanStatus = text;
    emit subtitleStatusChanged();
}

// ── Tracks ──────────────────────────────────────────────────────────────────

void Session::onTracks()
{
    if (!m_player)
        return;
    m_subTracks.clear();
    m_audioTracks.clear();
    for (const QVariant &v : m_player->tracks()) {
        const QVariantMap m = v.toMap();
        Track t;
        t.id = m.value(QStringLiteral("id")).toInt();
        t.type = m.value(QStringLiteral("type")).toString();
        t.srcId = m.value(QStringLiteral("src-id")).toInt();
        t.title = m.value(QStringLiteral("title")).toString();
        t.lang = m.value(QStringLiteral("lang")).toString();
        t.codec = m.value(QStringLiteral("codec")).toString();
        t.isDefault = m.value(QStringLiteral("default")).toBool();
        t.forced = m.value(QStringLiteral("forced")).toBool();
        t.external = m.value(QStringLiteral("external")).toBool();
        t.isText = !isBitmapCodec(t.codec);
        if (t.type == u"sub")
            m_subTracks << t;
        else if (t.type == u"audio")
            m_audioTracks << t;
    }
    autoPickSubtitle();
    refreshCues();
    tryRestoreTranslation();
    refreshCues();
    emit tracksChanged();
}

const Session::Track *Session::findTrack(int id) const
{
    for (const Track &t : m_subTracks) {
        if (t.id == id)
            return &t;
    }
    return nullptr;
}

void Session::autoPickSubtitle()
{
    if (m_userPicked || m_subKey != u"off" || m_subTracks.isEmpty())
        return;
    const QString study = AppSettings::instance()->studyLang();
    auto first = [this](auto pred) -> const Track * {
        for (const Track &t : m_subTracks) {
            if (pred(t))
                return &t;
        }
        return nullptr;
    };
    const Track *pick =
        first([&](const Track &t) { return t.isText && !t.forced && Languages::sameLanguage(t.lang, study); });
    if (!pick)
        pick = first([](const Track &t) { return t.isText && t.isDefault && !t.forced; });
    if (!pick)
        pick = first([](const Track &t) { return t.isText && !t.forced; });
    if (!pick)
        pick = first([](const Track &t) { return t.isText; });
    if (!pick)
        pick =
            first([&](const Track &t) { return !t.forced && (t.isDefault || Languages::sameLanguage(t.lang, study)); });
    if (pick)
        applySubtitle(QStringLiteral("mpv:%1").arg(pick->id), false);
}

QString Session::trackLabel(const Track &t, int ordinal) const
{
    QString label =
        QStringLiteral("%1: %2").arg(ordinal).arg(t.lang.isEmpty() ? tr("Unknown") : Languages::displayName(t.lang));
    // External stream tracks carry the signed stream URL as their title; never show it.
    if (!t.title.isEmpty() && !t.title.contains(QStringLiteral("://")) && !t.title.contains(u'?'))
        label += QStringLiteral(" — ") + t.title;
    if (!t.codec.isEmpty())
        label += QStringLiteral(" (%1)").arg(t.codec);
    if (t.forced)
        label += tr(" [forced]");
    if (t.external)
        label += tr(" [external]");
    return label;
}

QVariantList Session::subtitleOptions() const
{
    // Each entry also says whether it can be used as the translation
    // subtitle (text entries only) and whether it currently is. The chosen
    // translation is matched by descriptor, so the check mark survives
    // track numbers or plugin list order changing under it.
    auto translationActive = [this](const QString &key) {
        return !m_translationDescriptor.isEmpty() && translationDescriptorForKey(key) == m_translationDescriptor;
    };
    QVariantList out;
    out << QVariantMap{{"key", "off"},          {"label", tr("Off")},
                       {"isText", true},        {"active", m_subKey == u"off"},
                       {"canTranslate", false}, {"translationActive", false}};
    for (int i = 0; i < m_subTracks.size(); ++i) {
        const Track &t = m_subTracks[i];
        const QString key = QStringLiteral("mpv:%1").arg(t.id);
        QString label = trackLabel(t, i + 1);
        if (!t.isText)
            label += tr(" — picture");
        out << QVariantMap{{"key", key},
                           {"label", label},
                           {"isText", t.isText},
                           {"active", m_subKey == key},
                           {"canTranslate", t.isText},
                           {"translationActive", t.isText && translationActive(key)}};
    }
    for (int i = 0; i < m_external.size(); ++i) {
        if (m_external[i].pluginIndex >= 0)
            continue; // shown once, in the plugin list below
        const QString key = QStringLiteral("file:%1").arg(i);
        out << QVariantMap{{"key", key},           {"label", tr("File: %1").arg(m_external[i].name)},
                           {"isText", true},       {"active", m_subKey == key},
                           {"canTranslate", true}, {"translationActive", translationActive(key)}};
    }
    for (int i = 0; i < m_pluginSubs.size(); ++i) {
        const QString key = QStringLiteral("plugin:%1").arg(i);
        bool active = m_pendingPluginSub == i;
        if (m_subKey.startsWith(u"file:")) {
            const int idx = m_subKey.mid(5).toInt();
            active = active || (idx < m_external.size() && m_external[idx].pluginIndex == i);
        }
        out << QVariantMap{{"key", key},           {"label", m_pluginSubs[i].label},
                           {"isText", true},       {"active", active},
                           {"canTranslate", true}, {"translationActive", translationActive(key)}};
    }
    return out;
}

QVariantList Session::qualityOptions() const
{
    QVariantList out;
    for (int height : m_qualityHeights)
        out << QVariantMap{{QStringLiteral("height"), height},
                           {QStringLiteral("label"), QStringLiteral("%1p").arg(height)},
                           {QStringLiteral("active"), height == m_qualityHeight}};
    return out;
}

void Session::setQuality(int height)
{
    if (!m_player || m_location.isEmpty() || height == m_qualityHeight || !m_plugin)
        return;
    m_qualityHeight = height;
    emit qualityChanged();
    m_pluginRetries = 0;
    m_pluginLastRetryPosition = -1e9;
    // Re-ask the plugin at the new quality; stream URLs may be short-lived.
    resolveWithPlugin(height, m_player->position(), m_player->paused());
    emit osd(height > 0 ? tr("Quality %1p").arg(height) : tr("Quality Auto"));
}

QVariantList Session::audioOptions() const
{
    QVariantList out;
    if (!m_pluginAudios.isEmpty()) {
        // Plugin audio tracks are separate streams; ids are negative so
        // they cannot collide with mpv track ids (ASR uses 0 = current).
        for (int i = 0; i < m_pluginAudios.size(); ++i)
            out << QVariantMap{{"id", -1 - i}, {"label", m_pluginAudios[i].label}, {"active", i == m_pluginAudioIndex}};
        return out;
    }
    const int current = m_player ? m_player->audioId() : 0;
    for (int i = 0; i < m_audioTracks.size(); ++i) {
        const Track &t = m_audioTracks[i];
        out << QVariantMap{{"id", t.id}, {"label", trackLabel(t, i + 1)}, {"active", t.id == current}};
    }
    return out;
}

QString Session::subtitleLabel() const
{
    if (m_subKey.startsWith(u"file:")) {
        const int idx = m_subKey.mid(5).toInt();
        return idx < m_external.size() ? m_external[idx].name : tr("File");
    }
    if (m_subKey.startsWith(u"mpv:")) {
        const int id = m_subKey.mid(4).toInt();
        for (int i = 0; i < m_subTracks.size(); ++i) {
            if (m_subTracks[i].id == id)
                return trackLabel(m_subTracks[i], i + 1);
        }
    }
    if (m_pendingPluginSub >= 0 && m_pendingPluginSub < m_pluginSubs.size())
        return m_pluginSubs[m_pendingPluginSub].label;
    return tr("Off");
}

void Session::selectSubtitle(const QString &key)
{
    m_userPicked = true;
    if (key.startsWith(u"plugin:")) {
        const int index = key.mid(7).toInt();
        if (index < 0 || index >= m_pluginSubs.size())
            return;
        for (int i = 0; i < m_external.size(); ++i) {
            if (m_external[i].pluginIndex == index) {
                m_pendingPluginSub = -1;
                applySubtitle(QStringLiteral("file:%1").arg(i), true);
                return;
            }
        }
        fetchPluginSubtitle(index);
        return;
    }
    m_pendingPluginSub = -1;
    applySubtitle(key, true);
}

// ── Translation subtitle ("Use as translation") ─────────────────────────────
//
// Automatic translation (the default) translates the study cue. Instead the
// user can pick another subtitle track/language from the subtitle menu to
// show as the translation. That track's cues are shown by their own timing,
// the study subtitle is untouched, and the choice is remembered per video.

QString Session::translationDescriptorForKey(const QString &key) const
{
    QJsonObject descriptor;
    if (key.startsWith(u"plugin:")) {
        const int index = key.mid(7).toInt();
        if (index < 0 || index >= m_pluginSubs.size())
            return {};
        descriptor = {{QStringLiteral("kind"), QStringLiteral("plugin")},
                      {QStringLiteral("language"), m_pluginSubs[index].language},
                      {QStringLiteral("auto"), m_pluginSubs[index].autoGenerated},
                      {QStringLiteral("label"), m_pluginSubs[index].label}};
    } else if (key.startsWith(u"file:")) {
        const int index = key.mid(5).toInt();
        if (index < 0 || index >= m_external.size())
            return {};
        if (m_external[index].pluginIndex >= 0)
            return translationDescriptorForKey(QStringLiteral("plugin:%1").arg(m_external[index].pluginIndex));
        descriptor = {{QStringLiteral("kind"), QStringLiteral("file")},
                      {QStringLiteral("name"), m_external[index].name}};
    } else if (key.startsWith(u"mpv:")) {
        const int id = key.mid(4).toInt();
        for (int i = 0; i < m_subTracks.size(); ++i) {
            const Track &t = m_subTracks[i];
            if (t.id != id)
                continue;
            if (!t.isText)
                return {};
            descriptor = {{QStringLiteral("kind"), QStringLiteral("mpv")},
                          {QStringLiteral("lang"), t.lang},
                          {QStringLiteral("title"), t.title},
                          {QStringLiteral("codec"), t.codec},
                          {QStringLiteral("ordinal"), i}};
            break;
        }
        if (descriptor.isEmpty())
            return {};
    } else {
        return {};
    }
    return QString::fromUtf8(QJsonDocument(descriptor).toJson(QJsonDocument::Compact));
}

QString Session::translationKeyForDescriptor(const QString &descriptor) const
{
    const QJsonObject wanted = QJsonDocument::fromJson(descriptor.toUtf8()).object();
    const QString kind = wanted.value(QStringLiteral("kind")).toString();
    if (kind == u"plugin") {
        const QString language = wanted.value(QStringLiteral("language")).toString();
        const bool autoGenerated = wanted.value(QStringLiteral("auto")).toBool();
        const QString label = wanted.value(QStringLiteral("label")).toString();
        int fallback = -1;
        for (int i = 0; i < m_pluginSubs.size(); ++i) {
            if (m_pluginSubs[i].language != language || m_pluginSubs[i].autoGenerated != autoGenerated)
                continue;
            if (m_pluginSubs[i].label == label)
                return QStringLiteral("plugin:%1").arg(i);
            if (fallback < 0)
                fallback = i;
        }
        return fallback >= 0 ? QStringLiteral("plugin:%1").arg(fallback) : QString();
    }
    if (kind == u"file") {
        const QString name = wanted.value(QStringLiteral("name")).toString();
        for (int i = 0; i < m_external.size(); ++i) {
            if (m_external[i].pluginIndex < 0 && m_external[i].name == name)
                return QStringLiteral("file:%1").arg(i);
        }
        return {};
    }
    if (kind == u"mpv") {
        const QString lang = wanted.value(QStringLiteral("lang")).toString();
        const QString title = wanted.value(QStringLiteral("title")).toString();
        const QString codec = wanted.value(QStringLiteral("codec")).toString();
        const int ordinal = wanted.value(QStringLiteral("ordinal")).toInt(-1);
        QString fallback;
        for (int i = 0; i < m_subTracks.size(); ++i) {
            const Track &t = m_subTracks[i];
            if (!t.isText || t.lang != lang || t.title != title || t.codec != codec)
                continue;
            if (i == ordinal)
                return QStringLiteral("mpv:%1").arg(t.id);
            if (fallback.isEmpty())
                fallback = QStringLiteral("mpv:%1").arg(t.id);
        }
        return fallback;
    }
    return {};
}

QString Session::translationLabel() const
{
    if (m_translationKey == u"auto")
        return tr("Automatic");
    if (m_translationKey.startsWith(u"plugin:")) {
        const int index = m_translationKey.mid(7).toInt();
        if (index >= 0 && index < m_pluginSubs.size())
            return m_pluginSubs[index].label;
    }
    if (m_translationKey.startsWith(u"file:")) {
        const int index = m_translationKey.mid(5).toInt();
        if (index >= 0 && index < m_external.size())
            return m_external[index].name;
    }
    if (m_translationKey.startsWith(u"mpv:")) {
        const int id = m_translationKey.mid(4).toInt();
        for (int i = 0; i < m_subTracks.size(); ++i) {
            if (m_subTracks[i].id == id)
                return trackLabel(m_subTracks[i], i + 1);
        }
    }
    return tr("Automatic");
}

void Session::applyTranslationKey(const QString &key, bool announce)
{
    m_translationKey = key;
    if (!key.startsWith(u"plugin:"))
        m_pendingTranslationPlugin = -1;
    refreshCues();
    if (key == u"auto")
        translateActive(); // automatic translation takes over the text again
    else
        updateTranslationText();
    emit tracksChanged();
    emit subtitleStatusChanged();
    if (announce)
        emit osd(tr("Translation: %1").arg(translationLabel()));
}

void Session::selectTranslation(const QString &key)
{
    // A choice made now wins over the remembered one still being matched.
    m_translationRestoreDone = true;
    if (key == u"auto" || key == u"off") {
        m_translationDescriptor.clear();
        m_savedTranslationChoice.clear();
        if (!m_location.isEmpty())
            AppSettings::instance()->setTranslationChoice(m_location, QString());
        applyTranslationKey(QStringLiteral("auto"), true);
        return;
    }
    const QString descriptor = translationDescriptorForKey(key);
    if (descriptor.isEmpty())
        return; // unknown entry, or image subtitles that cannot be read as text
    m_translationDescriptor = descriptor;
    m_savedTranslationChoice = descriptor;
    if (!m_location.isEmpty())
        AppSettings::instance()->setTranslationChoice(m_location, descriptor);
    if (key.startsWith(u"plugin:")) {
        const int index = key.mid(7).toInt();
        for (int i = 0; i < m_external.size(); ++i) {
            if (m_external[i].pluginIndex == index) {
                applyTranslationKey(QStringLiteral("file:%1").arg(i), true);
                return;
            }
        }
        // Not downloaded yet: show the choice in the menu and fetch it.
        m_translationKey = key;
        m_translationCues.clear();
        refreshCues();
        fetchPluginSubtitle(index, true);
        return;
    }
    applyTranslationKey(key, true);
}

void Session::tryRestoreTranslation()
{
    if (m_translationRestoreDone || m_savedTranslationChoice.isEmpty())
        return;
    const QString key = translationKeyForDescriptor(m_savedTranslationChoice);
    if (key.isEmpty())
        return; // its entry has not appeared yet (tracks, plugin list, or the file itself)
    m_translationRestoreDone = true;
    // The matched entry's own descriptor, so the menu check mark lines up
    // even when matching fell back (renamed label, moved track).
    m_translationDescriptor = translationDescriptorForKey(key);
    if (key.startsWith(u"plugin:")) {
        const int index = key.mid(7).toInt();
        for (int i = 0; i < m_external.size(); ++i) {
            if (m_external[i].pluginIndex == index) {
                applyTranslationKey(QStringLiteral("file:%1").arg(i), false);
                return;
            }
        }
        m_translationKey = key;
        m_translationCues.clear();
        refreshCues();
        fetchPluginSubtitle(index, true);
        return;
    }
    applyTranslationKey(key, false);
}

void Session::refreshTranslationCues()
{
    CueList list;
    if (m_translationKey.startsWith(u"file:")) {
        const int index = m_translationKey.mid(5).toInt();
        if (index >= 0 && index < m_external.size())
            list = m_external[index].cues;
    } else if (m_translationKey.startsWith(u"mpv:")) {
        const int id = m_translationKey.mid(4).toInt();
        if (const Track *t = findTrack(id); t && t->isText) {
            if (m_tap && t->srcId > 0 && !t->external && m_tap->hasTextTrack(t->srcId))
                list = m_tap->cues(t->srcId);
            else
                list = m_liveCues.value(id);
        }
    }
    m_translationCues = list;
}

void Session::syncTranscriptTranslations()
{
    if (m_cues.isEmpty()) {
        m_cueModel.clearTranslations();
        return; // transcript rows are the translation lines themselves
    }
    if (m_translationKey == u"auto") {
        m_cueModel.setTranslations(m_translations);
        return;
    }
    QHash<qint64, QString> mapped;
    // Chosen translation track: show, under each study line, the
    // translation cue(s) overlapping it in time (both lists are sorted).
    int j = 0;
    for (const Cue &cue : m_cues) {
        while (j < m_translationCues.size() && m_translationCues[j].endMs + m_syncOffsetMs <= cue.startMs)
            ++j;
        QStringList parts;
        for (int k = j; k < m_translationCues.size() && m_translationCues[k].startMs + m_syncOffsetMs < cue.endMs;
             ++k) {
            const QString text = m_translationCues[k].text.trimmed();
            if (!text.isEmpty() && (parts.isEmpty() || parts.last() != text))
                parts << text;
        }
        if (!parts.isEmpty())
            mapped.insert(cue.id, parts.join(QStringLiteral("\n")));
    }
    m_cueModel.setTranslations(mapped);
}

void Session::updateTranscriptActive()
{
    int index = m_activeIndex;
    if (m_cues.isEmpty() && !m_translationCues.isEmpty())
        index = Subtitles::findCueAt(m_translationCues, qRound64(m_timeSeconds * 1000) + kLeadMs - m_syncOffsetMs);
    if (index == m_transcriptActiveIndex)
        return;
    m_transcriptActiveIndex = index;
    emit activeCueChanged();
}

void Session::updateTranslationText()
{
    if (m_translationKey == u"auto")
        return; // automatic translation owns the text then
    QString text;
    // A chosen manual track is core: with no translation add-on the
    // Translate switch is hidden, so the track shows on its own. With
    // an add-on installed, the switch still turns it off.
    if (m_translateEnabled || !Plugins::instance()->translationAvailable()) {
        // The chosen track follows its own cue timing, not the study cue's.
        const int index =
            Subtitles::findCueAt(m_translationCues, qRound64(m_timeSeconds * 1000) + kLeadMs - m_syncOffsetMs);
        if (index >= 0)
            text = m_translationCues[index].text;
    }
    if (text != m_activeTranslation) {
        m_activeTranslation = text;
        emit activeTranslationChanged();
    }
}

QString Session::subtitleLoadingLabel() const
{
    if (m_pendingPluginSub >= 0 && m_pendingPluginSub < m_pluginSubs.size())
        return m_pluginSubs[m_pendingPluginSub].label;
    if (m_pendingTranslationPlugin >= 0 && m_pendingTranslationPlugin < m_pluginSubs.size())
        return m_pluginSubs[m_pendingTranslationPlugin].label;
    return {};
}

QString Session::subtitleLoadingText() const
{
    const int index = m_pendingPluginSub >= 0 ? m_pendingPluginSub : m_pendingTranslationPlugin;
    if (index < 0 || index >= m_pluginSubs.size())
        return {};
    return tr("Loading subtitles: %1…").arg(m_pluginSubs[index].label);
}

void Session::fetchPluginSubtitle(int index, bool forTranslation)
{
    if (!m_nam) {
        m_nam = new QNetworkAccessManager(this);
        m_nam->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    }
    // The same track may be wanted as subtitle and translation, or
    // clicked again while it is still downloading: one download serves
    // both, and the loading notice stays up until it finishes.
    if (m_pluginSubsDownloading.contains(index)) {
        if (forTranslation)
            m_pendingTranslationPlugin = index;
        else
            m_pendingPluginSub = index;
        emit tracksChanged();
        emit subtitleStatusChanged();
        return;
    }
    if (forTranslation)
        m_pendingTranslationPlugin = index;
    else
        m_pendingPluginSub = index;
    m_pluginSubsDownloading.insert(index);
    emit tracksChanged();
    emit subtitleStatusChanged();
    const int generation = m_autoCaptionGeneration;
    const QString label = m_pluginSubs[index].label;
    const QString language = m_pluginSubs[index].language;
    const bool autoGenerated = m_pluginSubs[index].autoGenerated;
    const bool impersonate = m_pluginSubs[index].impersonate;
    const bool translated = m_pluginSubs[index].translated;
    const QString url = m_pluginSubs[index].url;
    const QString location = m_location;
    const auto plugin = m_plugin;

    // Each route is tried at most once: the add-on's own downloader
    // and a direct fetch of the track URL (HLS segments included).
    // Kept auto-translated tracks load through that direct playlist;
    // dead tlang-only entries were hidden at resolve time, and
    // LangPlayer does not substitute its own translation for a
    // YouTube translated subtitle (Palash, issue #123).
    auto triedPlugin = std::make_shared<bool>(false);
    auto triedDirect = std::make_shared<bool>(false);
    auto finish = std::make_shared<std::function<void(const QString &)>>();
    auto finishCues = std::make_shared<std::function<void(CueList)>>();
    auto pluginFetch = std::make_shared<std::function<void()>>();
    auto directFetch = std::make_shared<std::function<void()>>();

    auto cleanCues = [](const CueList &cues) {
        // Auto-generated cues overlap; cut each where the next begins.
        CueList cleaned;
        for (int i = 0; i < cues.size(); ++i) {
            Cue cue = cues[i];
            if (i + 1 < cues.size() && cues[i + 1].startMs > cue.startMs && cues[i + 1].startMs < cue.endMs)
                cue.endMs = cues[i + 1].startMs;
            if (!cleaned.isEmpty() && cleaned.last().text == cue.text && cleaned.last().endMs >= cue.startMs) {
                cleaned.last().endMs = std::max(cleaned.last().endMs, cue.endMs);
                continue;
            }
            if (cue.endMs > cue.startMs)
                cleaned << cue;
        }
        return cleaned;
    };

    // Final step once downloaded cues are in hand, or empty when
    // every direct route failed.
    *finishCues = [this, generation, index, label, cleanCues](CueList cues) {
        if (generation != m_autoCaptionGeneration || !m_hasMedia || index >= m_pluginSubs.size())
            return;
        cues = cleanCues(cues);
        m_pluginSubsDownloading.remove(index);
        const bool subtitleWanted = m_pendingPluginSub == index;
        if (subtitleWanted)
            m_pendingPluginSub = -1;
        const bool translationWanted = m_pendingTranslationPlugin == index;
        if (translationWanted)
            m_pendingTranslationPlugin = -1;
        if (cues.isEmpty()) {
            if (!subtitleWanted && !translationWanted) {
                // The user already picked something else; do not warn
                // about a track they no longer want.
                emit tracksChanged();
                emit subtitleStatusChanged();
                return;
            }
            if (translationWanted) {
                // Fall back to automatic rather than a translation that never arrives.
                m_translationKey = QStringLiteral("auto");
                m_translationDescriptor.clear();
                refreshCues();
            }
            emit tracksChanged();
            emit subtitleStatusChanged();
            // Stay up long enough to be seen: the download may have
            // taken half a minute, and a 1.6-second notice is easily
            // missed, which looks like nothing happened (issue #123).
            emit osd(tr("Couldn't load those subtitles. Check your connection and try again."), 6000);
            return;
        }
        // The same language may have been fetched for the study subtitle and
        // the translation at once; keep one copy.
        int externalIndex = -1;
        for (int i = 0; i < m_external.size(); ++i) {
            if (m_external[i].pluginIndex == index)
                externalIndex = i;
        }
        if (externalIndex < 0) {
            const qint64 base = kExternalIdBase + qint64(m_external.size()) * 1000000;
            for (int i = 0; i < cues.size(); ++i)
                cues[i].id = base + i;
            m_external << ExternalSub{label, cues, index};
            externalIndex = m_external.size() - 1;
        }
        // Only switch what the user still wants: picking another track
        // while this one downloaded must not be overridden when it
        // arrives. The cues stay cached either way.
        if (subtitleWanted)
            applySubtitle(QStringLiteral("file:%1").arg(externalIndex), true);
        if (translationWanted)
            applyTranslationKey(QStringLiteral("file:%1").arg(externalIndex), true);
        if (!subtitleWanted && !translationWanted) {
            emit tracksChanged();
            emit subtitleStatusChanged();
        }
    };

    // Runs once subtitle text is in hand (one file, or every segment of
    // an HLS playlist concatenated), or empty when a route failed.
    *finish = [this, generation, index, label, autoGenerated, impersonate, translated, plugin, location, triedPlugin,
               triedDirect, finishCues, pluginFetch, directFetch](const QString &text) {
        if (generation != m_autoCaptionGeneration || !m_hasMedia || index >= m_pluginSubs.size())
            return;
        CueList cues = text.isEmpty() ? CueList() : Subtitles::parse(text, label + QStringLiteral(".srt"));
        if (cues.isEmpty() && !*triedPlugin && plugin && !location.isEmpty()) {
            // Some sites answer a plain app fetch with an empty body
            // (YouTube manual and auto-generated captions do this on
            // some networks: the track is listed, selecting it gave
            // "Couldn't load those subtitles"). The add-on's own
            // downloader can still get the text, so ask it before
            // giving up. Pending state is kept, so the loading notice
            // and the menu check stay on this track.
            (*pluginFetch)();
            return;
        }
        if (cues.isEmpty() && !*triedDirect && autoGenerated && !impersonate && !translated) {
            // The add-on could not download it (for example a community
            // add-on without a subtitle action): a direct fetch is the
            // last resort for an auto-generated track.
            (*directFetch)();
            return;
        }
        (*finishCues)(cues);
    };

    *pluginFetch = [this, language, autoGenerated, translated, location, plugin, triedPlugin, finish] {
        *triedPlugin = true;
        Plugins::instance()->fetchSubtitle(
            *plugin, location, language, autoGenerated,
            [finish](const QString &pluginText, const QString &) { (*finish)(pluginText); }, translated);
    };

    auto get = [this](const QUrl &requestUrl, std::function<void(const QByteArray &, const QUrl &)> done) {
        QNetworkRequest req{requestUrl};
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(20000);
        QNetworkReply *reply = m_nam->get(req);
        connect(reply, &QNetworkReply::finished, this, [reply, done] {
            reply->deleteLater();
            const QByteArray bytes = reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray();
            done(bytes, reply->url());
        });
    };

    *directFetch = [this, generation, url, triedDirect, finish, get] {
        *triedDirect = true;
        get(QUrl(url), [this, generation, finish, get](const QByteArray &bytes, const QUrl &finalUrl) {
            if (generation != m_autoCaptionGeneration)
                return;
            const QString text = bytes.isEmpty() ? QString() : Subtitles::decode(bytes);
            // YouTube auto-generated captions arrive as an HLS playlist, not a
            // subtitle file: fetch every segment and parse them together.
            const QStringList segments = Subtitles::hlsSegmentUrls(text, finalUrl);
            if (segments.isEmpty()) {
                (*finish)(text);
                return;
            }
            if (segments.size() > 200) {
                (*finish)(QString());
                return;
            }
            auto remaining = std::make_shared<int>(segments.size());
            auto parts = std::make_shared<QStringList>(segments.size());
            for (int i = 0; i < segments.size(); ++i) {
                get(QUrl(segments[i]),
                    [this, generation, finish, remaining, parts, i](const QByteArray &segmentBytes, const QUrl &) {
                        if (generation != m_autoCaptionGeneration)
                            return;
                        (*parts)[i] = segmentBytes.isEmpty() ? QString() : Subtitles::decode(segmentBytes);
                        if (--(*remaining) == 0)
                            (*finish)(parts->join(QStringLiteral("\n\n")));
                    });
            }
        });
    };

    if (url.contains(QStringLiteral("hls_timedtext_playlist")) || url.endsWith(QStringLiteral(".m3u8"))) {
        // HLS caption playlist: its segments are served directly in
        // this language, unlike the on-demand translated timedtext
        // download for the same language, which can be refused.
        // Fetch the playlist first; the add-on download remains
        // behind it if the playlist comes back empty.
        (*directFetch)();
        return;
    }
    if ((impersonate || autoGenerated) && plugin) {
        // Known to need the add-on's own downloader; don't waste a
        // direct fetch that can come back empty. Auto-generated tracks
        // go this way even when the video was opened before the add-on
        // update that started flagging them, so an already-open video
        // does not keep the fragile direct route (issue #123).
        (*pluginFetch)();
        return;
    }
    (*directFetch)();
}

void Session::cycleSubtitle()
{
    const QVariantList options = subtitleOptions();
    if (options.isEmpty())
        return;
    int current = 0;
    for (int i = 0; i < options.size(); ++i) {
        // A loaded plugin track's key is "file:N" internally while the
        // menu lists it as "plugin:I"; the option's active flag is the
        // one place that knows both, so cycle from that. Matching only
        // m_subKey made J re-select the first plugin track forever.
        if (options[i].toMap().value("active").toBool() || options[i].toMap().value("key").toString() == m_subKey)
            current = i;
    }
    selectSubtitle(options[(current + 1) % options.size()].toMap().value("key").toString());
}

void Session::applySubtitle(const QString &key, bool announce)
{
    m_subKey = key;
    m_translations.clear();
    m_cueModel.clearTranslations();
    m_activeId = -1;
    m_activeIndex = -1;

    const Track *track = key.startsWith(u"mpv:") ? findTrack(key.mid(4).toInt()) : nullptr;
    if (m_player) {
        if (track)
            m_player->setSubtitleTrack(track->id, !track->isText);
        else
            m_player->setSubtitleTrack(0, false);
        m_player->setSubtitleDelay(track && !track->isText ? m_syncOffsetMs / 1000.0 : 0.0);
    }
    refreshCues();
    emit tracksChanged();
    emit subtitleStatusChanged();
    if (announce)
        emit osd(tr("Subtitles: %1").arg(subtitleLabel()));
}

void Session::selectAudio(int trackId)
{
    if (!m_player)
        return;
    if (trackId < 0 && !m_pluginAudios.isEmpty()) {
        const int index = -1 - trackId;
        if (index < 0 || index >= m_pluginAudios.size() || index == m_pluginAudioIndex)
            return;
        m_pluginAudioIndex = index;
        m_pluginAudioUrl = m_pluginAudios[index].url;
        emit tracksChanged();
        emit osd(tr("Audio: %1").arg(m_pluginAudios[index].label));
        if (!m_pluginVideoUrl.isEmpty()) {
            m_loaded = false;
            QVariantMap loadOptions{
                {QStringLiteral("start"), QString::number(m_player->position(), 'f', 3)},
                {QStringLiteral("pause"), m_player->paused() ? QStringLiteral("yes") : QStringLiteral("no")},
                {QStringLiteral("audio-file"), m_pluginAudioUrl}};
            m_player->loadFile(m_pluginVideoUrl, loadOptions);
        }
        return;
    }
    m_player->setAudioTrack(trackId);
    for (int i = 0; i < m_audioTracks.size(); ++i) {
        if (m_audioTracks[i].id == trackId)
            emit osd(tr("Audio: %1").arg(trackLabel(m_audioTracks[i], i + 1)));
    }
}

void Session::cycleAudio()
{
    if (!m_pluginAudios.isEmpty()) {
        if (m_pluginAudios.size() <= 1) {
            emit osd(tr("Only one audio track"));
            return;
        }
        selectAudio(-1 - (m_pluginAudioIndex + 1) % int(m_pluginAudios.size()));
        return;
    }
    const int n = int(m_audioTracks.size());
    if (n <= 1) {
        emit osd(n ? tr("Only one audio track") : tr("No audio tracks"));
        return;
    }
    const int current = m_player ? m_player->audioId() : 0;
    int idx = 0;
    for (int i = 0; i < n; ++i) {
        if (m_audioTracks[i].id == current)
            idx = i;
    }
    selectAudio(m_audioTracks[(idx + 1) % n].id);
}

bool Session::loadSubtitleFile(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        emit osd(tr("Couldn't read %1").arg(QFileInfo(path).fileName()));
        return false;
    }
    const QString name = QFileInfo(path).fileName();
    return loadSubtitleData(name, Subtitles::decode(file.readAll()));
}

bool Session::loadTranslationFile(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        emit osd(tr("Couldn't read %1").arg(QFileInfo(path).fileName()));
        return false;
    }
    const QString name = QFileInfo(path).fileName();
    return addSubtitleData(name, Subtitles::decode(file.readAll()), true);
}

bool Session::loadSubtitleData(const QString &name, const QString &text)
{
    return addSubtitleData(name, text, false);
}

bool Session::addSubtitleData(const QString &name, const QString &text, bool forTranslation)
{
    CueList cues = Subtitles::parse(text, name);
    if (cues.isEmpty()) {
        emit osd(tr("No subtitles found in %1").arg(name));
        return false;
    }
    const qint64 base = kExternalIdBase + qint64(m_external.size()) * 1000000;
    for (int i = 0; i < cues.size(); ++i)
        cues[i].id = base + i;
    m_external << ExternalSub{name, cues};
    const QString key = QStringLiteral("file:%1").arg(m_external.size() - 1);
    if (forTranslation)
        selectTranslation(key);
    else
        selectSubtitle(key);
    // A remembered translation file for this video can only be matched once
    // the file itself is loaded again.
    tryRestoreTranslation();
    return true;
}

// ── Source plugins ──────────────────────────────────────────────────────────
//
// A plugin turns a link into streams, subtitles, a title and quality choices
// (see plugins.h for the contract). LangPlayer only plays what it returns.

void Session::resolveWithPlugin(int qualityHeight, double position, bool paused)
{
    if (!m_plugin)
        return;
    m_pluginPosition = position;
    m_pluginPaused = paused;
    const int generation = ++m_pluginGeneration;
    emit osd(m_pluginRetries > 0 ? tr("Connection dropped. Trying again\u2026")
                                 : tr("Opening with %1\u2026").arg(m_plugin->name));
    Plugins::instance()->resolve(*m_plugin, m_location, qualityHeight,
                                 [this, generation, position, paused](const QJsonObject &json, const QString &error) {
                                     onPluginResolved(json, error, generation, position, paused);
                                 });
}

bool Session::schedulePluginRetry()
{
    if (!m_plugin || !m_hasMedia || m_pluginRetryPending)
        return false;
    // Resume where playback actually is; before the first load that is the
    // position the stream was asked to start at.
    const double position = (m_loaded && m_player) ? m_player->position() : m_pluginPosition;
    const bool paused = m_player ? m_player->paused() : m_pluginPaused;
    // Playback moved well past the last drop: this is a new incident, so the
    // retry budget starts over. A stream that dies at the same spot every
    // time still stops after the budget instead of looping forever.
    if (position > m_pluginLastRetryPosition + 30.0)
        m_pluginRetries = 0;
    if (m_pluginRetries >= 2)
        return false;
    const int delayMs = m_pluginRetries == 0 ? 1000 : 2500;
    ++m_pluginRetries;
    m_pluginLastRetryPosition = position;
    m_pluginPosition = position;
    m_pluginPaused = paused;
    m_pluginRetryPending = true;
    m_loaded = false;
    emit osd(tr("Connection dropped. Trying again\u2026"));
    const int generation = m_pluginGeneration;
    QTimer::singleShot(delayMs, this, [this, generation] {
        if (generation != m_pluginGeneration || !m_hasMedia || !m_plugin)
            return;
        m_pluginRetryPending = false;
        resolveWithPlugin(m_qualityHeight, m_pluginPosition, m_pluginPaused);
    });
    return true;
}

void Session::onPluginResolved(const QJsonObject &json, const QString &error, int generation, double position,
                               bool paused)
{
    if (generation != m_pluginGeneration || !m_hasMedia)
        return;
    if (!error.isEmpty() || json.isEmpty() || !json.value(QStringLiteral("ok")).toBool(true)) {
        // Structured errorCode / manifest retryClass decide (#230);
        // substring sniffing is only the legacy fallback for add-ons
        // that declare neither.
        const QString code = json.value(QStringLiteral("errorCode")).toString().trimmed().toLower();
        bool retryable;
        if (code == QStringLiteral("permanent") || code == QStringLiteral("not-supported") ||
            code == QStringLiteral("private") || code == QStringLiteral("sign-in-required"))
            retryable = false;
        else if (code == QStringLiteral("transient") || code == QStringLiteral("network"))
            retryable = true;
        else if (m_plugin && m_plugin->retryClass == QStringLiteral("permanent"))
            retryable = false;
        else if (m_plugin && m_plugin->retryClass == QStringLiteral("transient"))
            retryable = true;
        else {
            static const QStringList permanent = {QStringLiteral("install"),    QStringLiteral("not supported"),
                                                  QStringLiteral("private"),    QStringLiteral("sign in"),
                                                  QStringLiteral("age"),        QStringLiteral("removed"),
                                                  QStringLiteral("unavailable")};
            retryable = true;
            for (const QString &word : permanent)
                if (error.contains(word, Qt::CaseInsensitive))
                    retryable = false;
        }
        if (retryable && schedulePluginRetry())
            return;
        // Next source provider for this host (#230), then plain error.
        if (m_plugin) {
            const qsizetype at = m_pluginCandidates.indexOf(m_plugin->id);
            for (qsizetype i = at + 1; i < m_pluginCandidates.size(); ++i) {
                const Plugins::Plugin *next =
                    Plugins::instance()->pluginOfType(QStringLiteral("source"), m_pluginCandidates.at(i));
                if (!next)
                    continue;
                m_plugin = *next;
                m_pluginRetries = 0;
                AppSettings::instance()->setRecentSource(m_location,
                                                         QStringLiteral("plugin:") + next->id + u'|' + next->name);
                resolveWithPlugin(m_qualityHeight, position, paused);
                return;
            }
        }
        const QString name = m_mediaName;
        const QString message = json.value(QStringLiteral("message")).toString().trimmed();
        close();
        setError(!error.isEmpty() ? error : !message.isEmpty() ? message.left(400) : tr("Couldn't open %1").arg(name));
        return;
    }
    applyMediaTitle(json.value(QStringLiteral("title")).toString(), true);

    QList<int> heights;
    for (const QJsonValue &v : json.value(QStringLiteral("qualities")).toArray()) {
        if (heights.size() >= 32)
            break;
        const int height = v.toObject().value(QStringLiteral("height")).toInt();
        if (height > 0 && !heights.contains(height))
            heights << height;
    }
    std::sort(heights.begin(), heights.end(), std::greater<>());
    if (heights != m_qualityHeights) {
        m_qualityHeights = heights;
        emit qualityChanged();
    }

    QString videoUrl;
    QVector<PluginAudio> audios;
    QStringList headers;
    int streamCount = 0;
    for (const QJsonValue &v : json.value(QStringLiteral("streams")).toArray()) {
        if (++streamCount > 64)
            break;
        const QJsonObject stream = v.toObject();
        const QString kind = stream.value(QStringLiteral("kind")).toString();
        const QString url = stream.value(QStringLiteral("url")).toString();
        // Source contract validation (#145): a source add-on may only
        // hand the player plain http/https streams and allowlisted
        // headers; anything else is dropped, never played.
        if (!Plugins::safeStreamUrl(url))
            continue;
        for (const QString &header : Plugins::safeStreamHeaders(stream.value(QStringLiteral("headers")).toObject())) {
            if (!headers.contains(header))
                headers << header;
        }
        if (kind == u"audio") {
            PluginAudio audio;
            audio.url = url;
            audio.language = stream.value(QStringLiteral("language")).toString();
            audio.original = stream.value(QStringLiteral("original")).toBool();
            audio.label = stream.value(QStringLiteral("label")).toString();
            if (audio.label.isEmpty())
                audio.label = audio.language.isEmpty() ? tr("Audio") : Languages::displayName(audio.language);
            audios << audio;
        } else if (videoUrl.isEmpty()) {
            videoUrl = url;
            // Show the height the plugin actually chose (exact, nearest lower,
            // or nearest higher), not just the requested default.
            const int actual = stream.value(QStringLiteral("height")).toInt();
            if (actual > 0 && m_qualityHeight > 0 && actual != m_qualityHeight) {
                m_qualityHeight = actual;
                emit qualityChanged();
            }
        }
    }
    if (videoUrl.isEmpty() && audios.isEmpty()) {
        if (schedulePluginRetry())
            return;
        const QString name = m_mediaName;
        // The opened link stays in history even though it failed.
        close();
        setError(tr("Couldn't open %1").arg(name));
        return;
    }
    // Keep the user's audio language across quality changes/retries;
    // otherwise the original track (plugins return it first).
    int audioIndex = audios.isEmpty() ? -1 : 0;
    if (m_pluginAudioIndex >= 0 && m_pluginAudioIndex < m_pluginAudios.size()) {
        const QString wanted = m_pluginAudios[m_pluginAudioIndex].language;
        const bool wantedOriginal = m_pluginAudios[m_pluginAudioIndex].original;
        for (int i = 0; i < audios.size(); ++i) {
            if (audios[i].language == wanted && audios[i].original == wantedOriginal)
                audioIndex = i;
        }
    }
    QString audioUrl = audioIndex >= 0 ? audios[audioIndex].url : QString();
    if (videoUrl.isEmpty()) {
        videoUrl = audioUrl;
        audioUrl.clear();
        audios.clear();
        audioIndex = -1;
    }
    m_pluginAudios = audios;
    m_pluginAudioIndex = audioIndex;
    m_pluginVideoUrl = videoUrl;

    queuePluginSubtitles(json.value(QStringLiteral("subtitles")).toArray());

    if (!m_player)
        return;
    m_loaded = false;
    m_pluginAudioUrl = audioUrl;
    m_pluginHeaders = headers;
    m_player->setMpvProperty(QStringLiteral("http-header-fields"), headers);
    QVariantMap loadOptions{{QStringLiteral("start"), QString::number(position, 'f', 3)},
                            {QStringLiteral("pause"), paused ? QStringLiteral("yes") : QStringLiteral("no")}};
    // Separate audio must ride in loadfile's option map: setting "audio-file"
    // as a property afterwards silently fails on mpv 0.37 (property
    // unavailable), so no audio track ever appears. The map form carries the
    // URL as its own string, so commas in it are fine.
    if (!audioUrl.isEmpty())
        loadOptions.insert(QStringLiteral("audio-file"), audioUrl);
    m_player->loadFile(videoUrl, loadOptions);
}

namespace {
QString captionBase(QString code)
{
    code = code.trimmed().toLower();
    return code.section(u'-', 0, 0).section(u'_', 0, 0);
}
} // namespace

void Session::queuePluginSubtitles(const QJsonArray &subtitles)
{
    // Store the subtitle choices for the player menu (uploaded,
    // original auto-generated, and translated languages served
    // directly); only the study-language one is downloaded up front,
    // the rest load when chosen. Dead auto-translated entries are
    // hidden by direct metadata only: an auto track whose caption
    // URL names a translation target (tlang) with no HLS caption
    // playlist is the on-demand download YouTube refuses outside
    // its own player. Entries are never probed or downloaded to
    // test whether they are dead (issue #123).
    QVector<PluginSub> subs;
    QVector<PluginSub> hidden;
    for (const QJsonValue &v : subtitles) {
        if (subs.size() + hidden.size() >= 300)
            break;
        const QJsonObject sub = v.toObject();
        const QString url = sub.value(QStringLiteral("url")).toString();
        const QString format = sub.value(QStringLiteral("format")).toString().toLower();
        if (!Plugins::safeStreamUrl(url) || (format != u"srt" && format != u"vtt" && format != u"ass"))
            continue;
        PluginSub entry;
        entry.url = url;
        entry.language = sub.value(QStringLiteral("language")).toString();
        entry.autoGenerated = sub.value(QStringLiteral("auto")).toBool();
        entry.impersonate = sub.value(QStringLiteral("impersonate")).toBool();
        entry.translated = sub.value(QStringLiteral("translated")).toBool();
        entry.sourceLanguage = sub.value(QStringLiteral("sourceLanguage")).toString();
        // Capability flags (#230): an add-on may mark a track
        // loadable:false / direct:true itself. Core's legacy
        // translated-track hiding only applies when the add-on
        // declares hideUndirectTranslated, or declares no subtitle
        // capability at all (old manifests, behaviour unchanged).
        if (sub.contains(QStringLiteral("loadable")) && !sub.value(QStringLiteral("loadable")).toBool()) {
            hidden << entry;
            continue;
        }
        const bool declaredSubtitleCaps =
            m_plugin && (Plugins::hasCapability(*m_plugin, QStringLiteral("hideUndirectTranslated")) ||
                         Plugins::hasCapability(*m_plugin, QStringLiteral("pluginSubtitleDownload")) ||
                         Plugins::hasCapability(*m_plugin, QStringLiteral("directPlaylist")));
        const bool hideUndirect =
            !declaredSubtitleCaps ||
            (m_plugin && Plugins::hasCapability(*m_plugin, QStringLiteral("hideUndirectTranslated")));
        bool tlangOnly = false;
        if (entry.autoGenerated && hideUndirect && !sub.value(QStringLiteral("direct")).toBool()) {
            // Older add-on (or a video opened before it updated): an
            // auto-translated track's caption URL still names the
            // original language and the translation target.
            const QUrlQuery query{QUrl(url)};
            const QString source = query.queryItemValue(QStringLiteral("lang"));
            const QString target = query.queryItemValue(QStringLiteral("tlang"));
            if (!source.isEmpty() && !target.isEmpty() && captionBase(source) != captionBase(target)) {
                entry.translated = true;
                if (entry.sourceLanguage.isEmpty())
                    entry.sourceLanguage = source;
                const bool directPlaylist = url.contains(QStringLiteral("hls_timedtext_playlist")) ||
                                            QUrl(url).path().endsWith(QStringLiteral(".m3u8"), Qt::CaseInsensitive);
                tlangOnly = !directPlaylist;
            }
        }
        entry.label = sub.value(QStringLiteral("label")).toString();
        if (entry.label.isEmpty() || entry.label == entry.language)
            entry.label = Languages::displayName(captionBase(entry.language));
        if (entry.autoGenerated && !entry.label.contains(tr("auto"), Qt::CaseInsensitive))
            entry.label = tr("Automatic (%1)").arg(entry.label);
        if (tlangOnly) {
            hidden << entry;
            continue;
        }
        subs << entry;
    }
    // Uploaded before auto-generated, then by label, for a scannable menu.
    std::stable_sort(subs.begin(), subs.end(), [](const PluginSub &a, const PluginSub &b) {
        if (a.autoGenerated != b.autoGenerated)
            return !a.autoGenerated;
        return a.label.compare(b.label, Qt::CaseInsensitive) < 0;
    });
    bool changed = subs.size() != m_pluginSubs.size() || !hidden.isEmpty();
    if (!changed) {
        for (int i = 0; i < subs.size(); ++i) {
            if (subs[i].label != m_pluginSubs[i].label || subs[i].url != m_pluginSubs[i].url) {
                changed = true;
                break;
            }
        }
    }
    m_pluginSubs = subs;
    if (m_pendingPluginSub >= m_pluginSubs.size())
        m_pendingPluginSub = -1;
    for (ExternalSub &ext : m_external) {
        if (ext.pluginIndex >= m_pluginSubs.size())
            ext.pluginIndex = -1; // cues stay usable as a plain file entry
    }
    if (changed)
        emit tracksChanged();

    // A remembered or pending translation choice that pointed at a
    // now-hidden dead entry falls back cleanly to Automatic instead
    // of a silent broken state.
    auto matchesHidden = [&hidden](const QString &descriptor) {
        const QJsonObject wanted = QJsonDocument::fromJson(descriptor.toUtf8()).object();
        if (wanted.value(QStringLiteral("kind")).toString() != u"plugin")
            return false;
        const QString language = wanted.value(QStringLiteral("language")).toString();
        const bool autoGenerated = wanted.value(QStringLiteral("auto")).toBool();
        for (const PluginSub &entry : hidden) {
            if (entry.language == language && entry.autoGenerated == autoGenerated)
                return true;
        }
        return false;
    };
    auto clearDeadTranslationChoice = [this] {
        m_pendingTranslationPlugin = -1;
        m_translationKey = QStringLiteral("auto");
        m_translationDescriptor.clear();
        m_savedTranslationChoice.clear();
        m_translationRestoreDone = true;
        m_translationCues.clear();
        if (!m_location.isEmpty())
            AppSettings::instance()->setTranslationChoice(m_location, QString());
        refreshCues();
        emit tracksChanged();
        emit subtitleStatusChanged();
    };
    if (!m_translationDescriptor.isEmpty() && translationKeyForDescriptor(m_translationDescriptor).isEmpty() &&
        matchesHidden(m_translationDescriptor)) {
        clearDeadTranslationChoice();
    } else if (!m_savedTranslationChoice.isEmpty() && translationKeyForDescriptor(m_savedTranslationChoice).isEmpty() &&
               matchesHidden(m_savedTranslationChoice)) {
        clearDeadTranslationChoice();
    }

    // The plugin list can be replaced (quality change, retry) with the
    // entries in a new order; keep a pending translation choice pointing at
    // the same language, and match a remembered choice now that the
    // languages are known.
    if (m_pendingTranslationPlugin >= 0 && !m_translationDescriptor.isEmpty()) {
        const QString key = translationKeyForDescriptor(m_translationDescriptor);
        if (key.startsWith(u"plugin:") && key != m_translationKey) {
            m_translationKey = key;
            m_pendingTranslationPlugin = key.mid(7).toInt();
        }
    }
    tryRestoreTranslation();
    if (subs.isEmpty() || m_userPicked)
        return;
    for (const ExternalSub &ext : m_external) {
        if (ext.pluginIndex >= 0)
            return; // already showing a plugin subtitle
    }
    const QString study = AppSettings::instance()->studyLang();
    int pick = -1;
    for (int i = 0; i < subs.size(); ++i) {
        if (Languages::sameLanguage(subs[i].language, study) || captionBase(subs[i].language) == captionBase(study)) {
            pick = i;
            break; // uploaded sorts before auto-generated
        }
    }
    if (pick >= 0)
        fetchPluginSubtitle(pick);
}

// ── Cues ────────────────────────────────────────────────────────────────────

void Session::refreshCues()
{
    CueList list;
    QString source;
    if (m_subKey.startsWith(u"file:")) {
        const int idx = m_subKey.mid(5).toInt();
        if (idx < m_external.size())
            list = m_external[idx].cues;
        source = QStringLiteral("file");
    } else if (m_subKey.startsWith(u"mpv:")) {
        const int id = m_subKey.mid(4).toInt();
        if (const Track *t = findTrack(id)) {
            if (!t->isText) {
                source = QStringLiteral("bitmap");
            } else if (m_tap && t->srcId > 0 && !t->external && m_tap->hasTextTrack(t->srcId)) {
                list = m_tap->cues(t->srcId);
                source = QStringLiteral("tap");
            } else {
                list = m_liveCues.value(id);
                source = QStringLiteral("live");
            }
        }
    }
    const bool sourceChanged = source != m_subSource;
    m_cues = list;
    m_subSource = source;
    refreshTranslationCues();
    // No study subtitle (e.g. a direct link where only a translation track
    // was picked): the transcript shows the translation lines themselves
    // instead of staying empty.
    m_cueModel.setCues(list.isEmpty() ? m_translationCues : list);
    syncTranscriptTranslations();
    updateTranslationText();

    const int idx = Subtitles::findCueAt(m_cues, qint64(nowMs()) + kLeadMs - m_syncOffsetMs);
    const qint64 id = idx >= 0 ? m_cues[idx].id : -1;
    m_activeIndex = idx;
    if (id != m_activeId) {
        m_activeId = id;
        m_repeatCueId = id;
        m_repeatPlays = id >= 0 ? 1 : 0;
        translateActive();
    }
    updateTranscriptActive();
    emit activeCueChanged();
    emit subtitleStatusChanged();
    if (sourceChanged)
        emit tracksChanged();
}

void Session::onTapCues(const QList<int> &tracks)
{
    if (m_subKey.startsWith(u"mpv:")) {
        const Track *t = findTrack(m_subKey.mid(4).toInt());
        if (t && tracks.contains(t->srcId))
            refreshCues();
    }
    if (m_translationKey.startsWith(u"mpv:")) {
        const Track *t = findTrack(m_translationKey.mid(4).toInt());
        if (t && tracks.contains(t->srcId))
            refreshCues();
    }
}

void Session::onPlayerSubText()
{
    if (!m_player || m_subSource != u"live")
        return;
    // sub-text, sub-start and sub-end arrive as separate events; read them once all have landed.
    QTimer::singleShot(0, this, [this] {
        if (!m_player || m_subSource != u"live" || !m_subKey.startsWith(u"mpv:"))
            return;
        const int id = m_subKey.mid(4).toInt();
        if (m_player->subId() != id)
            return;
        const QString text = Subtitles::cleanText(m_player->subText(), false);
        if (text.isEmpty())
            return;
        Cue cue;
        cue.startMs = qRound64(m_player->subStart() * 1000);
        cue.endMs = std::max(cue.startMs + 400, qRound64(m_player->subEnd() * 1000));
        cue.text = text;
        CueList &list = m_liveCues[id];
        for (const Cue &c : std::as_const(list)) {
            if (c.text == text && std::abs(c.startMs - cue.startMs) < 100)
                return;
        }
        cue.id = 2 * kExternalIdBase + id * 1000000LL + list.size();
        const auto at = std::upper_bound(list.begin(), list.end(), cue,
                                         [](const Cue &a, const Cue &b) { return a.startMs < b.startMs; });
        list.insert(at, cue);
        refreshCues();
    });
}

void Session::updateTime(double seconds)
{
    if (m_seekTarget >= 0) {
        if (std::abs(seconds - m_seekTarget) > 0.5 && m_seekClock.elapsed() < 2000)
            return;
        m_seekTarget = -1;
    }
    m_timeSeconds = seconds;
    updateActive(Subtitles::findCueAt(m_cues, qRound64(seconds * 1000) + kLeadMs - m_syncOffsetMs));
    updateTranslationText();
    updateTranscriptActive();
}

void Session::updateActive(int index)
{
    const qint64 id = index >= 0 && index < m_cues.size() ? m_cues[index].id : -1;
    if (id == m_activeId) {
        if (index != m_activeIndex) {
            m_activeIndex = index;
            emit activeCueChanged();
        }
        return;
    }
    // Auto repeat: when the cue on screen ends naturally, play it again
    // until it has played the chosen number of times, then continue. A
    // manual jump (seek bar, A/S/D, transcript click) does not count as the
    // cue ending: those set the active cue themselves, land far from the
    // cue's end, or move backwards. Paused playback (hover, dictionary,
    // Space) never triggers a replay.
    if (m_autoRepeat && (!m_player || !m_player->paused()) && m_activeIndex >= 0 && m_activeIndex < m_cues.size() &&
        m_cues[m_activeIndex].id == m_activeId && (index < 0 || index > m_activeIndex)) {
        const Cue previous = m_cues[m_activeIndex];
        const double endSeconds = (previous.endMs + m_syncOffsetMs) / 1000.0;
        if (m_timeSeconds >= endSeconds - 0.2 && m_timeSeconds <= endSeconds + 2.5) {
            if (m_repeatCueId != previous.id) {
                m_repeatCueId = previous.id;
                m_repeatPlays = 1;
            }
            const int limit = AppSettings::instance()->autoRepeatCount();
            if (limit == 0 || m_repeatPlays < limit) {
                ++m_repeatPlays;
                seekToCue(m_activeIndex, true);
                return;
            }
            // Played enough times: fall through and continue to the next cue.
        }
    }
    m_activeIndex = index;
    m_activeId = id;
    m_repeatCueId = id;
    m_repeatPlays = id >= 0 ? 1 : 0;
    emit activeCueChanged();
    translateActive();
}

QString Session::activeText() const
{
    return m_activeIndex >= 0 && m_activeIndex < m_cues.size() ? m_cues[m_activeIndex].text : QString();
}

void Session::translateActive()
{
    if (m_translationKey != u"auto") {
        updateTranslationText();
        return;
    }
    if (!m_translateEnabled || !Plugins::instance()->translationAvailable() || m_activeIndex < 0 ||
        m_activeIndex >= m_cues.size()) {
        if (!m_activeTranslation.isEmpty()) {
            m_activeTranslation.clear();
            emit activeTranslationChanged();
        }
        return;
    }
    const Cue cue = m_cues[m_activeIndex];
    if (const auto it = m_translations.constFind(cue.id); it != m_translations.cend()) {
        m_activeTranslation = *it;
        emit activeTranslationChanged();
    } else {
        m_activeTranslation = QStringLiteral("…");
        emit activeTranslationChanged();
    }

    requestNextTranslationBatch();
}

void Session::requestNextTranslationBatch()
{
    if (m_translationKey != u"auto" || !m_translateEnabled || !Plugins::instance()->translationAvailable() ||
        m_activeIndex < 0 || m_activeIndex >= m_cues.size())
        return;
    // Only one in-flight batch.
    if (!m_translatingIds.isEmpty())
        return;

    constexpr int kBatchSize = 10;
    constexpr int kPrefetchEvery = 8;

    // Seeked backward past the prefetch anchor — allow a fresh batch.
    if (m_translationPrefetchAt >= 0 && m_activeIndex < m_translationPrefetchAt)
        m_translationPrefetchAt = -1;

    // First batch immediately; later batches only after the playhead advanced 5 cues.
    if (m_translationPrefetchAt >= 0 && m_activeIndex < m_translationPrefetchAt + kPrefetchEvery)
        return;

    QStringList texts;
    QList<qint64> ids;
    for (int i = m_activeIndex; i < m_cues.size() && texts.size() < kBatchSize; ++i) {
        const Cue &c = m_cues[i];
        if (m_translations.contains(c.id) || c.text.trimmed().isEmpty())
            continue;
        texts << c.text;
        ids << c.id;
    }
    if (texts.isEmpty())
        return;

    m_translationPrefetchAt = m_activeIndex;
    for (qint64 id : ids)
        m_translatingIds.insert(id);

    AppSettings *s = AppSettings::instance();
    const qint64 activeId = m_activeId;
    // Apply each line as it arrives (#175): the transcript row and, when
    // it is the line on screen, the active translation update per line
    // instead of after the whole lookahead batch.
    const auto apply = [this, ids](const QStringList &results) {
        for (int i = 0; i < ids.size() && i < results.size(); ++i) {
            if (results[i].isEmpty() || m_translations.value(ids[i]) == results[i])
                continue;
            m_translations.insert(ids[i], results[i]);
            m_cueModel.setTranslation(ids[i], results[i]);
            if (m_translationKey == u"auto" && m_translateEnabled && ids[i] == m_activeId) {
                m_activeTranslation = results[i];
                emit activeTranslationChanged();
            }
        }
    };
    m_translation.translateMany(
        texts, s->studyLang(), s->nativeLang(), this,
        [this, ids, activeId, apply](const QStringList &results, const QString &error) {
            for (qint64 id : ids)
                m_translatingIds.remove(id);
            apply(results);
            if (m_translationKey == u"auto" && m_translateEnabled && m_activeId == activeId &&
                !m_translations.contains(activeId) && !error.isEmpty()) {
                m_activeTranslation = error;
                emit activeTranslationChanged();
            }
            // If playhead already moved 5+ during this batch, enqueue the next 10.
            if (m_translateEnabled)
                requestNextTranslationBatch();
        },
        [apply](const QStringList &results, const QString &) { apply(results); });
}

void Session::retranslate()
{
    if (m_translationKey != u"auto") {
        updateTranslationText();
        return;
    }
    m_translations.clear();
    m_translatingIds.clear();
    m_translationPrefetchAt = -1;
    m_cueModel.clearTranslations();
    translateActive();
}

void Session::setTranslateEnabled(bool on)
{
    if (m_translateEnabled == on)
        return;
    m_translateEnabled = on;
    emit translateEnabledChanged();
    translateActive();
}

void Session::setAutoRepeat(bool on)
{
    if (m_autoRepeat == on)
        return;
    m_autoRepeat = on;
    // The play in progress is the first of the count when Auto is switched on.
    m_repeatCueId = m_activeId;
    m_repeatPlays = m_activeId >= 0 ? 1 : 0;
    emit autoRepeatChanged();
}

void Session::setSyncOffsetMs(int ms)
{
    if (m_syncOffsetMs == ms)
        return;
    m_syncOffsetMs = ms;
    const Track *track = m_subKey.startsWith(u"mpv:") ? findTrack(m_subKey.mid(4).toInt()) : nullptr;
    if (m_player && track && !track->isText)
        m_player->setSubtitleDelay(ms / 1000.0);
    emit syncOffsetMsChanged();
    updateTime(m_timeSeconds);
}

void Session::adjustSync(int deltaMs)
{
    setSyncOffsetMs(m_syncOffsetMs + deltaMs);
    emit osd(tr("Subtitles moved by %1 s").arg(QString::number(m_syncOffsetMs / 1000.0, 'f', 1)));
}

// ── Navigation ──────────────────────────────────────────────────────────────

double Session::nowMs() const
{
    return m_timeSeconds * 1000.0;
}

void Session::seekMedia(double seconds, bool play)
{
    if (m_player) {
        m_player->seekTo(seconds, true);
        if (play)
            m_player->setPaused(false);
    }
    emit seekRequested(seconds);
}

void Session::seekToCue(int index)
{
    seekToCue(index, false);
}

void Session::seekToCue(int index, bool preserveRepeatCount)
{
    // Transcript rows are the study cues, or the translation cues when no
    // study subtitle is showing.
    const CueList &list = m_cues.isEmpty() ? m_translationCues : m_cues;
    if (index < 0 || index >= list.size())
        return;
    const Cue cue = list[index];
    if (!preserveRepeatCount) {
        // A manual jump starts this cue's Auto count again.
        m_repeatCueId = cue.id;
        m_repeatPlays = 1;
    }
    // Jumping elsewhere must not count as the current cue ending.
    if (!m_cues.isEmpty() && cue.id != m_activeId) {
        m_activeIndex = index;
        m_activeId = cue.id;
        emit activeCueChanged();
        translateActive();
    }
    m_timeSeconds = (cue.startMs + m_syncOffsetMs) / 1000.0;
    if (m_player) {
        m_seekTarget = m_timeSeconds;
        m_seekClock.start();
    }
    seekMedia(m_timeSeconds, true);
    updateTranslationText();
    updateTranscriptActive();
}

void Session::stepSubtitle(int delta)
{
    if (m_cues.isEmpty()) {
        emit osd(tr("No subtitles"));
        return;
    }
    const int last = int(m_cues.size()) - 1;
    if (m_activeIndex >= 0) {
        seekToCue(std::clamp(m_activeIndex + delta, 0, last));
        return;
    }
    const double t = nowMs() - m_syncOffsetMs;
    int next = -1;
    for (int i = 0; i <= last; ++i) {
        if (m_cues[i].startMs > t) {
            next = i;
            break;
        }
    }
    if (delta > 0)
        seekToCue(next >= 0 ? next : last);
    else
        seekToCue(next > 0 ? next - 1 : (next < 0 ? last : 0));
}

void Session::repeatSubtitle()
{
    if (m_activeIndex >= 0)
        seekToCue(m_activeIndex);
    else
        stepSubtitle(-1);
}

QVariantList Session::cuesBetween(double fromMs, double toMs) const
{
    QVariantList out;
    const double from = fromMs - m_syncOffsetMs;
    const double to = toMs - m_syncOffsetMs;
    const auto begin = std::lower_bound(m_cues.cbegin(), m_cues.cend(), from - 60000,
                                        [](const Cue &c, double t) { return c.startMs < t; });
    for (auto it = begin; it != m_cues.cend() && it->startMs <= to; ++it) {
        if (it->endMs < from)
            continue;
        out << QVariantMap{{"index", int(it - m_cues.cbegin())},
                           {"startMs", double(it->startMs + m_syncOffsetMs)},
                           {"endMs", double(it->endMs + m_syncOffsetMs)}};
    }
    return out;
}

int Session::cueIndexAt(double mediaMs) const
{
    return Subtitles::findCueAt(m_cues, qRound64(mediaMs) - m_syncOffsetMs);
}

QString Session::wordHtml(const QString &text, int hoveredIndex, const QColor &color) const
{
    return Subtitles::wordHtml(text, hoveredIndex, QStringLiteral("rgba(128,128,128,0.35)"),
                               color.name(QColor::HexRgb));
}

QString Session::wordAt(const QString &text, int index) const
{
    return Subtitles::wordAt(text, index);
}

void Session::lookupWord(const QString &word, int cueIndex)
{
    if (word.trimmed().isEmpty())
        return;
    if (cueIndex < 0 || cueIndex >= m_cues.size())
        cueIndex = m_activeIndex;
    QStringList texts;
    texts.reserve(m_cues.size());
    for (const Cue &cue : m_cues)
        texts << cue.text;
    m_contextLines = ContextPrompt::contextWindow(texts, cueIndex);
    m_contextCue = cueIndex;
    emit contextLinesChanged();
    if (!m_dictionaryOpen) {
        m_dictionaryOpen = true;
        emit dictionaryOpenChanged();
    }
    if (m_player && !m_player->paused()) {
        m_player->setPaused(true);
        emit osd(tr("Paused \u00b7 press Space to resume"));
    }
    AppSettings *s = AppSettings::instance();
    // Clear the previous word's saved id first (#168): an immediate
    // offline/cached answer emits changed() synchronously, and
    // rememberSavedDetails() must not write this word's details onto
    // the previously saved word.
    m_savedId = -1;
    if (m_wordSaved) {
        m_wordSaved = false;
        emit wordSavedChanged();
    }
    m_lookup.lookup(word, s->studyLang(), s->nativeLang());
    if (Plugins::instance()->contextAvailable())
        m_context.explain(word, m_contextLines, s->studyLang(), s->nativeLang());
    else
        m_context.clear();
    m_savedId = WordStore::instance()->findId(word, m_contextLines);
    const bool saved = m_savedId >= 0;
    if (m_wordSaved != saved) {
        m_wordSaved = saved;
        emit wordSavedChanged();
    }
    if (saved)
        rememberSavedDetails();
}

void Session::closeDictionary()
{
    if (!m_dictionaryOpen)
        return;
    m_dictionaryOpen = false;
    emit dictionaryOpenChanged();
}

void Session::saveCurrentWord()
{
    const QString word = m_lookup.word();
    if (word.trimmed().isEmpty())
        return;
    m_savedId = WordStore::instance()->save(word, m_contextLines, m_lookup.definitionText(), m_context.text(),
                                            m_lookup.translation(), m_lookup.phonetic(),
                                            AppSettings::instance()->studyLang(), m_lookup.source());
    if (m_savedId < 0)
        return;
    if (!m_wordSaved) {
        m_wordSaved = true;
        emit wordSavedChanged();
    }
}

void Session::rememberSavedDetails()
{
    if (!m_wordSaved || m_savedId < 0)
        return;
    WordStore::instance()->updateDetails(m_savedId, m_lookup.definitionText(), m_context.text(), m_lookup.translation(),
                                         m_lookup.phonetic(), m_lookup.source());
}

void Session::generateSubtitlesLocal(int audioTrackId)
{
    if (!m_hasMedia) {
        emit osd(tr("Open a video first"));
        return;
    }
    QString path = m_location;
    if (path.startsWith(QStringLiteral("file:")))
        path = QUrl(path).toLocalFile();
    const QUrl locUrl = QUrl::fromUserInput(m_location);
    const bool streaming = !m_pluginAudioUrl.isEmpty() || locUrl.scheme() == u"http" || locUrl.scheme() == u"https";
    // A source plugin's separate audio stream is what ASR should decode;
    // m_location is only the page link. Otherwise prefer lpstream:// so ASR
    // uses the same HTTP Range path as the main player.
    if (audioTrackId < 0 && !m_pluginAudios.isEmpty()) {
        // Plugin (e.g. YouTube) audio tracks are separate streams with
        // negative ids; decode the chosen stream, not the page link.
        const int index = -1 - audioTrackId;
        if (index >= 0 && index < m_pluginAudios.size())
            path = m_pluginAudios[index].url;
        else if (!m_pluginAudioUrl.isEmpty())
            path = m_pluginAudioUrl;
    } else if (!m_pluginAudioUrl.isEmpty())
        path = m_pluginAudioUrl;
    else if (!m_streamUri.isEmpty())
        path = m_streamUri;
    else if (!streaming && !path.isEmpty())
        path = QFileInfo(path).absoluteFilePath();
    // Start at playhead so we only chase what the user is watching / caching.
    double start = m_player ? m_player->position() : m_timeSeconds;
    if (!streaming && start < 15.0)
        start = 0;
    const double duration = m_player ? m_player->duration() : 0;
    int aid = audioTrackId;
    if (aid < 0)
        aid = 0; // separate plugin audio stream: its only track is auto
    else if (aid == 0 && m_player && m_pluginAudios.isEmpty())
        aid = m_player->audioId();
    m_asrExternalIndex = -1;
    AppSettings *s = AppSettings::instance();
    m_asr.generate(path, start, duration, s->studyLang(), aid, streaming, m_pluginHeaders);
    emit osd(streaming ? tr("Making subtitles from the video. Keep the video playing…") : tr("Making subtitles…"));
}

QString Session::formatTime(double seconds) const
{
    return Subtitles::formatMs(qint64(seconds * 1000));
}

QString Session::subtitleStatus() const
{
    if (!m_hasMedia)
        return {};
    const QString loading = subtitleLoadingText();
    if (!loading.isEmpty())
        return loading;
    if (m_subKey == u"off") {
        if (m_subTracks.isEmpty() && m_external.isEmpty())
            return m_loaded ? tr("No subtitles in this file — load one from the subtitle menu (J cycles)") : QString();
        return tr("Subtitles off");
    }
    QString status = subtitleLabel();
    if (m_subSource == u"bitmap")
        return status + tr(" • picture subtitles");
    const QString separator = QStringLiteral(" • ");
    status += separator + tr("Lines: %n", "", int(m_cues.size()));
    if (m_subSource == u"live")
        status += separator + tr("collected as they play");
    else if (m_subSource == u"tap" && !m_scanStatus.isEmpty())
        status += separator + m_scanStatus;
    return status;
}

void Session::setCuesForTesting(const CueList &cues, const QString &location)
{
    m_hasMedia = true;
    m_loaded = true;
    m_location = location;
    m_savedTranslationChoice = location.isEmpty() ? QString() : AppSettings::instance()->translationChoice(location);
    m_translationRestoreDone = m_savedTranslationChoice.isEmpty();
    m_external = {ExternalSub{QStringLiteral("test.srt"), cues}};
    m_subKey = QStringLiteral("file:0");
    refreshCues();
    tryRestoreTranslation();
    emit mediaChanged();
    emit tracksChanged();
    emit subtitleStatusChanged();
}

void Session::setPluginSubtitlesForTesting(const Plugins::Plugin &plugin, const QJsonArray &subtitles,
                                           const QString &location)
{
    m_hasMedia = true;
    m_loaded = true;
    m_location = location;
    m_plugin = plugin;
    m_external.clear();
    m_subKey = QStringLiteral("off");
    m_translationKey = QStringLiteral("auto");
    m_translationDescriptor.clear();
    m_pendingPluginSub = -1;
    m_pendingTranslationPlugin = -1;
    m_savedTranslationChoice = location.isEmpty() ? QString() : AppSettings::instance()->translationChoice(location);
    m_translationRestoreDone = m_savedTranslationChoice.isEmpty();
    queuePluginSubtitles(subtitles);
    refreshCues();
    emit mediaChanged();
    emit tracksChanged();
    emit subtitleStatusChanged();
}
