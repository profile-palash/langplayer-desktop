#include "supportlog.h"

#include "plugins.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSysInfo>

SupportLog::SupportLog(QObject *parent)
    : QObject(parent)
{}

SupportLog *SupportLog::instance()
{
    static SupportLog log;
    return &log;
}

SupportLog *SupportLog::create(QQmlEngine *, QJSEngine *)
{
    QQmlEngine::setObjectOwnership(instance(), QQmlEngine::CppOwnership);
    return instance();
}

void SupportLog::add(const QString &reason)
{
    const QString clean = redact(reason).trimmed();
    if (clean.isEmpty())
        return;
    if (!m_reasons.isEmpty() && m_reasons.last().endsWith(clean))
        return;
    m_reasons << QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")) + u' ' + clean;
    while (m_reasons.size() > 30)
        m_reasons.removeFirst();
}

QString SupportLog::redact(const QString &text)
{
    QString out = text;
    const auto drop = [&out](const QString &pattern, const QString &replacement) {
        out.replace(QRegularExpression(pattern, QRegularExpression::CaseInsensitiveOption), replacement);
    };
    // Links, including video links.
    drop(QStringLiteral("\\b[a-z][a-z0-9+.-]*://\\S+"), QStringLiteral("[link]"));
    drop(QStringLiteral("\\bwww\\.\\S+"), QStringLiteral("[link]"));
    // Email addresses.
    drop(QStringLiteral("[\\w.+-]+@[\\w-]+(\\.[\\w-]+)+"), QStringLiteral("[email]"));
    // Keys, tokens and sign-in secrets: "key=...", "token: ...", long codes.
    drop(QStringLiteral(
             "\\b(api[_-]?key|key|token|secret|password|passwd|code|authorization|bearer)\\b\\s*[:=]?\\s*\\S+"),
         QStringLiteral("[hidden]"));
    drop(QStringLiteral("\\b[A-Za-z0-9_\\-]{24,}\\b"), QStringLiteral("[hidden]"));
    // Home folder and any file path or file name.
    const QString home = QDir::homePath();
    if (!home.isEmpty())
        out.replace(home, QStringLiteral("[home]"));
    drop(QStringLiteral("(^|[\\s\"'(=])(~|\\.{1,2})?/[^\\s\"')]+"), QStringLiteral("\\1[file]"));
    drop(QStringLiteral("\\b[A-Za-z]:\\\\[^\\s\"')]+"), QStringLiteral("[file]"));
    drop(QStringLiteral("\\b[\\w-]+\\.(mkv|mp4|webm|mov|avi|m4v|ts|srt|vtt|ass|ssa|mp3|m4a|flac|ogg|opus|wav|json|"
                        "sqlite|tar|zip|txt|part|bin|onnx)\\b"),
         QStringLiteral("[file]"));
    return out;
}

QString SupportLog::details() const
{
    QStringList lines;
    lines << QStringLiteral("LangPlayer %1").arg(QCoreApplication::applicationVersion());
    lines << QStringLiteral("System: %1 (%2)").arg(QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture());
    lines << QStringLiteral("Qt %1").arg(QString::fromLatin1(qVersion()));
    QStringList addons;
    for (const QVariant &item : Plugins::instance()->plugins()) {
        const QVariantMap p = item.toMap();
        addons << p.value(QStringLiteral("name")).toString() + u' ' + p.value(QStringLiteral("version")).toString();
    }
    lines << QStringLiteral("Add-ons: %1")
                 .arg(addons.isEmpty() ? QStringLiteral("none") : addons.join(QStringLiteral(", ")));
    lines << QStringLiteral("Recent problems:");
    if (m_reasons.isEmpty())
        lines << QStringLiteral("none");
    else
        lines << m_reasons;
    return redact(lines.join(u'\n'));
}

void SupportLog::copyDetails() const
{
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(details());
}

void supportLogAdd(const QString &reason)
{
    SupportLog::instance()->add(reason);
}
