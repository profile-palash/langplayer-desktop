#pragma once

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QPair>
#include <QString>

// Uncompressed ustar. Backup archives are small (a SQLite snapshot plus settings) and this
// keeps the reader and writer free of an extra compression library.
namespace Archive {

using File = QPair<QString, QByteArray>;

bool writeTar(const QString &path, const QList<File> &files, QString *error);
QList<File> readTar(const QByteArray &bytes, QString *error);
QList<File> readTarFile(const QString &path, QString *error);
// Minimal zip reader (stored + deflate); rejects absolute/parent-escaping names.
QMap<QString, QByteArray> readZip(const QByteArray &zip, QString *error);

} // namespace Archive
