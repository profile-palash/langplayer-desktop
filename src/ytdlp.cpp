#include "ytdlp.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QUrl>

namespace {
bool usable(const QString &path)
{
    const QFileInfo info(path);
    return info.isFile() && info.isExecutable();
}
} // namespace

QString YtDlp::find()
{
    const QString override = qEnvironmentVariable("LANGPLAYER_YTDLP_PATH");
    if (!override.isEmpty())
        return usable(override) ? QFileInfo(override).absoluteFilePath() : QString();

    for (const QString &name : {QStringLiteral("yt-dlp"), QStringLiteral("yt-dlp.exe")}) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty())
            return found;
    }

    const QString home = QDir::homePath();
    QStringList dirs = {home + QStringLiteral("/.local/bin"), QStringLiteral("/usr/local/bin"),
                        QStringLiteral("/opt/homebrew/bin"),  QStringLiteral("/usr/bin"),
                        QStringLiteral("/snap/bin"),          home + QStringLiteral("/.local/share/pipx/bin")};
#ifdef Q_OS_WIN
    const QString local = qEnvironmentVariable("LOCALAPPDATA");
    const QString profile = qEnvironmentVariable("USERPROFILE");
    dirs += {profile + QStringLiteral("/scoop/shims"), QStringLiteral("C:/ProgramData/chocolatey/bin"),
             local + QStringLiteral("/Microsoft/WinGet/Links")};
    const QDir python(local + QStringLiteral("/Programs/Python"));
    for (const QString &entry : python.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        dirs << python.filePath(entry + QStringLiteral("/Scripts"));
    dirs << local + QStringLiteral("/Programs/Python/Python312/Scripts")
         << qEnvironmentVariable("APPDATA") + QStringLiteral("/Python/Python312/Scripts");
#endif
    for (const QString &dir : dirs) {
        for (const QString &name : {QStringLiteral("yt-dlp"), QStringLiteral("yt-dlp.exe")}) {
            const QString candidate = QDir(dir).filePath(name);
            if (usable(candidate))
                return candidate;
        }
    }
    return {};
}

bool YtDlp::needsYtDlp(const QString &url)
{
    // Only YouTube links get the install message, and only when the user tries to
    // open one. Nothing is shown at startup, in settings, or for other links.
    const QString host = QUrl(url).host().toLower();
    return host == u"youtube.com" || host.endsWith(u".youtube.com") || host == u"youtu.be" ||
           host == u"youtube-nocookie.com" || host.endsWith(u".youtube-nocookie.com");
}
