#pragma once

#include <QSqlDatabase>
#include <QString>

// Shared SQLite setup for the one database file LangPlayer keeps
// (saved words + watch history, issue #186). Both connections to that
// file must agree on these settings: before this helper the history
// connection set WAL/synchronous while the word-list connection set
// only foreign_keys, and neither set a busy timeout, so a write from
// one could fail at once with SQLITE_BUSY while the other held the
// database.
namespace Database {

// Open (or return the already open) connection `connectionName` to the
// database at `path`, applying the shared settings:
//   journal_mode=WAL, synchronous=NORMAL, busy_timeout=5000,
//   foreign_keys=ON.
// WAL is stored in the database file itself, so existing databases are
// converted in place on first open; no rows move. Returns a database
// whose isOpen() is false when the file cannot be opened.
QSqlDatabase open(const QString &path, const QString &connectionName);

} // namespace Database
