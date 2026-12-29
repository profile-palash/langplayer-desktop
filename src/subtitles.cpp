#include "subtitles.h"

#include <QRegularExpression>
#include <QStringDecoder>
#include <QTextBoundaryFinder>

#include <algorithm>

namespace Subtitles {

qint64 parseTimestamp(QStringView raw)
{
    QString s = raw.trimmed().toString();
    s.replace(u',', u'.');
    const QStringList parts = s.split(u':');
    double seconds = 0;
    if (parts.size() == 3)
        seconds = parts[0].toDouble() * 3600 + parts[1].toDouble() * 60 + parts[2].toDouble();
    else if (parts.size() == 2)
        seconds = parts[0].toDouble() * 60 + parts[1].toDouble();
    else
        return 0;
    return qRound64(seconds * 1000);
}

QString formatMs(qint64 ms)
{
    const qint64 total = std::max<qint64>(0, ms) / 1000;
    const qint64 h = total / 3600;
    const qint64 m = (total % 3600) / 60;
    const qint64 s = total % 60;
    auto two = [](qint64 v) { return QString::number(v).rightJustified(2, u'0'); };
    return h > 0 ? two(h) + u':' + two(m) + u':' + two(s) : two(m) + u':' + two(s);
}

QString cleanText(const QString &raw, bool ass)
{
    static const QRegularExpression assOverride(QStringLiteral("\\{\\\\[^}]*\\}"));
    static const QRegularExpression htmlTag(QStringLiteral("<[^>]+>"));

    QString text = raw;
    while (text.endsWith(QChar(0)))
        text.chop(1);
    text.remove(assOverride);
    if (ass) {
        text.replace(QStringLiteral("\\N"), QStringLiteral("\n"), Qt::CaseInsensitive);
        text.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
        text.replace(QStringLiteral("\\h"), QStringLiteral(" "));
    } else {
        text.remove(htmlTag);
        text.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
        text.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
        text.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
        text.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    }
    text.replace(QStringLiteral("\r"), QString());

    QStringList lines;
    for (const QString &line : text.split(u'\n')) {
        const QString t = line.trimmed();
        if (!t.isEmpty())
            lines << t;
    }
    return lines.join(u'\n');
}

QString stripAssBlockPrefix(const QString &event)
{
    qsizetype idx = -1;
    for (int n = 0; n < 8; ++n) {
        idx = event.indexOf(u',', idx + 1);
        if (idx < 0)
            return event;
    }
    return event.mid(idx + 1);
}

static QString normalizeNewlines(QString text)
{
    if (text.startsWith(QChar(0xFEFF)))
        text.remove(0, 1);
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(u'\r', u'\n');
    return text;
}

static void sortAndNumber(CueList &cues)
{
    std::stable_sort(cues.begin(), cues.end(), [](const Cue &a, const Cue &b) { return a.startMs < b.startMs; });
    for (int i = 0; i < cues.size(); ++i)
        cues[i].id = i + 1;
}

CueList parseSrtOrVtt(const QString &input)
{
    static const QRegularExpression blankLines(QStringLiteral("\\n{2,}"));
    static const QRegularExpression header(QStringLiteral("^(WEBVTT|NOTE|STYLE|REGION)\\b"),
                                           QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression whitespace(QStringLiteral("\\s+"));

    CueList cues;
    const QString text = normalizeNewlines(input);
    for (const QString &block : text.split(blankLines, Qt::SkipEmptyParts)) {
        QStringList lines;
        for (const QString &l : block.split(u'\n')) {
            const QString t = l.trimmed();
            if (!t.isEmpty())
                lines << t;
        }
        if (lines.isEmpty() || header.match(lines.first()).hasMatch())
            continue;
        const auto timeIdx = std::find_if(lines.cbegin(), lines.cend(),
                                          [](const QString &l) { return l.contains(QStringLiteral("-->")); });
        if (timeIdx == lines.cend())
            continue;
        const QStringList halves = timeIdx->split(QStringLiteral("-->"));
        if (halves.size() < 2)
            continue;
        const QString rawEnd = halves[1].trimmed().split(whitespace).value(0);
        Cue cue;
        cue.startMs = parseTimestamp(halves[0]);
        cue.endMs = std::max(cue.startMs + 400, parseTimestamp(rawEnd));
        const QStringList body(timeIdx + 1, lines.cend());
        cue.text = cleanText(body.join(u'\n'), false);
        if (!cue.text.isEmpty())
            cues << cue;
    }
    sortAndNumber(cues);
    return cues;
}

CueList parseAss(const QString &input)
{
    QStringList columns = {QStringLiteral("Layer"),   QStringLiteral("Start"),   QStringLiteral("End"),
                           QStringLiteral("Style"),   QStringLiteral("Name"),    QStringLiteral("MarginL"),
                           QStringLiteral("MarginR"), QStringLiteral("MarginV"), QStringLiteral("Effect"),
                           QStringLiteral("Text")};
    bool inEvents = false;
    CueList cues;
    for (const QString &line : normalizeNewlines(input).split(u'\n')) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(u'[')) {
            inEvents = trimmed.compare(QStringLiteral("[Events]"), Qt::CaseInsensitive) == 0;
            continue;
        }
        if (inEvents && trimmed.startsWith(QStringLiteral("Format:"))) {
            columns.clear();
            for (const QString &c : trimmed.mid(7).split(u','))
                columns << c.trimmed();
            continue;
        }
        if (!trimmed.startsWith(QStringLiteral("Dialogue:")))
            continue;
        const QString raw = trimmed.mid(9).trimmed();
        QStringList parts;
        qsizetype cursor = 0;
        for (int i = 0; i < columns.size() - 1; ++i) {
            const qsizetype comma = raw.indexOf(u',', cursor);
            if (comma < 0)
                break;
            parts << raw.mid(cursor, comma - cursor).trimmed();
            cursor = comma + 1;
        }
        parts << raw.mid(cursor);

        const auto startIdx = columns.indexOf(QStringLiteral("Start"));
        const auto endIdx = columns.indexOf(QStringLiteral("End"));
        const auto textIdx = columns.indexOf(QStringLiteral("Text"));
        if (startIdx < 0 || endIdx < 0 || textIdx < 0 || textIdx >= parts.size())
            continue;
        Cue cue;
        cue.startMs = parseTimestamp(parts.value(startIdx));
        cue.endMs = std::max(cue.startMs + 400, parseTimestamp(parts.value(endIdx)));
        cue.text = cleanText(parts.value(textIdx), true);
        if (!cue.text.isEmpty())
            cues << cue;
    }
    sortAndNumber(cues);
    return cues;
}

CueList parse(const QString &text, const QString &fileName)
{
    const QString lower = fileName.toLower();
    if (lower.endsWith(QStringLiteral(".ass")) || lower.endsWith(QStringLiteral(".ssa")) ||
        text.contains(QStringLiteral("[Events]")))
        return parseAss(text);
    return parseSrtOrVtt(text);
}

QStringList hlsSegmentUrls(const QString &text, const QUrl &playlistUrl)
{
    const QString normalized = normalizeNewlines(text);
    if (!normalized.trimmed().startsWith(QStringLiteral("#EXTM3U")))
        return {};
    QStringList urls;
    for (const QString &line : normalized.split(u'\n')) {
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(u'#'))
            continue;
        const QUrl resolved = playlistUrl.resolved(QUrl(trimmed));
        if (resolved.scheme() == QStringLiteral("http") || resolved.scheme() == QStringLiteral("https"))
            urls << resolved.toString();
    }
    return urls;
}

QString decode(const QByteArray &bytes)
{
    if (auto bom = QStringConverter::encodingForData(bytes)) {
        QStringDecoder decoder(*bom);
        return decoder(bytes);
    }
    QStringDecoder utf8(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    QString text = utf8(bytes);
    if (!utf8.hasError())
        return text;
    QStringDecoder system(QStringConverter::System);
    return system(bytes);
}

int findCueAt(const CueList &cues, qint64 t)
{
    int lo = 0;
    int hi = int(cues.size()) - 1;
    int found = -1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (cues[mid].startMs <= t) {
            found = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    for (int i = found; i >= 0 && i > found - 4; --i) {
        if (t <= cues[i].endMs)
            return i;
    }
    return -1;
}

QVector<Token> tokenize(const QString &line)
{
    QVector<Token> tokens;
    if (line.isEmpty())
        return tokens;
    QTextBoundaryFinder finder(QTextBoundaryFinder::Word, line);
    qsizetype prev = 0;
    while (finder.toNextBoundary() != -1) {
        const qsizetype next = finder.position();
        if (next <= prev)
            continue;
        Token tok;
        tok.text = line.mid(prev, next - prev);
        tok.isWord = std::any_of(tok.text.cbegin(), tok.text.cend(), [](QChar c) { return c.isLetterOrNumber(); });
        tokens << tok;
        prev = next;
    }
    if (prev < line.size())
        tokens << Token{line.mid(prev), false};
    return tokens;
}

QString wordHtml(const QString &text, int hoveredIndex, const QString &highlightColor, const QString &textColor)
{
    // Rich text paints links in the palette's link colour unless the anchor says otherwise.
    const QString open = QStringLiteral("\" style=\"text-decoration:none;color:") + textColor + QStringLiteral("\">");
    QString out;
    int index = 0;
    const QStringList lines = text.split(u'\n');
    for (int li = 0; li < lines.size(); ++li) {
        if (li > 0)
            out += QStringLiteral("<br/>");
        for (const Token &tok : tokenize(lines[li])) {
            const QString escaped = tok.text.toHtmlEscaped();
            if (!tok.isWord) {
                out += escaped;
                continue;
            }
            out += QStringLiteral("<a href=\"") + QString::number(index) + open;
            if (index == hoveredIndex)
                out += QStringLiteral("<span style=\"background-color:") + highlightColor + QStringLiteral("\">") +
                       escaped + QStringLiteral("</span>");
            else
                out += escaped;
            out += QStringLiteral("</a>");
            ++index;
        }
    }
    return out;
}

QString wordAt(const QString &text, int wanted)
{
    int index = 0;
    for (const QString &line : text.split(u'\n')) {
        for (const Token &tok : tokenize(line)) {
            if (!tok.isWord)
                continue;
            if (index == wanted)
                return tok.text;
            ++index;
        }
    }
    return {};
}

} // namespace Subtitles
