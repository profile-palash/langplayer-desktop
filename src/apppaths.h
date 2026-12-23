#pragma once

#include <QString>

// User files (SQLite, AI models, backup scratch) live under QStandardPaths::AppDataLocation.
// That follows $XDG_DATA_HOME on Linux,
// so an update never replaces them. Settings stay in QSettings (XDG config / registry).
namespace AppPaths {

QString dataDir();
QString wordsDatabasePath();

} // namespace AppPaths
