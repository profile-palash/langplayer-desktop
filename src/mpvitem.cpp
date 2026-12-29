#include "mpvitem.h"

#include "appsettings.h"
#include "mpvnode.h"
#include "streamregistry.h"

#include <QGuiApplication>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QPointer>
#include <QQuickOpenGLUtils>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QtGui/qguiapplication_platform.h>

#include <mpv/client.h>
#include <mpv/render_gl.h>
#include <mpv/stream_cb.h>

#include <cstdio>
#include <utility>
#include <vector>

namespace {

enum Prop : uint64_t {
    TimePos = 1,
    Duration,
    Pause,
    Volume,
    Mute,
    Speed,
    TrackList,
    Aid,
    Sid,
    PausedForCache,
    Seeking,
    CacheState,
    IdleActive,
    MediaTitle,
    HwdecCurrent,
    SubText,
    SubStart,
    SubEnd,
    VideoAspect,
};

void *getProcAddress(void *, const char *name)
{
    QOpenGLContext *ctx = QOpenGLContext::currentContext();
    return ctx ? reinterpret_cast<void *>(ctx->getProcAddress(QByteArray(name))) : nullptr;
}

double asDouble(const mpv_event_property *p, double fallback = 0)
{
    return p->format == MPV_FORMAT_DOUBLE ? *static_cast<double *>(p->data) : fallback;
}

bool asFlag(const mpv_event_property *p)
{
    return p->format == MPV_FORMAT_FLAG && *static_cast<int *>(p->data);
}

QString asString(const mpv_event_property *p)
{
    return p->format == MPV_FORMAT_STRING ? QString::fromUtf8(*static_cast<char **>(p->data)) : QString();
}

int asTrackId(const mpv_event_property *p)
{
    return p->format == MPV_FORMAT_INT64 ? int(*static_cast<int64_t *>(p->data)) : 0;
}

} // namespace

// mpv calls back from its own threads. The relay lives on the GUI thread and outlives the item
// for as long as mpv or the renderer can still call it, so a callback never touches a deleted item.
class MpvRelay : public QObject
{
public:
    QPointer<MpvItem> item;

    static void wakeup(void *self)
    {
        auto *relay = static_cast<MpvRelay *>(self);
        QMetaObject::invokeMethod(
            relay,
            [relay] {
                if (relay->item)
                    relay->item->processEvents();
            },
            Qt::QueuedConnection);
    }

    static void frameReady(void *self)
    {
        auto *relay = static_cast<MpvRelay *>(self);
        QMetaObject::invokeMethod(
            relay,
            [relay] {
                if (relay->item)
                    relay->item->update();
            },
            Qt::QueuedConnection);
    }

    void renderContextReady()
    {
        QMetaObject::invokeMethod(
            this,
            [this] {
                if (item)
                    item->renderContextReady();
            },
            Qt::QueuedConnection);
    }
};

class MpvRenderer : public QQuickFramebufferObject::Renderer
{
public:
    MpvRenderer(std::shared_ptr<mpv_handle> mpv, std::shared_ptr<MpvRelay> relay)
        : m_mpv(std::move(mpv))
        , m_relay(std::move(relay))
    {}

    ~MpvRenderer() override
    {
        // The render context must go before the mpv core; m_mpv is released after this.
        if (m_ctx)
            mpv_render_context_free(m_ctx);
    }

    QOpenGLFramebufferObject *createFramebufferObject(const QSize &size) override
    {
        if (!m_initialized) {
            m_initialized = true;
            initialize();
            m_relay->renderContextReady();
        }
        return new QOpenGLFramebufferObject(size);
    }

    void render() override
    {
        if (!m_ctx)
            return;
        QOpenGLFramebufferObject *fbo = framebufferObject();
        mpv_opengl_fbo target{int(fbo->handle()), fbo->width(), fbo->height(), 0};
        int flipY = 0;
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_OPENGL_FBO, &target},
            {MPV_RENDER_PARAM_FLIP_Y, &flipY},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        mpv_render_context_render(m_ctx, params);
        QQuickOpenGLUtils::resetOpenGLState();
    }

private:
    void initialize()
    {
        mpv_opengl_init_params gl{getProcAddress, nullptr};
        std::vector<mpv_render_param> params{
            {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
            {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl},
        };
        // Hardware decoding interop (VAAPI and friends) needs the windowing system's display.
#if QT_CONFIG(xcb)
        if (auto *x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
            params.push_back({MPV_RENDER_PARAM_X11_DISPLAY, x11->display()});
#endif
#if QT_CONFIG(wayland)
        if (auto *wl = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
            params.push_back({MPV_RENDER_PARAM_WL_DISPLAY, wl->display()});
#endif
        params.push_back({MPV_RENDER_PARAM_INVALID, nullptr});

        if (mpv_render_context_create(&m_ctx, m_mpv.get(), params.data()) < 0) {
            qWarning("mpv: could not create the OpenGL render context");
            m_ctx = nullptr;
            return;
        }
        mpv_render_context_set_update_callback(m_ctx, &MpvRelay::frameReady, m_relay.get());
    }

    std::shared_ptr<mpv_handle> m_mpv;
    std::shared_ptr<MpvRelay> m_relay;
    mpv_render_context *m_ctx = nullptr;
    bool m_initialized = false;
};

MpvItem::MpvItem(QQuickItem *parent)
    : QQuickFramebufferObject(parent)
    , m_relay(std::make_shared<MpvRelay>())
{
    m_relay->item = this;

    mpv_handle *handle = mpv_create();
    if (!handle) {
        qWarning("mpv: mpv_create failed (is LC_NUMERIC set to \"C\"?)");
        return;
    }
    m_mpv = std::shared_ptr<mpv_handle>(handle, [](mpv_handle *h) { mpv_terminate_destroy(h); });

    AppSettings *settings = AppSettings::instance();
    auto opt = [handle](const char *name, const QByteArray &value) {
        mpv_set_option_string(handle, name, value.constData());
    };
    opt("vo", "libmpv");
    opt("hwdec", settings->hwdec().toUtf8());
    opt("keep-open", "yes");
    opt("idle", "yes");
    opt("osc", "no");
    opt("input-default-bindings", "no");
    opt("input-vo-keyboard", "no");
    opt("terminal", qEnvironmentVariableIsSet("LANGPLAYER_MPV_LOG") ? "yes" : "no");
    opt("audio-client-name", "LangPlayer");
    opt("title", "LangPlayer");
    // Bounded demuxer cache, kept both ahead of and behind the playhead, so seeking back to a
    // recent subtitle (A / S) is served from RAM without touching the network or the disk.
    opt("cache", "yes");
    opt("demuxer-seekable-cache", "yes");
    opt("demuxer-max-bytes", QByteArray::number(settings->cacheForwardMiB()) + "MiB");
    opt("demuxer-max-back-bytes", QByteArray::number(settings->cacheBackMiB()) + "MiB");
    opt("force-seekable", "yes");
    opt("hr-seek", "yes");
    // Brief network drops on http(s) streams reconnect in place (same URL,
    // range request) instead of ending playback; if the URL itself has
    // expired, the load failure reaches Session, which re-resolves it.
    opt("stream-lavf-o", "reconnect=1,reconnect_streamed=1,reconnect_delay_max=5");
    opt("network-timeout", "20");
    opt("sub-visibility", "no");
    opt("sid", "no");
    opt("volume", QByteArray::number(settings->volume()));
    // Site links are resolved by source plugins into plain stream URLs; mpv's own
    // site hook stays off so nothing site-specific lives in the app.
    opt("ytdl", "no");
    // Video fit: fit = whole picture (default), fill = crop edges to fill
    // the area, unscaled = original size centred (only shrunk if bigger).
    const QString fit = settings->videoFit();
    opt("keepaspect", "yes");
    opt("panscan", fit == u"fill" ? "1.0" : "0");
    opt("video-unscaled", fit == u"unscaled" ? "downscale-big" : "no");
    opt("video-align-x", "0");
    opt("video-align-y", "0");

    if (mpv_initialize(handle) < 0) {
        qWarning("mpv: mpv_initialize failed");
        m_mpv.reset();
        return;
    }
    mpv_request_log_messages(handle, "warn");
    mpv_stream_cb_add_ro(handle, StreamRegistry::kProtocol, nullptr, &StreamRegistry::openCallback);

    mpv_observe_property(handle, TimePos, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, Duration, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, Pause, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(handle, Volume, "volume", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, Mute, "mute", MPV_FORMAT_FLAG);
    mpv_observe_property(handle, Speed, "speed", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, TrackList, "track-list", MPV_FORMAT_NODE);
    mpv_observe_property(handle, Aid, "aid", MPV_FORMAT_INT64);
    mpv_observe_property(handle, Sid, "sid", MPV_FORMAT_INT64);
    mpv_observe_property(handle, PausedForCache, "paused-for-cache", MPV_FORMAT_FLAG);
    mpv_observe_property(handle, Seeking, "seeking", MPV_FORMAT_FLAG);
    mpv_observe_property(handle, CacheState, "demuxer-cache-state", MPV_FORMAT_NODE);
    mpv_observe_property(handle, IdleActive, "idle-active", MPV_FORMAT_FLAG);
    mpv_observe_property(handle, MediaTitle, "media-title", MPV_FORMAT_STRING);
    mpv_observe_property(handle, HwdecCurrent, "hwdec-current", MPV_FORMAT_STRING);
    mpv_observe_property(handle, SubText, "sub-text", MPV_FORMAT_STRING);
    mpv_observe_property(handle, SubStart, "sub-start", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, SubEnd, "sub-end", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, VideoAspect, "video-params/aspect", MPV_FORMAT_DOUBLE);

    mpv_set_wakeup_callback(handle, &MpvRelay::wakeup, m_relay.get());

    connect(settings, &AppSettings::hwdecChanged, this,
            [this, settings] { setMpvProperty(QStringLiteral("hwdec"), settings->hwdec()); });
    connect(settings, &AppSettings::cacheForwardMiBChanged, this, [this, settings] {
        setMpvProperty(QStringLiteral("demuxer-max-bytes"), QStringLiteral("%1MiB").arg(settings->cacheForwardMiB()));
    });
    connect(settings, &AppSettings::videoFitChanged, this, [this, settings] {
        const QString fit = settings->videoFit();
        setMpvProperty(QStringLiteral("panscan"), fit == u"fill" ? 1.0 : 0.0);
        setMpvProperty(QStringLiteral("video-unscaled"),
                       fit == u"unscaled" ? QStringLiteral("downscale-big") : QStringLiteral("no"));
    });
    connect(settings, &AppSettings::cacheBackMiBChanged, this, [this, settings] {
        setMpvProperty(QStringLiteral("demuxer-max-back-bytes"), QStringLiteral("%1MiB").arg(settings->cacheBackMiB()));
    });
}

MpvItem::~MpvItem()
{
    if (m_mpv) {
        mpv_set_wakeup_callback(m_mpv.get(), nullptr, nullptr);
        mpv_command_string(m_mpv.get(), "stop");
    }
    m_relay->item = nullptr;
}

QQuickFramebufferObject::Renderer *MpvItem::createRenderer() const
{
    window()->setPersistentGraphics(true);
    return new MpvRenderer(m_mpv, m_relay);
}

QUrl MpvItem::screenshotBackdrop() const
{
    const QString path = qEnvironmentVariable("LANGPLAYER_SCREENSHOT_BACKDROP");
    return path.isEmpty() ? QUrl() : QUrl::fromLocalFile(path);
}

QString MpvItem::mpvVersion() const
{
    return mpvProperty(QStringLiteral("mpv-version")).toString();
}

void MpvItem::processEvents()
{
    if (!m_mpv)
        return;
    for (;;) {
        mpv_event *event = mpv_wait_event(m_mpv.get(), 0);
        if (event->event_id == MPV_EVENT_NONE)
            break;
        handleEvent(*event);
    }
}

void MpvItem::handleEvent(const mpv_event &event)
{
    switch (event.event_id) {
    case MPV_EVENT_PROPERTY_CHANGE: {
        const auto *p = static_cast<const mpv_event_property *>(event.data);
        switch (event.reply_userdata) {
        case TimePos:
            m_position = asDouble(p);
            emit positionChanged();
            break;
        case Duration:
            m_duration = asDouble(p);
            emit durationChanged();
            break;
        case Pause:
            m_paused = asFlag(p);
            emit pausedChanged();
            break;
        case Volume:
            m_volume = asDouble(p, m_volume);
            emit volumeChanged();
            break;
        case Mute:
            m_muted = asFlag(p);
            emit mutedChanged();
            break;
        case Speed:
            m_speed = asDouble(p, 1);
            emit speedChanged();
            break;
        case TrackList:
            m_tracks = p->format == MPV_FORMAT_NODE ? MpvNode::toVariant(static_cast<mpv_node *>(p->data)).toList()
                                                    : QVariantList();
            emit tracksChanged();
            break;
        case Aid:
            m_audioId = asTrackId(p);
            emit audioIdChanged();
            break;
        case Sid:
            m_subId = asTrackId(p);
            emit subIdChanged();
            break;
        case PausedForCache:
            m_buffering = asFlag(p);
            emit bufferingChanged();
            break;
        case Seeking:
            m_seeking = asFlag(p);
            emit seekingChanged();
            break;
        case CacheState:
            applyCacheState(p->format == MPV_FORMAT_NODE ? MpvNode::toVariant(static_cast<mpv_node *>(p->data))
                                                         : QVariant());
            break;
        case IdleActive:
            m_idle = asFlag(p);
            emit idleChanged();
            break;
        case MediaTitle:
            m_mediaTitle = asString(p);
            emit mediaTitleChanged();
            break;
        case HwdecCurrent:
            m_hwdecCurrent = asString(p);
            emit hwdecCurrentChanged();
            break;
        case SubText:
            m_subText = asString(p);
            emit subTextChanged();
            break;
        case SubStart:
            m_subStart = asDouble(p);
            emit subTextChanged();
            break;
        case SubEnd:
            m_subEnd = asDouble(p);
            emit subTextChanged();
            break;
        case VideoAspect:
            m_videoAspect = asDouble(p);
            emit videoAspectChanged();
            break;
        }
        break;
    }
    case MPV_EVENT_START_FILE:
        m_recentErrors.clear();
        break;
    case MPV_EVENT_FILE_LOADED:
        emit fileLoaded();
        break;
    case MPV_EVENT_END_FILE: {
        const auto *end = static_cast<const mpv_event_end_file *>(event.data);
        if (end->reason == MPV_END_FILE_REASON_ERROR) {
            QString message = QString::fromUtf8(mpv_error_string(end->error));
            if (!m_recentErrors.isEmpty())
                message += QStringLiteral(": ") + m_recentErrors.last();
            emit loadFailed(message);
        } else if (end->reason == MPV_END_FILE_REASON_EOF) {
            emit endOfFile();
        }
        break;
    }
    case MPV_EVENT_LOG_MESSAGE: {
        const auto *msg = static_cast<const mpv_event_log_message *>(event.data);
        const QString line =
            QStringLiteral("[%1] %2").arg(QString::fromUtf8(msg->prefix), QString::fromUtf8(msg->text).trimmed());
        if (msg->log_level <= MPV_LOG_LEVEL_ERROR) {
            // Signed stream URLs can be thousands of characters; keep only
            // scheme + host so the error shown to the user stays readable.
            static const QRegularExpression urlRe(QStringLiteral(R"((https?://[^/\s]+)/\S*)"));
            QString clean = line;
            clean.replace(urlRe, QStringLiteral("\\1/\u2026"));
            if (clean.size() > 300)
                clean = clean.left(297) + QStringLiteral("\u2026");
            m_recentErrors << clean;
            while (m_recentErrors.size() > 5)
                m_recentErrors.removeFirst();
        }
        if (qEnvironmentVariableIsSet("LANGPLAYER_MPV_LOG"))
            std::fprintf(stderr, "mpv %s\n", qPrintable(line));
        break;
    }
    default:
        break;
    }
}

void MpvItem::applyCacheState(const QVariant &state)
{
    const QVariantMap map = state.toMap();
    m_cacheDuration = map.value(QStringLiteral("cache-duration")).toDouble();
    m_bufferedRanges = map.value(QStringLiteral("seekable-ranges")).toList();
    emit cacheChanged();
}

void MpvItem::loadFile(const QString &uri)
{
    loadFile(uri, {});
}

void MpvItem::loadFile(const QString &uri, const QVariantMap &options)
{
    setPaused(false);
    // Without a render context mpv gives up on video for the whole file, and Qt only creates one
    // once this item is first drawn, which can be after a fast local file has started.
    if (!m_renderContextReady && QQuickWindow::graphicsApi() == QSGRendererInterface::OpenGL) {
        m_pendingUri = uri;
        m_pendingOptions = options;
        update();
        return;
    }
    if (options.isEmpty()) {
        command({QStringLiteral("loadfile"), uri, QStringLiteral("replace")});
    } else {
        // mpv >= 0.38 loadfile is url/flags/index/options; older is url/flags/options.
        // Passing the options map where new mpv expects the index makes it reject
        // the command ("argument index has incompatible type") and nothing plays.
        static const QRegularExpression versionRe(QStringLiteral(R"(\d+\.(\d+))"));
        const auto match = versionRe.match(mpvProperty(QStringLiteral("mpv-version")).toString());
        const int minor = match.hasMatch() ? match.captured(1).toInt() : 0;
        if (minor >= 38)
            command(QVariantList{QStringLiteral("loadfile"), uri, QStringLiteral("replace"), -1, options});
        else
            command(QVariantList{QStringLiteral("loadfile"), uri, QStringLiteral("replace"), options});
    }
}

void MpvItem::renderContextReady()
{
    m_renderContextReady = true;
    if (!m_pendingUri.isEmpty())
        loadFile(std::exchange(m_pendingUri, QString()), std::exchange(m_pendingOptions, QVariantMap()));
}

void MpvItem::stop()
{
    m_pendingUri.clear();
    m_pendingOptions.clear();
    command({QStringLiteral("stop")});
}

void MpvItem::togglePause()
{
    setPaused(!m_paused);
}

void MpvItem::setPaused(bool paused)
{
    setMpvProperty(QStringLiteral("pause"), paused);
}

void MpvItem::setVolume(double volume)
{
    setMpvProperty(QStringLiteral("volume"), std::clamp(volume, 0.0, 130.0));
}

void MpvItem::setMuted(bool muted)
{
    setMpvProperty(QStringLiteral("mute"), muted);
}

void MpvItem::setSpeed(double speed)
{
    setMpvProperty(QStringLiteral("speed"), std::clamp(speed, 0.1, 4.0));
}

void MpvItem::seekTo(double seconds, bool exact)
{
    command({QStringLiteral("seek"), QString::number(std::max(0.0, seconds), 'f', 3),
             exact ? QStringLiteral("absolute+exact") : QStringLiteral("absolute+keyframes")});
}

void MpvItem::seekBy(double seconds)
{
    command({QStringLiteral("seek"), QString::number(seconds, 'f', 3), QStringLiteral("relative+exact")});
}

void MpvItem::frameStep(bool backwards)
{
    command({backwards ? QStringLiteral("frame-back-step") : QStringLiteral("frame-step")});
}

void MpvItem::setAudioTrack(int id)
{
    setMpvProperty(QStringLiteral("aid"), id > 0 ? QVariant(id) : QVariant(QStringLiteral("no")));
}

void MpvItem::setSubtitleTrack(int id, bool visible)
{
    setMpvProperty(QStringLiteral("sid"), id > 0 ? QVariant(id) : QVariant(QStringLiteral("no")));
    setMpvProperty(QStringLiteral("sub-visibility"), id > 0 && visible);
}

void MpvItem::setSubtitleDelay(double seconds)
{
    setMpvProperty(QStringLiteral("sub-delay"), seconds);
}

void MpvItem::command(const QVariantList &args)
{
    if (!m_mpv)
        return;
    MpvNode::Builder node(args);
    mpv_command_node_async(m_mpv.get(), 0, node.node());
}

void MpvItem::setMpvProperty(const QString &name, const QVariant &value)
{
    if (!m_mpv)
        return;
    MpvNode::Builder node(value);
    mpv_set_property_async(m_mpv.get(), 0, name.toUtf8().constData(), MPV_FORMAT_NODE, node.node());
}

QVariant MpvItem::mpvProperty(const QString &name) const
{
    if (!m_mpv)
        return {};
    mpv_node node;
    if (mpv_get_property(m_mpv.get(), name.toUtf8().constData(), MPV_FORMAT_NODE, &node) < 0)
        return {};
    const QVariant result = MpvNode::toVariant(&node);
    mpv_free_node_contents(&node);
    return result;
}
