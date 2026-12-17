#pragma once

#include "subtitles.h"

#include <QHash>
#include <QList>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QTimer>

#include <atomic>
#include <memory>
#include <optional>
#include <vector>

class RandomReader;

// Push-mode Matroska demuxer for text subtitles.
//
// mpv is the only thing that downloads the file: every byte it reads through our custom stream
// protocol is also pushed in here with feed(offset, data, len). Subtitles therefore come out of the
// same bytes as the video, wherever mpv has buffered, and nothing is downloaded twice.
//
// mpv may read several byte ranges (header, Cues at the end, then from a seek point, ...). Each
// contiguous run is parsed by a cursor. A range that continues where a cursor stopped resumes it;
// any other range starts a new cursor that syncs to the next Cluster header.
//
// scan() additionally reads the whole subtitle track in the background through the Cues index, so
// the transcript is complete long before playback reaches the end.
//
// feed() and scan() may run on any thread; cues() and the signals belong to the object's thread.
class MkvTap : public QObject
{
    Q_OBJECT

public:
    enum class ScanResult { NotMatroska, NoTextTracks, IndexComplete, WalkComplete, NoIndex, Cancelled, Failed };
    Q_ENUM(ScanResult)

    // A tap is shared between the session and the mpv stream; it is always deleted on its own thread.
    static std::shared_ptr<MkvTap> create();

    void feed(qint64 offset, const char *data, qint64 len);
    ScanResult scan(RandomReader &reader, const std::atomic_bool &cancel, bool allowWalk);

    CueList cues(int trackNumber) const;
    QList<int> textTracks() const;
    bool hasTextTrack(int trackNumber) const;
    std::optional<bool> isMatroska() const;

signals:
    void tracksParsed();
    void cuesChanged(const QList<int> &trackNumbers);

private:
    explicit MkvTap(QObject *parent = nullptr);

    struct Compression {
        int algo = -1; // -1 none, 0 zlib, 3 header stripping
        QByteArray settings;
        bool encrypted = false;
    };
    struct TextTrack {
        int number = 0;
        bool ass = false;
        Compression compression;
    };
    struct Cursor {
        qint64 start = 0;
        qint64 pos = 0;
        qint64 bufStart = 0;
        qint64 expected = 0;
        QByteArray buf;
        bool sync = false;
        std::optional<quint64> clusterTc;
        quint64 used = 0;
    };

    void runLocked(Cursor &cur);
    void keepLocked(Cursor &cur, qint64 from);
    qint64 syncLocked(const uchar *b, qint64 n, qint64 from, qint64 *keepFrom) const;
    int validateClusterLocked(const uchar *b, qint64 n, qint64 i) const;
    void parseInfoLocked(const uchar *b, qint64 start, qint64 end);
    void parseTracksLocked(const uchar *b, qint64 start, qint64 end);
    Compression parseEncodings(const uchar *b, qint64 start, qint64 end) const;
    void addBlockGroupLocked(const uchar *b, qint64 start, qint64 end, std::optional<quint64> clusterTc,
                             std::optional<qint64> absTicks = {}, quint64 fallbackDur = 0);
    void addBlockLocked(const uchar *b, qint64 off, qint64 len, std::optional<quint64> clusterTc, quint64 durTicks,
                        std::optional<qint64> absTicks = {});
    void addCueLocked(const TextTrack &track, double startMs, double durMs, const QByteArray &payload);
    void scheduleNotifyLocked(int trackNumber);
    void flushNotify();

    ScanResult walkClusters(RandomReader &reader, qint64 from, qint64 size, const std::atomic_bool &cancel);

    mutable QMutex m_mutex;
    std::optional<bool> m_isMatroska;
    quint64 m_timecodeScale = 1000000;
    double m_durationMs = 0;
    bool m_tracksParsed = false;
    QHash<int, TextTrack> m_textTracks;
    QHash<int, QHash<QString, Cue>> m_cues;
    std::vector<Cursor> m_cursors;
    qint64 m_nextCueId = 1;
    quint64 m_useCounter = 0;
    QSet<int> m_dirty;
    bool m_notifyQueued = false;
    bool m_tracksQueued = false;
    QTimer m_notifyTimer;
};
