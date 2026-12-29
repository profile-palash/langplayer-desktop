#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QUrl>
#include <QVector>

struct Cue {
    qint64 id = 0;
    qint64 startMs = 0;
    qint64 endMs = 0;
    QString text;
};
using CueList = QVector<Cue>;

struct Token {
    QString text;
    bool isWord = false;
};

namespace Subtitles {

qint64 parseTimestamp(QStringView raw);
QString formatMs(qint64 ms);

// Strips markup (HTML-ish tags in SRT/VTT, override blocks in ASS) and blank lines.
QString cleanText(const QString &raw, bool ass);
// Matroska stores ASS events as "ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text".
QString stripAssBlockPrefix(const QString &event);

CueList parseSrtOrVtt(const QString &text);
CueList parseAss(const QString &text);
CueList parse(const QString &text, const QString &fileName);

// Some sources hand out subtitles as an HLS playlist instead of one file
// (YouTube auto-generated captions do). Returns the segment URLs to fetch
// and concatenate when text is such a playlist, empty otherwise. Only
// http/https segments are returned, resolved against the playlist URL.
QStringList hlsSegmentUrls(const QString &text, const QUrl &playlistUrl);

// Decodes a subtitle file: honours a BOM, prefers UTF-8, falls back to the system codepage.
QString decode(const QByteArray &bytes);

// Index of the cue on screen at timeMs, or -1. With overlapping cues the latest one wins.
int findCueAt(const CueList &cues, qint64 timeMs);

// Splits one line into words and the text between them (Unicode word boundaries, UAX #29).
QVector<Token> tokenize(const QString &line);

// Rich text for a Qt Quick Text item: every word is a link whose href is its word index.
QString wordHtml(const QString &text, int hoveredIndex, const QString &highlightColor, const QString &textColor);
QString wordAt(const QString &text, int index);

} // namespace Subtitles
