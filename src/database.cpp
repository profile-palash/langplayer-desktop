#include "database.h"

#include <QDir>
#include <QFileInfo>
#include <QSqlQuery>

QSqlDatabase Database::open(const QString &path, const QString &connectionName)
{
    if (QSqlDatabase::contains(connectionName)) {
        QSqlDatabase existing = QSqlDatabase::database(connectionName, false);
        if (existing.isOpen() && existing.databaseName() == path)
            return existing;
        // Same name, different file (tests switch profiles): reopen.
        existing.close();
        QSqlDatabase::removeDatabase(connectionName);
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
    db.setDatabaseName(path);
    // Wait for a competing writer instead of failing at once; the
    // word-list and history connections (and a backup restore) can
    // briefly hold the same file.
    db.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000"));
    if (!db.open())
        return db;
    QSqlQuery pragma(db);
    pragma.exec(QStringLiteral("PRAGMA journal_mode = WAL"));
    pragma.exec(QStringLiteral("PRAGMA synchronous = NORMAL"));
    pragma.exec(QStringLiteral("PRAGMA busy_timeout = 5000"));
    pragma.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    return db;
}
