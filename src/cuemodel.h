#pragma once

#include "subtitles.h"

#include <QAbstractListModel>
#include <QHash>
#include <QtQml/qqmlregistration.h>

// The transcript: the selected subtitle track's cues, with translations as they arrive.
// setCues() patches the rows that changed, so the transcript keeps its scroll position while
// cues stream in.
class CueModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by Session")
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Roles { IdRole = Qt::UserRole + 1, StartRole, EndRole, TextRole, TranslationRole, TimeRole };

    explicit CueModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_cues.size()); }
    const CueList &cues() const { return m_cues; }
    void setCues(const CueList &cues);
    void setTranslation(qint64 id, const QString &text);
    // Replace every translation at once (one dataChanged for the list).
    void setTranslations(const QHash<qint64, QString> &translations);
    void clearTranslations();

signals:
    void countChanged();

private:
    CueList m_cues;
    QHash<qint64, QString> m_translations;
    QHash<qint64, int> m_rowById; // cue id -> transcript row, for per-line updates (#175)
};
