#pragma once

#include <QString>
#include <QStringList>

// The Context AI prompt. `{word}` and `{cues}` plus `{line1}`…`{line5}` are filled in
// when a subtitle word is clicked. Line 3 is always the cue that contained the word.
namespace ContextPrompt {

inline QString defaultTemplate()
{
    return QStringLiteral("In 2 short sentences, explain what '{word}' means in line 3 given the surrounding dialogue. "
                          "If used as an idiom or phrase, give its definition too.\n\n"
                          "{cues}");
}

// `cueTexts` is every cue in order. Slots before the start or after the end are blank so the
// clicked cue stays line 3.
QStringList contextWindow(const QStringList &cueTexts, int activeIndex);
QString render(const QString &tmpl, const QString &word, const QStringList &lines);

} // namespace ContextPrompt
