#pragma once

#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

// One Context AI explanation for the word that was just clicked. The
// provider request code lives in the Context add-on only (issue #131);
// the add-on declares its own AI settings; core passes them to the
// add-on. The request stays off the playback path; the result arrives
// through signals.
class ContextAi : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by Session")
    Q_PROPERTY(QString text READ text NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QStringList lines READ lines NOTIFY changed)

public:
    explicit ContextAi(QObject *parent = nullptr);

    QString text() const { return m_text; }
    bool busy() const { return m_busy; }
    QString error() const { return m_error; }
    QStringList lines() const { return m_lines; }

    void explain(const QString &word, const QStringList &lines, const QString &studyLang, const QString &nativeLang);
    void clear();

signals:
    void changed();

private:
    void finish(int serial, const QString &text, const QString &error);
    QString m_text;
    QString m_error;
    QStringList m_lines;
    bool m_busy = false;
    int m_serial = 0;
};
