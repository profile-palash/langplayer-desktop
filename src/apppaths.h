#pragma once

#include <QString>

// User files (SQLite, AI models, backup scratch) live under QStandardPaths::AppDataLocation.
// That follows $XDG_DATA_HOME outside a sandbox and ~/.var/app/<id>/data inside Flatpak,
// so an update never replaces them. Settings stay in QSettings (XDG config / registry).
namespace AppPaths {

QString dataDir();
QString wordsDatabasePath();

} // namespace AppPaths
