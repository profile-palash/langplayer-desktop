#include "archive.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>

#include <zlib.h>

#include <cstring>

namespace Archive {
namespace {

constexpr int kBlock = 512;

void putOctal(char *dst, int width, quint64 value)
{
    // Traditional ustar: octal digits, NUL terminated, width includes the NUL.
    const QByteArray text = QByteArray::number(value, 8);
    const int digits = width - 1;
    for (int i = 0; i < digits; ++i)
        dst[i] = '0';
    const int start = qMax(0, digits - text.size());
    for (int i = 0; i < text.size() && start + i < digits; ++i)
        dst[start + i] = text.at(i);
    dst[width - 1] = '\0';
}

QByteArray headerFor(const QString &name, const QByteArray &data)
{
    QByteArray block(kBlock, '\0');
    const QByteArray raw = name.toUtf8().left(100);
    memcpy(block.data(), raw.constData(), size_t(raw.size()));
    putOctal(block.data() + 100, 8, 0644);
    putOctal(block.data() + 108, 8, 0);
    putOctal(block.data() + 116, 8, 0);
    putOctal(block.data() + 124, 12, quint64(data.size()));
    putOctal(block.data() + 136, 12, 0);
    memset(block.data() + 148, ' ', 8);
    block[156] = '0';
    memcpy(block.data() + 257, "ustar", 5);
    memcpy(block.data() + 263, "00", 2);

    unsigned sum = 0;
    for (unsigned char c : block)
        sum += c;
    // Six octal digits, a NUL and a space, which is what readers expect.
    const QByteArray chk = QByteArray::number(sum, 8).rightJustified(6, '0');
    memcpy(block.data() + 148, chk.constData(), 6);
    block[154] = '\0';
    block[155] = ' ';
    return block;
}

quint64 readOctal(const char *src, int width)
{
    QByteArray text(src, width);
    const int nul = text.indexOf('\0');
    if (nul >= 0)
        text.truncate(nul);
    text = text.trimmed();
    return text.isEmpty() ? 0 : text.toULongLong(nullptr, 8);
}

} // namespace

bool writeTar(const QString &path, const QList<File> &files, QString *error)
{
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QStringLiteral("Couldn't write %1").arg(path);
        return false;
    }
    for (const File &file : files) {
        if (file.first.isEmpty() || file.first.size() > 100) {
            if (error)
                *error = QCoreApplication::translate("Archive", "The download is damaged. Please try again.");
            return false;
        }
        out.write(headerFor(file.first, file.second));
        out.write(file.second);
        const int pad = (kBlock - (file.second.size() % kBlock)) % kBlock;
        if (pad)
            out.write(QByteArray(pad, '\0'));
    }
    out.write(QByteArray(kBlock * 2, '\0'));
    if (!out.commit()) {
        if (error)
            *error = QStringLiteral("Couldn't finish %1").arg(path);
        return false;
    }
    return true;
}

QList<File> readTar(const QByteArray &bytes, QString *error)
{
    QList<File> files;
    int offset = 0;
    while (offset + kBlock <= bytes.size()) {
        const char *block = bytes.constData() + offset;
        offset += kBlock;
        if (block[0] == '\0')
            break;
        const QString name = QString::fromUtf8(block, int(strnlen(block, 100)));
        const quint64 size = readOctal(block + 124, 12);
        if (offset + qint64(size) > bytes.size()) {
            if (error)
                *error = QCoreApplication::translate("Archive", "The download is damaged. Please try again.");
            return {};
        }
        files.append({name, bytes.mid(offset, int(size))});
        const int pad = (kBlock - (int(size) % kBlock)) % kBlock;
        offset += int(size) + pad;
    }
    return files;
}

QList<File> readTarFile(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("Couldn't read %1").arg(path);
        return {};
    }
    return readTar(file.readAll(), error);
}

namespace {

quint16 le16(const QByteArray &b, qsizetype at)
{
    return quint16(quint8(b[at])) | quint16(quint16(quint8(b[at + 1])) << 8);
}

quint32 le32(const QByteArray &b, qsizetype at)
{
    return quint32(le16(b, at)) | (quint32(le16(b, at + 2)) << 16);
}

constexpr qint64 kMaxPlainBytes = 512 * 1024 * 1024;
constexpr qsizetype kMaxZipEntries = 10000;
constexpr qint64 kMaxEntryReadBytes = 16 * 1024 * 1024;
constexpr qint64 kChunkBytes = 64 * 1024;

// Stream one entry's plain contents to out, chunk by chunk, verifying
// the plain size. Returns false with a plain error on any damage.
bool extractEntry(QFile &zip, const ZipEntry &entry, QIODevice &out, QString *error)
{
    const auto damaged = [&] {
        if (error)
            *error = QCoreApplication::translate("Archive", "The download is damaged. Please try again.");
        return false;
    };
    if (!zip.seek(entry.dataOffset))
        return damaged();
    qint64 written = 0;
    if (entry.method == 0) {
        qint64 left = entry.compressedSize;
        while (left > 0) {
            const QByteArray chunk = zip.read(qMin(kChunkBytes, left));
            if (chunk.isEmpty() || out.write(chunk) != chunk.size())
                return damaged();
            left -= chunk.size();
            written += chunk.size();
        }
    } else if (entry.method == 8) {
        z_stream stream{};
        if (inflateInit2(&stream, -MAX_WBITS) != Z_OK)
            return damaged();
        qint64 left = entry.compressedSize;
        QByteArray in;
        QByteArray plain(kChunkBytes, Qt::Uninitialized);
        int result = Z_OK;
        while (result == Z_OK) {
            if (stream.avail_in == 0 && left > 0) {
                in = zip.read(qMin(kChunkBytes, left));
                if (in.isEmpty()) {
                    inflateEnd(&stream);
                    return damaged();
                }
                left -= in.size();
                stream.next_in = reinterpret_cast<Bytef *>(in.data());
                stream.avail_in = uInt(in.size());
            }
            stream.next_out = reinterpret_cast<Bytef *>(plain.data());
            stream.avail_out = uInt(plain.size());
            result = inflate(&stream, Z_NO_FLUSH);
            const qint64 produced = plain.size() - stream.avail_out;
            if (produced > 0) {
                written += produced;
                if (written > entry.plainSize || out.write(plain.constData(), produced) != produced) {
                    inflateEnd(&stream);
                    return damaged();
                }
            }
            if (result == Z_OK && stream.avail_in == 0 && left == 0) {
                // Ran out of compressed data before the stream ended.
                inflateEnd(&stream);
                return damaged();
            }
        }
        inflateEnd(&stream);
        if (result != Z_STREAM_END)
            return damaged();
    } else {
        if (error)
            *error =
                QCoreApplication::translate("Archive", "This download cannot be opened by this version of LangPlayer.");
        return false;
    }
    if (written != entry.plainSize)
        return damaged();
    return true;
}

// Swap a fully written staging folder into place, keeping the previous
// install until the new one is ready (#170).
bool swapStagingIntoPlace(const QString &staging, const QString &dest, QString *error)
{
    const auto fail = [&](const QString &message) {
        QDir(staging).removeRecursively();
        if (error)
            *error = message;
        return false;
    };
    QDir().mkpath(QFileInfo(dest).absolutePath());
    const QString backup = dest + QStringLiteral(".old-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool hadDest = QFileInfo::exists(dest);
    if (hadDest && !QDir().rename(dest, backup))
        return fail(
            QCoreApplication::translate("Archive", "Could not replace the previous version. Please try again."));
    if (!QDir().rename(staging, dest)) {
        if (hadDest)
            QDir().rename(backup, dest); // roll back
        return fail(
            QCoreApplication::translate("Archive", "Could not replace the previous version. Please try again."));
    }
    if (hadDest)
        QDir(backup).removeRecursively();
    return true;
}

} // namespace

bool listZipEntries(const QString &path, QList<ZipEntry> *entries, QString *error)
{
    entries->clear();
    QFile zip(path);
    if (!zip.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QCoreApplication::translate("Archive", "That file is not a LangPlayer download.");
        return false;
    }
    const qint64 fileSize = zip.size();
    qint64 totalPlain = 0;
    qint64 at = 0;
    while (at + 30 <= fileSize) {
        if (!zip.seek(at))
            break;
        const QByteArray header = zip.read(30);
        if (header.size() != 30 || le32(header, 0) != 0x04034b50)
            break; // central directory / end of local entries
        ZipEntry entry;
        entry.method = le16(header, 8);
        entry.compressedSize = le32(header, 18);
        entry.plainSize = le32(header, 22);
        const quint16 nameLen = le16(header, 26);
        const quint16 extraLen = le16(header, 28);
        const qint64 nameAt = at + 30;
        entry.dataOffset = nameAt + nameLen + extraLen;
        totalPlain += entry.plainSize;
        if (entry.dataOffset + entry.compressedSize > fileSize || entry.plainSize > kMaxPlainBytes ||
            totalPlain > kMaxPlainBytes || entries->size() > kMaxZipEntries ||
            (entry.method == 0 && entry.compressedSize != entry.plainSize)) {
            if (error)
                *error = QCoreApplication::translate("Archive", "The download is damaged. Please try again.");
            return false;
        }
        if (!zip.seek(nameAt)) {
            if (error)
                *error = QCoreApplication::translate("Archive", "The download is damaged. Please try again.");
            return false;
        }
        const QString name = QString::fromUtf8(zip.read(nameLen));
        at = entry.dataOffset + entry.compressedSize;
        if (name.isEmpty() || name.endsWith(u'/'))
            continue;
        const QString clean = QDir::cleanPath(name);
        if (clean.startsWith(u'/') || clean == ".." || clean.startsWith(QStringLiteral("../"))) {
            if (error)
                *error = QCoreApplication::translate("Archive",
                                                     "The download contains unsafe files, so it was not installed.");
            return false;
        }
        entry.name = clean;
        // A repeated name keeps its last entry, as the old in-memory
        // reader's map did.
        for (qsizetype i = 0; i < entries->size(); ++i) {
            if (entries->at(i).name == clean) {
                entries->removeAt(i);
                break;
            }
        }
        entries->append(entry);
    }
    if (entries->isEmpty()) {
        if (error)
            *error = QCoreApplication::translate("Archive", "That file is not a LangPlayer download.");
        return false;
    }
    return true;
}

QByteArray readZipEntry(const QString &path, const ZipEntry &entry, QString *error)
{
    if (entry.plainSize > kMaxEntryReadBytes) {
        if (error)
            *error = QCoreApplication::translate("Archive", "The download is damaged. Please try again.");
        return {};
    }
    QFile zip(path);
    if (!zip.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QCoreApplication::translate("Archive", "That file is not a LangPlayer download.");
        return {};
    }
    QByteArray plain;
    plain.reserve(entry.plainSize);
    QBuffer buffer(&plain);
    buffer.open(QIODevice::WriteOnly);
    if (!extractEntry(zip, entry, buffer, error))
        return {};
    return plain;
}

bool stageAndSwapZip(const QString &zipPath, const QList<ZipEntry> &entries, const QString &prefix, const QString &dest,
                     const QString &entryFile, QString *error)
{
    QFile zip(zipPath);
    if (!zip.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QCoreApplication::translate("Archive", "That file is not a LangPlayer download.");
        return false;
    }
    const QString staging = dest + QStringLiteral(".staging-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto fail = [&](const QString &message) {
        QDir(staging).removeRecursively();
        if (error)
            *error = message;
        return false;
    };
    for (const ZipEntry &entry : entries) {
        if (!entry.name.startsWith(prefix))
            continue;
        const QString relative = entry.name.mid(prefix.size());
        if (relative.isEmpty() || relative.endsWith(u'/'))
            continue;
        const QString path = QDir(staging).filePath(relative);
        if (!QDir().mkpath(QFileInfo(path).absolutePath()))
            return fail(QCoreApplication::translate("Archive", "Could not save the download on this computer."));
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return fail(QCoreApplication::translate("Archive", "Could not save the download on this computer."));
        QString extractError;
        if (!extractEntry(zip, entry, file, &extractError))
            return fail(extractError.isEmpty()
                            ? QCoreApplication::translate("Archive", "Could not save the download on this computer.")
                            : extractError);
        file.close();
        if (relative == entryFile)
            file.setPermissions(file.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeGroup |
                                QFileDevice::ExeOther);
    }
    return swapStagingIntoPlace(staging, dest, error);
}

bool checksumMatches(const QString &sha256Hex, const QString &expectedSha256, bool required)
{
    const QString expected = expectedSha256.trimmed();
    if (expected.isEmpty())
        return !required;
    static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{64}$"));
    if (!hex.match(expected).hasMatch())
        return false;
    return sha256Hex.compare(expected, Qt::CaseInsensitive) == 0;
}

bool checksumOk(const QByteArray &bytes, const QString &expectedSha256, bool required)
{
    const QString sha = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    return checksumMatches(sha, expectedSha256, required);
}

QString sha256OfFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        const QByteArray chunk = file.read(kChunkBytes);
        if (chunk.isEmpty())
            break;
        hash.addData(chunk);
    }
    if (file.error() != QFileDevice::NoError)
        return {};
    return QString::fromLatin1(hash.result().toHex());
}

} // namespace Archive
