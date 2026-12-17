#include "mkvtap.h"

#include "randomreader.h"

#include <QMutexLocker>
#include <QtEndian>

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <map>

namespace {

constexpr quint32 ID_EBML = 0x1a45dfa3;
constexpr quint32 ID_SEGMENT = 0x18538067;
constexpr quint32 ID_SEEKHEAD = 0x114d9b74;
constexpr quint32 ID_SEEK = 0x4dbb;
constexpr quint32 ID_SEEKID = 0x53ab;
constexpr quint32 ID_SEEKPOSITION = 0x53ac;
constexpr quint32 ID_INFO = 0x1549a966;
constexpr quint32 ID_TRACKS = 0x1654ae6b;
constexpr quint32 ID_CUES = 0x1c53bb6b;
constexpr quint32 ID_CLUSTER = 0x1f43b675;
constexpr quint32 ID_TIMESTAMP = 0xe7;
constexpr quint32 ID_SIMPLEBLOCK = 0xa3;
constexpr quint32 ID_BLOCKGROUP = 0xa0;
constexpr quint32 ID_BLOCK = 0xa1;
constexpr quint32 ID_BLOCKDURATION = 0x9b;
constexpr quint32 ID_CUEPOINT = 0xbb;
constexpr quint32 ID_CUETIME = 0xb3;
constexpr quint32 ID_CUETRACKPOSITIONS = 0xb7;
constexpr quint32 ID_CUETRACK = 0xf7;
constexpr quint32 ID_CUECLUSTERPOSITION = 0xf1;
constexpr quint32 ID_CUERELATIVEPOSITION = 0xf0;
constexpr quint32 ID_CUEDURATION = 0xb2;

constexpr qint64 kMaxHeaderElement = 4 * 1024 * 1024; // Info / Tracks larger than this are not real
constexpr qint64 kMaxSubBlock = 1024 * 1024;
constexpr qint64 kMaxCues = 64 * 1024 * 1024;
constexpr size_t kMaxCursors = 24;
constexpr int kNotifyMs = 200;

struct Vint {
    quint64 val = 0;
    int len = 0;
    bool unknown = false;
};

bool readVint(const uchar *b, qint64 n, qint64 pos, bool keepMarker, Vint &out)
{
    if (pos < 0 || pos >= n)
        return false;
    const uchar first = b[pos];
    if (first == 0)
        return false;
    int len = 1;
    uchar mask = 0x80;
    while (len <= 8 && (first & mask) == 0) {
        mask >>= 1;
        ++len;
    }
    if (len > 8 || pos + len > n)
        return false;
    const uchar valueBits = uchar(first & ~mask);
    quint64 val = keepMarker ? first : valueBits;
    bool unknown = !keepMarker && valueBits == uchar(mask - 1);
    for (int i = 1; i < len; ++i) {
        const uchar c = b[pos + i];
        val = (val << 8) | c;
        if (c != 0xff)
            unknown = false;
    }
    out = {val, len, unknown};
    return true;
}

struct Header {
    quint32 id = 0;
    int hdr = 0;
    quint64 size = 0;
    bool unknown = false;
};

bool readHeader(const uchar *b, qint64 n, qint64 off, Header &h)
{
    Vint id;
    Vint sz;
    if (!readVint(b, n, off, true, id) || id.len > 4)
        return false;
    if (!readVint(b, n, off + id.len, false, sz))
        return false;
    h = {quint32(id.val), id.len + sz.len, sz.unknown ? 0 : sz.val, sz.unknown};
    return true;
}

bool readHeader(const QByteArray &a, qint64 off, Header &h)
{
    return readHeader(reinterpret_cast<const uchar *>(a.constData()), a.size(), off, h);
}

quint64 readUint(const uchar *b, qint64 n, qint64 pos, quint64 size)
{
    quint64 v = 0;
    for (quint64 i = 0; i < size && pos + qint64(i) < n; ++i)
        v = (v << 8) | b[pos + i];
    return v;
}

double readFloat(const uchar *b, qint64 n, qint64 pos, quint64 size)
{
    if (pos + qint64(size) > n)
        return 0;
    if (size == 4)
        return qFromBigEndian<float>(b + pos);
    if (size == 8)
        return qFromBigEndian<double>(b + pos);
    return 0;
}

// Calls f(id, body, size, next) for each child of [start, end).
template <typename F>
void forChildren(const uchar *b, qint64 start, qint64 end, F &&f)
{
    qint64 p = start;
    while (p < end) {
        Header h;
        if (!readHeader(b, end, p, h) || h.unknown)
            return;
        const qint64 body = p + h.hdr;
        if (h.size > quint64(end))
            return;
        const qint64 next = std::min<qint64>(end, body + qint64(h.size));
        f(h.id, body, qint64(h.size), next);
        p = body + qint64(h.size);
    }
}

bool isPreTimestampId(quint32 id)
{
    // CRC-32, Void, SilentTracks, Position, PrevSize may precede a Cluster's Timestamp.
    return id == 0xbf || id == 0xec || id == 0x5854 || id == 0xa7 || id == 0xab;
}

QByteArray inflate(const QByteArray &in)
{
    z_stream zs{};
    if (inflateInit(&zs) != Z_OK)
        return {};
    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(in.constData()));
    zs.avail_in = uInt(in.size());
    QByteArray out;
    char chunk[16384];
    int ret = Z_OK;
    do {
        zs.next_out = reinterpret_cast<Bytef *>(chunk);
        zs.avail_out = sizeof chunk;
        ret = ::inflate(&zs, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END)
            break;
        out.append(chunk, int(sizeof chunk - zs.avail_out));
    } while (ret != Z_STREAM_END && out.size() < kMaxSubBlock * 4);
    inflateEnd(&zs);
    return ret == Z_STREAM_END ? out : QByteArray();
}

const uchar *bytes(const QByteArray &a)
{
    return reinterpret_cast<const uchar *>(a.constData());
}

} // namespace

std::shared_ptr<MkvTap> MkvTap::create()
{
    return std::shared_ptr<MkvTap>(new MkvTap, [](MkvTap *tap) { tap->deleteLater(); });
}

MkvTap::MkvTap(QObject *parent)
    : QObject(parent)
{
    m_notifyTimer.setSingleShot(true);
    m_notifyTimer.setInterval(kNotifyMs);
    connect(&m_notifyTimer, &QTimer::timeout, this, &MkvTap::flushNotify);
}

std::optional<bool> MkvTap::isMatroska() const
{
    QMutexLocker lock(&m_mutex);
    return m_isMatroska;
}

QList<int> MkvTap::textTracks() const
{
    QMutexLocker lock(&m_mutex);
    QList<int> out = m_textTracks.keys();
    std::sort(out.begin(), out.end());
    return out;
}

bool MkvTap::hasTextTrack(int trackNumber) const
{
    QMutexLocker lock(&m_mutex);
    return m_textTracks.contains(trackNumber);
}

CueList MkvTap::cues(int trackNumber) const
{
    QMutexLocker lock(&m_mutex);
    CueList out;
    const auto it = m_cues.constFind(trackNumber);
    if (it == m_cues.cend())
        return out;
    out.reserve(it->size());
    for (const Cue &c : *it)
        out << c;
    lock.unlock();
    std::sort(out.begin(), out.end(),
              [](const Cue &a, const Cue &b) { return a.startMs != b.startMs ? a.startMs < b.startMs : a.id < b.id; });
    return out;
}

// ── Push parser ─────────────────────────────────────────────────────────────

void MkvTap::feed(qint64 offset, const char *data, qint64 len)
{
    if (!data || len <= 0)
        return;
    QMutexLocker lock(&m_mutex);
    const qint64 end = offset + len;

    Cursor *cur = nullptr;
    for (Cursor &c : m_cursors) {
        // A gap that lands inside the element this cursor is skipping anyway is not a real gap.
        if (offset > c.expected && offset <= c.pos)
            c.expected = offset;
        if (offset <= c.expected && end > c.expected) {
            if (end <= c.pos) {
                c.expected = end; // entirely inside a skipped element (e.g. a video frame)
                return;
            }
            cur = &c;
            break;
        }
        if (c.start <= offset && end <= c.expected)
            return; // already parsed these bytes
    }

    if (cur) {
        const qint64 need = std::max(cur->expected, cur->pos);
        if (cur->pos >= cur->expected) {
            cur->buf = QByteArray(data + (need - offset), end - need);
            cur->bufStart = need;
        } else {
            cur->buf.append(data + (need - offset), end - need);
        }
    } else {
        if (m_isMatroska == false)
            return;
        Cursor c;
        c.start = c.pos = c.bufStart = c.expected = offset;
        c.buf = QByteArray(data, len);
        c.sync = offset != 0;
        m_cursors.push_back(std::move(c));
        cur = &m_cursors.back();
    }
    cur->expected = end;
    cur->used = ++m_useCounter;
    // The first four bytes of the file decide, however they were split across reads.
    if (!m_isMatroska && cur->bufStart == 0 && cur->buf.size() >= 4) {
        m_isMatroska = std::memcmp(cur->buf.constData(), "\x1a\x45\xdf\xa3", 4) == 0;
        if (!*m_isMatroska) {
            m_cursors.clear();
            return;
        }
    }
    runLocked(*cur);

    if (m_cursors.size() > kMaxCursors) {
        std::sort(m_cursors.begin(), m_cursors.end(), [](const Cursor &a, const Cursor &b) { return a.used > b.used; });
        m_cursors.resize(kMaxCursors);
    }
}

void MkvTap::runLocked(Cursor &cur)
{
    const QByteArray buf = cur.buf; // implicitly shared; keepLocked() replaces cur.buf
    const uchar *b = bytes(buf);
    const qint64 n = buf.size();
    const qint64 base = cur.bufStart;

    for (;;) {
        const qint64 p = cur.pos - base;
        if (p >= n)
            break;

        if (cur.sync) {
            qint64 keepFrom = 0;
            const qint64 found = syncLocked(b, n, std::max<qint64>(0, p), &keepFrom);
            if (found >= 0) {
                cur.pos = base + found;
                cur.sync = false;
                cur.clusterTc.reset();
                continue;
            }
            cur.pos = base + keepFrom;
            break;
        }

        Header h;
        if (!readHeader(b, n, p, h)) {
            if (n - p >= 12) {
                cur.sync = true; // garbage: resync on the next Cluster
                cur.pos += 1;
                continue;
            }
            break; // need more bytes for the header
        }
        if (!h.unknown && h.size > (quint64(1) << 40)) {
            cur.sync = true;
            cur.pos += 1;
            continue;
        }
        const qint64 body = p + h.hdr;
        const qint64 end = body + qint64(h.size);

        switch (h.id) {
        case ID_SEGMENT:
            cur.pos = base + body;
            continue;
        case ID_CLUSTER:
            cur.clusterTc.reset();
            cur.pos = base + body;
            continue;
        case ID_EBML:
            break;
        case ID_INFO:
        case ID_TRACKS:
            if (qint64(h.size) <= kMaxHeaderElement && !(h.id == ID_TRACKS && m_tracksParsed)) {
                if (end > n) {
                    keepLocked(cur, p);
                    return;
                }
                if (h.id == ID_INFO)
                    parseInfoLocked(b, body, end);
                else
                    parseTracksLocked(b, body, end);
            }
            break;
        case ID_TIMESTAMP:
            if (end > n) {
                keepLocked(cur, p);
                return;
            }
            if (h.size >= 1 && h.size <= 8)
                cur.clusterTc = readUint(b, n, body, h.size);
            break;
        case ID_SIMPLEBLOCK: {
            if (body + 4 > n) {
                keepLocked(cur, p);
                return;
            }
            Vint trk;
            if (readVint(b, n, body, false, trk) && m_textTracks.contains(int(trk.val)) &&
                qint64(h.size) <= kMaxSubBlock) {
                if (end > n) {
                    keepLocked(cur, p);
                    return;
                }
                addBlockLocked(b, body, qint64(h.size), cur.clusterTc, 0);
            }
            break;
        }
        case ID_BLOCKGROUP: {
            if (body + 16 > n && end > n) {
                keepLocked(cur, p);
                return;
            }
            Header first;
            bool wanted;
            if (readHeader(b, n, body, first) && first.id == ID_BLOCK) {
                Vint trk;
                wanted = readVint(b, n, body + first.hdr, false, trk) && m_textTracks.contains(int(trk.val));
            } else {
                wanted = h.size <= 64 * 1024;
            }
            if (wanted && qint64(h.size) <= kMaxSubBlock) {
                if (end > n) {
                    keepLocked(cur, p);
                    return;
                }
                addBlockGroupLocked(b, body, end, cur.clusterTc);
            }
            break;
        }
        default:
            if (h.unknown) {
                cur.pos = base + body; // unknown-size master: descend
                continue;
            }
        }
        cur.pos = base + end; // skip, possibly beyond what we have; later bytes are dropped until pos
    }
    keepLocked(cur, cur.pos - base);
}

void MkvTap::keepLocked(Cursor &cur, qint64 from)
{
    if (from >= cur.buf.size()) {
        cur.buf.clear();
        cur.bufStart = cur.pos;
        return;
    }
    from = std::max<qint64>(0, from);
    cur.buf = cur.buf.mid(from);
    cur.bufStart += from;
    cur.pos = cur.bufStart;
}

qint64 MkvTap::syncLocked(const uchar *b, qint64 n, qint64 i, qint64 *keepFrom) const
{
    for (const qint64 last = n - 4; i <= last; ++i) {
        if (b[i] != 0x1f || b[i + 1] != 0x43 || b[i + 2] != 0xb6 || b[i + 3] != 0x75)
            continue;
        const int v = validateClusterLocked(b, n, i);
        if (v == 1)
            return i;
        if (v == 2) {
            *keepFrom = i;
            return -1;
        }
    }
    *keepFrom = std::max<qint64>(0, n - 3);
    return -1;
}

// 1: a real Cluster, 0: not one, 2: need more bytes to tell.
int MkvTap::validateClusterLocked(const uchar *b, qint64 n, qint64 i) const
{
    if (n - i < 48)
        return 2;
    Header h;
    if (!readHeader(b, n, i, h) || h.id != ID_CLUSTER)
        return 0;
    qint64 p = i + h.hdr;
    for (int k = 0; k < 5; ++k) {
        Header c;
        if (!readHeader(b, n, p, c) || c.unknown)
            return 0;
        if (c.id == ID_TIMESTAMP) {
            if (c.size < 1 || c.size > 8)
                return 0;
            const double ms = double(readUint(b, n, p + c.hdr, c.size)) * (double(m_timecodeScale) / 1e6);
            return (m_durationMs > 0 && ms > m_durationMs + 120000) ? 0 : 1;
        }
        if (!isPreTimestampId(c.id))
            return 0;
        p += c.hdr + qint64(c.size);
        if (p + 12 > n)
            return 2;
    }
    return 0;
}

void MkvTap::parseInfoLocked(const uchar *b, qint64 start, qint64 end)
{
    double rawDuration = 0;
    forChildren(b, start, end, [&](quint32 id, qint64 body, qint64 size, qint64) {
        if (id == 0x2ad7b1 && size <= 8) {
            m_timecodeScale = readUint(b, end, body, size);
            if (m_timecodeScale == 0)
                m_timecodeScale = 1000000;
        } else if (id == 0x4489) {
            rawDuration = readFloat(b, end, body, size);
        }
    });
    if (rawDuration > 0)
        m_durationMs = rawDuration * (double(m_timecodeScale) / 1e6);
}

void MkvTap::parseTracksLocked(const uchar *b, qint64 start, qint64 end)
{
    auto str = [&](qint64 body, qint64 next) {
        return QString::fromUtf8(reinterpret_cast<const char *>(b + body), next - body).remove(QChar(0));
    };
    forChildren(b, start, end, [&](quint32 id, qint64 tbody, qint64, qint64 tnext) {
        if (id != 0xae)
            return;
        TextTrack track;
        quint64 type = 0;
        QString codec;
        forChildren(b, tbody, tnext, [&](quint32 cid, qint64 body, qint64 size, qint64 next) {
            if (cid == 0xd7)
                track.number = int(readUint(b, next, body, size));
            else if (cid == 0x83)
                type = readUint(b, next, body, size);
            else if (cid == 0x86)
                codec = str(body, next);
            else if (cid == 0x6d80)
                track.compression = parseEncodings(b, body, next);
        });
        if (track.number <= 0 || type != 0x11)
            return;
        const bool text = codec.startsWith(QStringLiteral("S_TEXT"), Qt::CaseInsensitive) ||
                          codec.startsWith(QStringLiteral("S_ASS"), Qt::CaseInsensitive) ||
                          codec.startsWith(QStringLiteral("S_SSA"), Qt::CaseInsensitive);
        if (!text || track.compression.encrypted)
            return;
        track.ass = codec.contains(QStringLiteral("ASS"), Qt::CaseInsensitive) ||
                    codec.contains(QStringLiteral("SSA"), Qt::CaseInsensitive);
        m_textTracks.insert(track.number, track);
        m_cues[track.number];
    });
    m_tracksParsed = true;
    if (!m_tracksQueued) {
        m_tracksQueued = true;
        QMetaObject::invokeMethod(
            this,
            [this] {
                {
                    QMutexLocker lock(&m_mutex);
                    m_tracksQueued = false;
                }
                emit tracksParsed();
            },
            Qt::QueuedConnection);
    }
}

MkvTap::Compression MkvTap::parseEncodings(const uchar *b, qint64 start, qint64 end) const
{
    Compression result;
    forChildren(b, start, end, [&](quint32 id, qint64 ebody, qint64, qint64 enext) {
        if (id != 0x6240 || result.encrypted || result.algo >= 0)
            return;
        quint64 scope = 1;
        Compression comp;
        bool hasComp = false;
        forChildren(b, ebody, enext, [&](quint32 cid, qint64 body, qint64 size, qint64 next) {
            if (cid == 0x5032) {
                scope = readUint(b, next, body, size);
            } else if (cid == 0x5035) {
                comp.encrypted = true;
            } else if (cid == 0x5034) {
                hasComp = true;
                comp.algo = 0;
                forChildren(b, body, next, [&](quint32 kid, qint64 kbody, qint64 ksize, qint64 knext) {
                    if (kid == 0x4254)
                        comp.algo = int(readUint(b, knext, kbody, ksize));
                    else if (kid == 0x4255)
                        comp.settings = QByteArray(reinterpret_cast<const char *>(b + kbody), knext - kbody);
                });
            }
        });
        if (comp.encrypted)
            result.encrypted = true;
        else if (hasComp && (scope & 1))
            result = comp;
    });
    return result;
}

void MkvTap::addBlockGroupLocked(const uchar *b, qint64 start, qint64 end, std::optional<quint64> clusterTc,
                                 std::optional<qint64> absTicks, quint64 fallbackDur)
{
    qint64 blockOff = -1;
    qint64 blockLen = 0;
    quint64 durTicks = 0;
    forChildren(b, start, end, [&](quint32 id, qint64 body, qint64 size, qint64 next) {
        if (id == ID_BLOCK) {
            blockOff = body;
            blockLen = next - body;
        } else if (id == ID_BLOCKDURATION) {
            durTicks = readUint(b, next, body, size);
        }
    });
    if (blockOff >= 0)
        addBlockLocked(b, blockOff, blockLen, clusterTc, durTicks ? durTicks : fallbackDur, absTicks);
}

void MkvTap::addBlockLocked(const uchar *b, qint64 off, qint64 len, std::optional<quint64> clusterTc, quint64 durTicks,
                            std::optional<qint64> absTicks)
{
    if (!clusterTc && !absTicks)
        return;
    Vint tr;
    if (!readVint(b, off + len, off, false, tr))
        return;
    const auto trackIt = m_textTracks.constFind(int(tr.val));
    if (trackIt == m_textTracks.cend() || tr.len + 3 > len)
        return;
    const TextTrack track = *trackIt;

    const double tickMs = double(m_timecodeScale) / 1e6;
    const qint16 relTc = qint16((b[off + tr.len] << 8) | b[off + tr.len + 1]);
    const double startTicks = absTicks ? double(*absTicks) : double(qint64(*clusterTc) + relTc);
    const double startMs = std::max(0.0, startTicks * tickMs);
    const double durMs = durTicks > 0 ? double(durTicks) * tickMs : 0;
    QByteArray payload(reinterpret_cast<const char *>(b + off + tr.len + 3), len - tr.len - 3);

    const Compression &comp = track.compression;
    if (comp.algo == 3) {
        payload.prepend(comp.settings);
    } else if (comp.algo == 0) {
        payload = inflate(payload);
        if (payload.isEmpty())
            return;
    } else if (comp.algo > 0) {
        return; // bzlib / lzo1x: not supported
    }
    addCueLocked(track, startMs, durMs, payload);
}

void MkvTap::addCueLocked(const TextTrack &track, double startMs, double durMs, const QByteArray &payload)
{
    QString raw = QString::fromUtf8(payload);
    if (track.ass)
        raw = Subtitles::stripAssBlockPrefix(raw);
    const QString text = Subtitles::cleanText(raw, track.ass);
    if (text.isEmpty())
        return;
    const double dur = durMs > 0 ? durMs : std::min(6000.0, 1500.0 + text.size() * 60.0);
    const qint64 start = qRound64(startMs);
    const QString key = QString::number(start) + u'|' + text;
    auto &store = m_cues[track.number];
    if (store.contains(key))
        return;
    Cue cue;
    cue.id = m_nextCueId++;
    cue.startMs = start;
    cue.endMs = start + qRound64(std::max(400.0, dur));
    cue.text = text;
    store.insert(key, cue);
    scheduleNotifyLocked(track.number);
}

void MkvTap::scheduleNotifyLocked(int trackNumber)
{
    m_dirty.insert(trackNumber);
    if (m_notifyQueued)
        return;
    m_notifyQueued = true;
    QMetaObject::invokeMethod(this, [this] { m_notifyTimer.start(); }, Qt::QueuedConnection);
}

void MkvTap::flushNotify()
{
    QList<int> changed;
    {
        QMutexLocker lock(&m_mutex);
        changed = m_dirty.values();
        m_dirty.clear();
        m_notifyQueued = false;
    }
    std::sort(changed.begin(), changed.end());
    if (!changed.isEmpty())
        emit cuesChanged(changed);
}

// ── Background scan through the Cues index ──────────────────────────────────

MkvTap::ScanResult MkvTap::scan(RandomReader &reader, const std::atomic_bool &cancel, bool allowWalk)
{
    const qint64 size = reader.size();
    const QByteArray head = reader.readAt(0, 64 * 1024);
    if (cancel)
        return ScanResult::Cancelled;
    if (head.size() < 4)
        return ScanResult::Failed;
    if (std::memcmp(head.constData(), "\x1a\x45\xdf\xa3", 4) != 0) {
        QMutexLocker lock(&m_mutex);
        m_isMatroska = false;
        return ScanResult::NotMatroska;
    }

    Header h;
    if (!readHeader(head, 0, h) || h.unknown)
        return ScanResult::Failed;
    qint64 pos = h.hdr + qint64(h.size);
    if (!readHeader(head, pos, h) || h.id != ID_SEGMENT)
        return ScanResult::Failed;
    const qint64 segData = pos + h.hdr;
    const qint64 segEnd =
        h.unknown || size < 0 ? (size < 0 ? std::numeric_limits<qint64>::max() : size) : segData + qint64(h.size);

    // Read an element whole, from the head buffer when it is there.
    auto element = [&](qint64 at, const Header &eh) -> QByteArray {
        const qint64 total = eh.hdr + qint64(eh.size);
        if (at + total <= head.size())
            return head.mid(at, total);
        return reader.readAt(at, total);
    };
    auto headerAt = [&](qint64 at, Header &out) -> bool {
        if (at + 12 <= head.size())
            return readHeader(head, at, out);
        const QByteArray hb = reader.readAt(at, 16);
        return readHeader(hb, 0, out);
    };
    auto parseTopLevel = [&](qint64 at, const Header &eh) {
        if (qint64(eh.size) > kMaxHeaderElement)
            return;
        const QByteArray el = element(at, eh);
        if (el.size() < eh.hdr + qint64(eh.size))
            return;
        QMutexLocker lock(&m_mutex);
        if (eh.id == ID_INFO)
            parseInfoLocked(bytes(el), eh.hdr, el.size());
        else if (!m_tracksParsed)
            parseTracksLocked(bytes(el), eh.hdr, el.size());
    };

    std::map<quint32, qint64> seeks; // element id -> absolute position
    qint64 cuesPos = -1;
    qint64 firstCluster = -1;
    bool haveInfo = false;
    bool haveTracks = false;

    pos = segData;
    for (int count = 0; count < 64 && pos < segEnd && !cancel; ++count) {
        Header eh;
        if (!headerAt(pos, eh) || eh.unknown)
            break;
        if (eh.id == ID_CLUSTER) {
            firstCluster = pos;
            break;
        }
        if (eh.id == ID_SEEKHEAD && qint64(eh.size) <= kMaxHeaderElement) {
            const QByteArray el = element(pos, eh);
            const uchar *b = bytes(el);
            forChildren(b, eh.hdr, el.size(), [&](quint32 id, qint64 body, qint64, qint64 next) {
                if (id != ID_SEEK)
                    return;
                quint32 target = 0;
                qint64 where = -1;
                forChildren(b, body, next, [&](quint32 cid, qint64 cbody, qint64 csize, qint64 cnext) {
                    if (cid == ID_SEEKID)
                        target = quint32(readUint(b, cnext, cbody, csize));
                    else if (cid == ID_SEEKPOSITION)
                        where = qint64(readUint(b, cnext, cbody, csize));
                });
                if (target && where >= 0 && !seeks.count(target))
                    seeks[target] = segData + where;
            });
        } else if (eh.id == ID_INFO) {
            parseTopLevel(pos, eh);
            haveInfo = true;
        } else if (eh.id == ID_TRACKS) {
            parseTopLevel(pos, eh);
            haveTracks = true;
        } else if (eh.id == ID_CUES) {
            cuesPos = pos;
        }
        pos += eh.hdr + qint64(eh.size);
    }
    if (cancel)
        return ScanResult::Cancelled;

    for (const auto &[id, at] : seeks) {
        if ((id == ID_INFO && !haveInfo) || (id == ID_TRACKS && !haveTracks)) {
            Header eh;
            if (headerAt(at, eh) && eh.id == id)
                parseTopLevel(at, eh);
        } else if (id == ID_CUES && cuesPos < 0) {
            cuesPos = at;
        } else if (id == ID_CLUSTER && firstCluster < 0) {
            firstCluster = at;
        }
    }

    QHash<int, TextTrack> tracks;
    quint64 timecodeScale;
    {
        QMutexLocker lock(&m_mutex);
        m_isMatroska = true;
        tracks = m_textTracks;
        timecodeScale = m_timecodeScale;
    }
    Q_UNUSED(timecodeScale)
    if (tracks.isEmpty())
        return ScanResult::NoTextTracks;

    struct Entry {
        qint64 time = 0;
        quint64 duration = 0;
        qint64 cluster = -1;
        qint64 relative = -1;
    };
    std::vector<Entry> entries;
    if (cuesPos >= 0) {
        Header ch;
        if (headerAt(cuesPos, ch) && ch.id == ID_CUES && !ch.unknown && qint64(ch.size) <= kMaxCues) {
            const QByteArray el = reader.readAt(cuesPos, ch.hdr + qint64(ch.size));
            const uchar *b = bytes(el);
            forChildren(b, ch.hdr, el.size(), [&](quint32 id, qint64 body, qint64, qint64 next) {
                if (id != ID_CUEPOINT)
                    return;
                qint64 time = -1;
                forChildren(b, body, next, [&](quint32 cid, qint64 cbody, qint64 csize, qint64 cnext) {
                    if (cid == ID_CUETIME) {
                        time = qint64(readUint(b, cnext, cbody, csize));
                    } else if (cid == ID_CUETRACKPOSITIONS) {
                        Entry e;
                        int track = 0;
                        forChildren(b, cbody, cnext, [&](quint32 pid, qint64 pbody, qint64 psize, qint64 pnext) {
                            if (pid == ID_CUETRACK)
                                track = int(readUint(b, pnext, pbody, psize));
                            else if (pid == ID_CUECLUSTERPOSITION)
                                e.cluster = qint64(readUint(b, pnext, pbody, psize));
                            else if (pid == ID_CUERELATIVEPOSITION)
                                e.relative = qint64(readUint(b, pnext, pbody, psize));
                            else if (pid == ID_CUEDURATION)
                                e.duration = readUint(b, pnext, pbody, psize);
                        });
                        if (time >= 0 && e.cluster >= 0 && tracks.contains(track)) {
                            e.time = time;
                            entries.push_back(e);
                        }
                    }
                });
            });
        }
    }
    if (cancel)
        return ScanResult::Cancelled;

    if (entries.empty()) {
        if (allowWalk && firstCluster >= 0 && size > 0)
            return walkClusters(reader, firstCluster, std::min(size, segEnd), cancel);
        return ScanResult::NoIndex;
    }

    // Cluster header sizes, so relative positions can be turned into absolute ones.
    QVector<qint64> clusters;
    for (const Entry &e : entries)
        clusters << segData + e.cluster;
    std::sort(clusters.begin(), clusters.end());
    clusters.erase(std::unique(clusters.begin(), clusters.end()), clusters.end());
    QVector<RandomReader::Range> headerRanges;
    for (qint64 c : clusters)
        headerRanges << RandomReader::Range{c, 16};
    const QVector<QByteArray> headers = reader.readMany(headerRanges);
    if (cancel)
        return ScanResult::Cancelled;
    QHash<qint64, Header> clusterHeaders;
    for (int i = 0; i < clusters.size(); ++i) {
        Header ch;
        if (readHeader(headers[i], 0, ch) && ch.id == ID_CLUSTER)
            clusterHeaders.insert(clusters[i], ch);
    }

    QVector<RandomReader::Range> blockRanges;
    QVector<const Entry *> blockEntries;
    QSet<qint64> walkWhole;
    for (const Entry &e : entries) {
        const qint64 c = segData + e.cluster;
        const auto ch = clusterHeaders.constFind(c);
        if (ch == clusterHeaders.cend())
            continue;
        if (e.relative >= 0) {
            blockRanges << RandomReader::Range{c + ch->hdr + e.relative, 4096};
            blockEntries << &e;
        } else if (allowWalk) {
            walkWhole.insert(c);
        }
    }

    QVector<QByteArray> blocks = reader.readMany(blockRanges);
    if (cancel)
        return ScanResult::Cancelled;

    // Blocks larger than the first guess are read again in full.
    QVector<RandomReader::Range> retryRanges;
    QVector<int> retryIndex;
    for (int i = 0; i < blocks.size(); ++i) {
        Header bh;
        if (!readHeader(blocks[i], 0, bh) || bh.unknown || qint64(bh.size) > kMaxSubBlock)
            continue;
        if (bh.hdr + qint64(bh.size) > blocks[i].size()) {
            retryRanges << RandomReader::Range{blockRanges[i].pos, bh.hdr + qint64(bh.size)};
            retryIndex << i;
        }
    }
    if (!retryRanges.isEmpty()) {
        const QVector<QByteArray> again = reader.readMany(retryRanges);
        for (int k = 0; k < retryIndex.size(); ++k)
            blocks[retryIndex[k]] = again.value(k);
    }

    {
        QMutexLocker lock(&m_mutex);
        for (int i = 0; i < blocks.size(); ++i) {
            const QByteArray &blk = blocks[i];
            Header bh;
            if (!readHeader(blk, 0, bh) || bh.hdr + qint64(bh.size) > blk.size())
                continue;
            const Entry &e = *blockEntries[i];
            const uchar *b = bytes(blk);
            const qint64 end = bh.hdr + qint64(bh.size);
            if (bh.id == ID_SIMPLEBLOCK)
                addBlockLocked(b, bh.hdr, qint64(bh.size), std::nullopt, e.duration, e.time);
            else if (bh.id == ID_BLOCKGROUP)
                addBlockGroupLocked(b, bh.hdr, end, std::nullopt, e.time, e.duration);
        }
    }

    for (qint64 c : walkWhole) {
        if (cancel)
            return ScanResult::Cancelled;
        const Header ch = clusterHeaders.value(c);
        if (ch.unknown || qint64(ch.size) > 64 * 1024 * 1024)
            continue;
        walkClusters(reader, c, c + ch.hdr + qint64(ch.size), cancel);
    }
    return cancel ? ScanResult::Cancelled : ScanResult::IndexComplete;
}

// Walks Clusters element by element, reading only headers and subtitle blocks.
MkvTap::ScanResult MkvTap::walkClusters(RandomReader &reader, qint64 pos, qint64 end, const std::atomic_bool &cancel)
{
    std::optional<quint64> clusterTc;
    while (pos < end) {
        if (cancel)
            return ScanResult::Cancelled;
        const QByteArray hb = reader.readAt(pos, 32);
        Header h;
        if (!readHeader(hb, 0, h))
            break;
        const qint64 body = pos + h.hdr;
        if (h.id == ID_CLUSTER) {
            clusterTc.reset();
            pos = body;
            continue;
        }
        if (h.unknown) {
            pos = body;
            continue;
        }
        if (h.id == ID_TIMESTAMP && h.size >= 1 && h.size <= 8) {
            clusterTc = readUint(bytes(hb), hb.size(), h.hdr, h.size);
        } else if (h.id == ID_SIMPLEBLOCK && qint64(h.size) <= kMaxSubBlock) {
            Vint trk;
            if (readVint(bytes(hb), hb.size(), h.hdr, false, trk) && hasTextTrack(int(trk.val))) {
                const QByteArray blk = reader.readAt(body, qint64(h.size));
                QMutexLocker lock(&m_mutex);
                if (blk.size() == qint64(h.size))
                    addBlockLocked(bytes(blk), 0, blk.size(), clusterTc, 0);
            }
        } else if (h.id == ID_BLOCKGROUP && qint64(h.size) <= kMaxSubBlock) {
            Header first;
            Vint trk;
            const bool isText = readHeader(bytes(hb), hb.size(), h.hdr, first) && first.id == ID_BLOCK &&
                                readVint(bytes(hb), hb.size(), h.hdr + first.hdr, false, trk) &&
                                hasTextTrack(int(trk.val));
            if (isText) {
                const QByteArray grp = reader.readAt(body, qint64(h.size));
                QMutexLocker lock(&m_mutex);
                if (grp.size() == qint64(h.size))
                    addBlockGroupLocked(bytes(grp), 0, grp.size(), clusterTc);
            }
        }
        pos = body + qint64(h.size);
    }
    return ScanResult::WalkComplete;
}
