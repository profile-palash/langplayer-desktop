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
    int k = 0;
    while (k < m_cues.size() && k < cues.size() && m_cues[k].id == cues[k].id && m_cues[k].text == cues[k].text)
        ++k;
    const int oldCount = int(m_cues.size());
    if (k == oldCount && k == cues.size())
        return;

    // Rows before k are unchanged; replace the rest (new cues usually land at or near the end).
    if (k < oldCount) {
        beginRemoveRows({}, k, oldCount - 1);
        m_cues.resize(k);
        endRemoveRows();
    }
    if (k < cues.size()) {
        beginInsertRows({}, k, int(cues.size()) - 1);
        for (int i = k; i < cues.size(); ++i)
            m_cues << cues[i];
        endInsertRows();
    }
    emit countChanged();
}

void CueModel::setTranslation(qint64 id, const QString &text)
{
    m_translations.insert(id, text);
    for (int i = 0; i < m_cues.size(); ++i) {
        if (m_cues[i].id == id) {
            const QModelIndex idx = index(i);
            emit dataChanged(idx, idx, {TranslationRole});
            break;
        }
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
