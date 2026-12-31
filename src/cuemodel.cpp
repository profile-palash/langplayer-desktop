#include "cuemodel.h"

CueModel::CueModel(QObject *parent)
    : QAbstractListModel(parent)
{}

int CueModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_cues.size());
}

QVariant CueModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_cues.size())
        return {};
    const Cue &cue = m_cues[index.row()];
    switch (role) {
    case IdRole:
        return cue.id;
    case StartRole:
        return cue.startMs;
    case EndRole:
        return cue.endMs;
    case Qt::DisplayRole:
    case TextRole:
        return cue.text;
    case TranslationRole:
        return m_translations.value(cue.id);
    case TimeRole:
        return Subtitles::formatMs(cue.startMs);
    default:
        return {};
    }
}

QHash<int, QByteArray> CueModel::roleNames() const
{
    return {
        {IdRole, "cueId"},     {StartRole, "startMs"},           {EndRole, "endMs"},
        {TextRole, "cueText"}, {TranslationRole, "translation"}, {TimeRole, "timeLabel"},
    };
}

void CueModel::setCues(const CueList &cues)
{
    // Common prefix and suffix stay untouched, so one cue inserted,
    // removed or edited in the middle of a long transcript only
    // touches that row's delegate instead of tearing down and
    // reinserting everything after it (#187). Cues streaming in at
    // the end are the prefix-only case, as before.
    const int oldCount = int(m_cues.size());
    const int newCount = int(cues.size());
    const auto sameCue = [](const Cue &a, const Cue &b) {
        return a.id == b.id && a.startMs == b.startMs && a.endMs == b.endMs && a.text == b.text;
    };
    int prefix = 0;
    while (prefix < oldCount && prefix < newCount && sameCue(m_cues[prefix], cues[prefix]))
        ++prefix;
    int suffix = 0;
    while (suffix < oldCount - prefix && suffix < newCount - prefix &&
           sameCue(m_cues[oldCount - 1 - suffix], cues[newCount - 1 - suffix]))
        ++suffix;
    const int oldMiddle = oldCount - prefix - suffix;
    const int newMiddle = newCount - prefix - suffix;
    if (oldMiddle == 0 && newMiddle == 0)
        return;

    if (oldMiddle == newMiddle) {
        // Same row count: update the changed rows in place.
        for (int i = 0; i < oldMiddle; ++i) {
            if (sameCue(m_cues[prefix + i], cues[prefix + i]))
                continue;
            m_cues[prefix + i] = cues[prefix + i];
            const QModelIndex idx = index(prefix + i);
            emit dataChanged(idx, idx);
        }
    } else {
        if (oldMiddle > 0) {
            beginRemoveRows({}, prefix, prefix + oldMiddle - 1);
            m_cues.remove(prefix, oldMiddle);
            endRemoveRows();
        }
        if (newMiddle > 0) {
            beginInsertRows({}, prefix, prefix + newMiddle - 1);
            for (int i = 0; i < newMiddle; ++i)
                m_cues.insert(prefix + i, cues[prefix + i]);
            endInsertRows();
        }
    }
    m_rowById.clear();
    for (int i = 0; i < m_cues.size(); ++i)
        m_rowById.insert(m_cues[i].id, i);
    if (oldCount != newCount)
        emit countChanged();
}

void CueModel::setTranslation(qint64 id, const QString &text)
{
    m_translations.insert(id, text);
    const auto it = m_rowById.constFind(id);
    if (it != m_rowById.cend()) {
        const QModelIndex idx = index(it.value());
        emit dataChanged(idx, idx, {TranslationRole});
    }
}

void CueModel::clearTranslations()
{
    if (m_translations.isEmpty())
        return;
    m_translations.clear();
    if (!m_cues.isEmpty())
        emit dataChanged(index(0), index(int(m_cues.size()) - 1), {TranslationRole});
}

void CueModel::setTranslations(const QHash<qint64, QString> &translations)
{
    if (m_translations == translations)
        return;
    m_translations = translations;
    if (!m_cues.isEmpty())
        emit dataChanged(index(0), index(int(m_cues.size()) - 1), {TranslationRole});
}
