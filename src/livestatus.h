#pragma once

#include <QString>
#include <QtGlobal>
#include <QVariantMap>

void supportLogAdd(const QString &reason);

// One live message ("Downloading the Bangla voice…") for the status line
// beside Close in Settings (qml/StatusLine.qml). Services say what kind of
// message it is, so the line never has to guess from the words.
struct LiveStatus {
    enum class Kind {
        Done,    // finished: clears itself after a while
        Working, // stays until the job ends
        Problem  // stays until replaced or dismissed
    };

    QString text;
    Kind kind = Kind::Done;
    // 0-100, or -1 when the size is not known.
    int percent = -1;
    // Changes with every message, so the same words said twice still
    // count as new. Progress alone does not change it.
    int serial = 0;

    void set(const QString &newText, Kind newKind)
    {
        static int lastSerial = 0;
        text = newText;
        kind = newKind;
        percent = -1;
        serial = ++lastSerial;
        if (newKind == Kind::Problem)
            supportLogAdd(newText);
    }

    // True when the shown number changed. It never goes back, and 100 is
    // left for the message that says the job is done.
    bool setProgress(qint64 received, qint64 total)
    {
        if (kind != Kind::Working || total <= 0 || received < 0)
            return false;
        const int now = int(qBound(qint64(0), received * 100 / total, qint64(99)));
        if (now <= percent)
            return false;
        percent = now;
        return true;
    }

    QVariantMap toMap() const
    {
        return {{QStringLiteral("text"), text},
                {QStringLiteral("busy"), kind == Kind::Working},
                {QStringLiteral("problem"), kind == Kind::Problem},
                {QStringLiteral("percent"), percent},
                {QStringLiteral("serial"), serial}};
    }
};
