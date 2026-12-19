#include "contextprompt.h"

namespace ContextPrompt {

QStringList contextWindow(const QStringList &cueTexts, int activeIndex)
{
    QStringList lines;
    lines.reserve(5);
    for (int slot = 0; slot < 5; ++slot) {
        const int idx = activeIndex - 2 + slot;
        if (activeIndex >= 0 && idx >= 0 && idx < cueTexts.size())
            lines << cueTexts.at(idx);
        else
            lines << QString();
    }
    return lines;
}

QString render(const QString &tmpl, const QString &word, const QStringList &linesIn)
{
    QStringList lines = linesIn;
    while (lines.size() < 5)
        lines << QString();
    if (lines.size() > 5)
        lines = lines.mid(0, 5);

    QString cues;
    for (int i = 0; i < 5; ++i) {
        if (i)
            cues += u'\n';
        cues += QString::number(i + 1) + QStringLiteral(". ") + lines.at(i);
    }

    QString out = tmpl.isEmpty() ? defaultTemplate() : tmpl;
    const bool templateIncludesCues =
        out.contains(QStringLiteral("{cues}")) || out.contains(QStringLiteral("{line1}")) ||
        out.contains(QStringLiteral("{line2}")) || out.contains(QStringLiteral("{line3}")) ||
        out.contains(QStringLiteral("{line4}")) || out.contains(QStringLiteral("{line5}"));
    out.replace(QStringLiteral("{word}"), word);
    out.replace(QStringLiteral("{cues}"), cues);
    for (int i = 0; i < 5; ++i)
        out.replace(QStringLiteral("{line%1}").arg(i + 1), lines.at(i));
    // A saved template from before {cues} was in the default still has to carry the five lines,
    // or the model only sees the instruction and asks for the dialogue.
    if (!templateIncludesCues) {
        out += QStringLiteral("\n\nSurrounding dialogue (line 3 is the subtitle that contains the word):\n");
        out += cues;
    }
    return out;
}

} // namespace ContextPrompt
