#include "apppaths.h"

#include <QDir>
#include <QStandardPaths>

namespace AppPaths {

QString dataDir()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir;
}

QString wordsDatabasePath()
{
    return dataDir() + QStringLiteral("/words.sqlite");
}

} // namespace AppPaths
