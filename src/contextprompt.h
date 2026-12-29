#pragma once

#include <QStringList>

// The five dialogue lines sent with a clicked word. Line 3 is always the
// cue that contained the word; slots before the start or after the end
// are blank. What is asked about the word (prompt, provider, model) is
// the Context add-on's own setting, not core's (issue #132).
namespace ContextPrompt {

// `cueTexts` is every cue in order.
QStringList contextWindow(const QStringList &cueTexts, int activeIndex);

} // namespace ContextPrompt
