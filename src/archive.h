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
// SHA-256 check (#171): when required, a missing/malformed hash fails;
// install-from-file passes required=false (the user chose that file).
bool checksumOk(const QByteArray &bytes, const QString &expectedSha256, bool required);
// Write package files to a staging folder beside dest, then swap it in
// (#170): a failed/interrupted write keeps the previous install intact.
bool stageAndSwap(const QMap<QString, QByteArray> &files, const QString &prefix, const QString &dest,
                  const QString &entryFile, QString *error);

} // namespace Archive
