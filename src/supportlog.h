#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

// The last technical reasons, kept in memory only, for
// "Copy details for support" in Help & about.
class SupportLog : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    explicit SupportLog(QObject *parent = nullptr);
    static SupportLog *instance();
    static SupportLog *create(QQmlEngine *, QJSEngine *);

    void add(const QString &reason);
    Q_INVOKABLE QString details() const;
    Q_INVOKABLE void copyDetails() const;
    static QString redact(const QString &text);

private:
    QStringList m_reasons;
};
