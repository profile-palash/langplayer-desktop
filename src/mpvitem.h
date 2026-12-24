#pragma once

#include <QQuickFramebufferObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <QUrl>
#include <QVariant>

#include <memory>

struct mpv_handle;
struct mpv_event;
class MpvRelay;

// A Qt Quick item that plays media with libmpv.
//
// mpv decodes (with hardware decoding where the platform allows) and renders each frame straight
// into this item's OpenGL framebuffer through mpv's render API, so frames never touch the CPU.
// Playback state is mirrored into Qt properties from mpv's property-change events.
class MpvItem : public QQuickFramebufferObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool ready READ ready CONSTANT)
    Q_PROPERTY(QString mpvVersion READ mpvVersion CONSTANT)
    // An image drawn where the video goes, for screenshots taken without OpenGL (see main.cpp).
    Q_PROPERTY(QUrl screenshotBackdrop READ screenshotBackdrop CONSTANT)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY pausedChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)
    Q_PROPERTY(double speed READ speed WRITE setSpeed NOTIFY speedChanged)
    Q_PROPERTY(bool idle READ idle NOTIFY idleChanged)
    Q_PROPERTY(bool buffering READ buffering NOTIFY bufferingChanged)
    Q_PROPERTY(bool seeking READ seeking NOTIFY seekingChanged)
    Q_PROPERTY(double cacheDuration READ cacheDuration NOTIFY cacheChanged)
    Q_PROPERTY(QVariantList bufferedRanges READ bufferedRanges NOTIFY cacheChanged)
    Q_PROPERTY(QString mediaTitle READ mediaTitle NOTIFY mediaTitleChanged)
    Q_PROPERTY(QString hwdecCurrent READ hwdecCurrent NOTIFY hwdecCurrentChanged)
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY tracksChanged)
    Q_PROPERTY(int audioId READ audioId NOTIFY audioIdChanged)
    Q_PROPERTY(int subId READ subId NOTIFY subIdChanged)
    Q_PROPERTY(QString subText READ subText NOTIFY subTextChanged)
    Q_PROPERTY(double subStart READ subStart NOTIFY subTextChanged)
    Q_PROPERTY(double subEnd READ subEnd NOTIFY subTextChanged)
    // Display aspect ratio of the current video, or 0 when there is no video.
    Q_PROPERTY(double videoAspect READ videoAspect NOTIFY videoAspectChanged)

public:
    explicit MpvItem(QQuickItem *parent = nullptr);
    ~MpvItem() override;

    Renderer *createRenderer() const override;

    bool ready() const { return bool(m_mpv); }
    QString mpvVersion() const;
    QUrl screenshotBackdrop() const;
    double position() const { return m_position; }
    double duration() const { return m_duration; }
    bool paused() const { return m_paused; }
    void setPaused(bool paused);
    double volume() const { return m_volume; }
    void setVolume(double volume);
    bool muted() const { return m_muted; }
    void setMuted(bool muted);
    double speed() const { return m_speed; }
    void setSpeed(double speed);
    bool idle() const { return m_idle; }
    bool buffering() const { return m_buffering; }
    bool seeking() const { return m_seeking; }
    double cacheDuration() const { return m_cacheDuration; }
    QVariantList bufferedRanges() const { return m_bufferedRanges; }
    QString mediaTitle() const { return m_mediaTitle; }
    QString hwdecCurrent() const { return m_hwdecCurrent; }
    QVariantList tracks() const { return m_tracks; }
    int audioId() const { return m_audioId; }
    int subId() const { return m_subId; }
    QString subText() const { return m_subText; }
    double subStart() const { return m_subStart; }
    double subEnd() const { return m_subEnd; }
    double videoAspect() const { return m_videoAspect; }

    Q_INVOKABLE void loadFile(const QString &uri);
    // loadfile with mpv options (start/pause), waiting for the render context like loadFile.
    void loadFile(const QString &uri, const QVariantMap &options);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void togglePause();
    // exact: frame-accurate (hr-seek) rather than the nearest keyframe.
    Q_INVOKABLE void seekTo(double seconds, bool exact = true);
    Q_INVOKABLE void seekBy(double seconds);
    Q_INVOKABLE void frameStep(bool backwards = false);
    Q_INVOKABLE void setAudioTrack(int id);
    // id <= 0 turns subtitles off. mpv draws them only when visible is set (bitmap subtitles).
    Q_INVOKABLE void setSubtitleTrack(int id, bool visible);
    Q_INVOKABLE void setSubtitleDelay(double seconds);
    Q_INVOKABLE void command(const QVariantList &args);
    Q_INVOKABLE void setMpvProperty(const QString &name, const QVariant &value);
    Q_INVOKABLE QVariant mpvProperty(const QString &name) const;

signals:
    void positionChanged();
    void durationChanged();
    void pausedChanged();
    void volumeChanged();
    void mutedChanged();
    void speedChanged();
    void idleChanged();
    void bufferingChanged();
    void seekingChanged();
    void cacheChanged();
    void mediaTitleChanged();
    void hwdecCurrentChanged();
    void tracksChanged();
    void audioIdChanged();
    void subIdChanged();
    void subTextChanged();
    void videoAspectChanged();
    void fileLoaded();
    void endOfFile();
    // mpv could not open or play the file; message is mpv's own reason plus its last error log.
    void loadFailed(const QString &message);

private:
    friend class MpvRenderer;
    friend class MpvRelay;

    void processEvents();
    void handleEvent(const mpv_event &event);
    void applyCacheState(const QVariant &state);
    void renderContextReady();

    std::shared_ptr<mpv_handle> m_mpv;
    std::shared_ptr<MpvRelay> m_relay;

    double m_position = 0;
    double m_duration = 0;
    bool m_paused = false;
    double m_volume = 100;
    bool m_muted = false;
    double m_speed = 1;
    bool m_idle = true;
    bool m_buffering = false;
    bool m_seeking = false;
    double m_cacheDuration = 0;
    QVariantList m_bufferedRanges;
    QString m_mediaTitle;
    QString m_hwdecCurrent;
    QVariantList m_tracks;
    int m_audioId = 0;
    int m_subId = 0;
    QString m_subText;
    double m_subStart = 0;
    double m_subEnd = 0;
    double m_videoAspect = 0;
    QStringList m_recentErrors;
    bool m_renderContextReady = false;
    QString m_pendingUri;
    QVariantMap m_pendingOptions;
};
