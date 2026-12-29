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

} // namespace ContextPrompt
