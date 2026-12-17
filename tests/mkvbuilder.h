#pragma once

// Writes small Matroska files for the tests: an EBML header, Info, Tracks, Clusters with subtitle
// BlockGroups (and filler video SimpleBlocks), and optionally a SeekHead and a Cues index.

#include <QByteArray>
#include <QString>
#include <QVector>

#include <zlib.h>

namespace Mkv {

inline QByteArray id(quint32 v)
{
    QByteArray out;
    for (int shift = 24; shift >= 0; shift -= 8) {
        if (out.isEmpty() && ((v >> shift) & 0xff) == 0)
            continue;
        out.append(char((v >> shift) & 0xff));
    }
    return out;
}

inline QByteArray size(quint64 v)
{
    for (int len = 1; len <= 8; ++len) {
        if (v < (quint64(1) << (7 * len)) - 1) {
            QByteArray out(len, 0);
            for (int i = len - 1; i >= 0; --i) {
                out[i] = char(v & 0xff);
                v >>= 8;
            }
            out[0] = char(out[0] | char(0x80 >> (len - 1)));
            return out;
        }
    }
    return {};
}

inline QByteArray uintBytes(quint64 v, int width = 0)
{
    QByteArray out;
    do {
        out.prepend(char(v & 0xff));
        v >>= 8;
    } while (v);
    while (out.size() < width)
        out.prepend('\0');
    return out;
}

inline QByteArray el(quint32 elementId, const QByteArray &body)
{
    return id(elementId) + size(quint64(body.size())) + body;
}
inline QByteArray u(quint32 elementId, quint64 v, int width = 0)
{
    return el(elementId, uintBytes(v, width));
}
inline QByteArray s(quint32 elementId, const QByteArray &v)
{
    return el(elementId, v);
}

inline QByteArray zlibCompress(const QByteArray &in)
{
    uLongf len = compressBound(uLong(in.size()));
    QByteArray out(int(len), 0);
    compress(reinterpret_cast<Bytef *>(out.data()), &len, reinterpret_cast<const Bytef *>(in.constData()),
             uLong(in.size()));
    out.resize(int(len));
    return out;
}

struct Sub {
    qint64 startMs;
    qint64 durMs;
    QByteArray text;
};

struct Options {
    QByteArray codec = "S_TEXT/UTF8";
    int subTrack = 2;
    bool withIndex = true; // SeekHead + Cues at the end
    bool relativePositions = true;
    int compression = -1;   // -1 none, 0 zlib, 3 header stripping
    QByteArray stripped;    // header-stripping prefix
    int clusterMs = 2000;   // one cluster per this many ms
    int fillerBytes = 3000; // video bytes per cluster, so clusters are not tiny
};

struct Built {
    QByteArray data;
    qint64 segmentData = 0;
    QVector<qint64> clusterOffsets; // absolute
};

// Timestamps use the default TimecodeScale (1 ms per tick).
inline Built build(const QVector<Sub> &subs, const Options &o = {})
{
    const QByteArray ebml = el(0x1a45dfa3, u(0x4286, 1) + s(0x4282, "matroska") + u(0x4287, 4) + u(0x4285, 2));

    QByteArray encodings;
    if (o.compression >= 0) {
        QByteArray comp = u(0x4254, quint64(o.compression));
        if (o.compression == 3)
            comp += s(0x4255, o.stripped);
        encodings = el(0x6d80, el(0x6240, u(0x5031, 0) + u(0x5032, 1) + el(0x5034, comp)));
    }
    const QByteArray info = el(0x1549a966, u(0x2ad7b1, 1000000) + s(0x4d80, "tests"));
    const QByteArray tracks =
        el(0x1654ae6b, el(0xae, u(0xd7, 1) + u(0x73c5, 1) + u(0x83, 1) + s(0x86, "V_UNCOMPRESSED")) +
                           el(0xae, u(0xd7, quint64(o.subTrack)) + u(0x73c5, 2) + u(0x83, 0x11) + s(0x86, o.codec) +
                                        s(0x22b59c, "eng") + encodings));

    // Clusters, each holding the subtitles that start inside it.
    qint64 lastMs = 0;
    for (const Sub &sub : subs)
        lastMs = std::max(lastMs, sub.startMs + sub.durMs);
    struct CueRef {
        qint64 time, dur, cluster, relative;
    };
    QVector<QByteArray> clusters;
    QVector<CueRef> refs; // cluster offsets relative to the first cluster, fixed up below
    qint64 clusterRel = 0;
    for (qint64 tc = 0; tc <= lastMs; tc += o.clusterMs) {
        QByteArray body = u(0xe7, quint64(tc));
        QByteArray video(o.fillerBytes, 'v');
        body += el(0xa3, size(1) + QByteArray("\x00\x00\x80", 3) + video);
        for (const Sub &sub : subs) {
            if (sub.startMs < tc || sub.startMs >= tc + o.clusterMs)
                continue;
            QByteArray payload = sub.text;
            if (o.compression == 0)
                payload = zlibCompress(payload);
            else if (o.compression == 3 && payload.startsWith(o.stripped))
                payload = payload.mid(o.stripped.size());
            const qint16 rel = qint16(sub.startMs - tc);
            QByteArray block = size(quint64(o.subTrack));
            block.append(char((rel >> 8) & 0xff)).append(char(rel & 0xff)).append('\0');
            block += payload;
            refs << CueRef{sub.startMs, sub.durMs, clusterRel, body.size()};
            body += el(0xa0, el(0xa1, block) + u(0x9b, quint64(sub.durMs)));
        }
        const QByteArray cluster = el(0x1f43b675, body);
        clusters << cluster;
        clusterRel += cluster.size();
    }

    // SeekHead entries use fixed-width positions, so its size does not depend on them.
    auto seekHead = [&](qint64 infoPos, qint64 tracksPos, qint64 cuesPos) {
        auto seek = [](quint32 target, qint64 pos) {
            return el(0x4dbb, s(0x53ab, id(target)) + u(0x53ac, quint64(pos), 8));
        };
        return el(0x114d9b74, seek(0x1549a966, infoPos) + seek(0x1654ae6b, tracksPos) + seek(0x1c53bb6b, cuesPos));
    };
    const qint64 headSize = o.withIndex ? seekHead(0, 0, 0).size() : 0;
    const qint64 infoPos = headSize;
    const qint64 tracksPos = infoPos + info.size();
    const qint64 firstCluster = tracksPos + tracks.size();
    const qint64 cuesPos = firstCluster + clusterRel;

    QByteArray cues;
    if (o.withIndex) {
        QByteArray points;
        for (const CueRef &r : refs) {
            QByteArray pos = u(0xf7, quint64(o.subTrack)) + u(0xf1, quint64(firstCluster + r.cluster));
            if (o.relativePositions)
                pos += u(0xf0, quint64(r.relative));
            pos += u(0xb2, quint64(r.dur));
            points += el(0xbb, u(0xb3, quint64(r.time)) + el(0xb7, pos));
        }
        cues = el(0x1c53bb6b, points);
    }

    QByteArray segBody;
    if (o.withIndex)
        segBody += seekHead(infoPos, tracksPos, cuesPos);
    segBody += info + tracks;
    for (const QByteArray &c : clusters)
        segBody += c;
    segBody += cues;

    Built out;
    const QByteArray segHeader = id(0x18538067) + size(quint64(segBody.size()));
    out.segmentData = ebml.size() + segHeader.size();
    out.data = ebml + segHeader + segBody;
    qint64 at = out.segmentData + firstCluster;
    for (const QByteArray &c : clusters) {
        out.clusterOffsets << at;
        at += c.size();
    }
    return out;
}

} // namespace Mkv
