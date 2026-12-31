#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>

// Uncompressed ustar. Backup archives are small (a SQLite snapshot plus settings) and this
// keeps the reader and writer free of an extra compression library.
namespace Archive {

using File = QPair<QString, QByteArray>;

bool writeTar(const QString &path, const QList<File> &files, QString *error);
QList<File> readTar(const QByteArray &bytes, QString *error);
QList<File> readTarFile(const QString &path, QString *error);

// One file inside a zip package, located without reading its contents.
// Packages are streamed from disk (#185): a dictionary pack's database
// or an add-on's files are never held whole in memory, neither as the
// downloaded zip nor expanded. Only small entries (a manifest) are read
// into memory, through readZipEntry().
struct ZipEntry {
    QString name;
    quint16 method = 0; // 0 = stored, 8 = deflate
    quint32 compressedSize = 0;
    quint32 plainSize = 0;
    qint64 dataOffset = 0;
};

// List a zip file's entries (stored + deflate); rejects
// absolute/parent-escaping names, oversized entries and packages with
// too many files. A repeated name keeps its last entry, as before.
bool listZipEntries(const QString &path, QList<ZipEntry> *entries, QString *error);
// Read one small entry (a manifest) into memory. Entries over 16 MiB
// are refused here; large entries are extracted with stageAndSwapZip().
QByteArray readZipEntry(const QString &path, const ZipEntry &entry, QString *error);
// Extract the entries under prefix into a staging folder beside dest,
// streaming each file to disk, then swap it in (#170): a failed or
// interrupted write keeps the previous install intact.
bool stageAndSwapZip(const QString &zipPath, const QList<ZipEntry> &entries, const QString &prefix, const QString &dest,
                     const QString &entryFile, QString *error);
// SHA-256 check (#171): when required, a missing/malformed hash fails;
// install-from-file passes required=false (the user chose that file).
bool checksumOk(const QByteArray &bytes, const QString &expectedSha256, bool required);
// The same check for a hash computed while streaming a download to
// disk, so the bytes never have to be held in memory to verify them.
bool checksumMatches(const QString &sha256Hex, const QString &expectedSha256, bool required);
// SHA-256 of a file, read in chunks. Empty when the file cannot be read.
QString sha256OfFile(const QString &path);

} // namespace Archive
