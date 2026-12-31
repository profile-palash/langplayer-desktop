#include "archive.h"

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
                *error = QStringLiteral("Archive name is empty or too long");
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
                *error = QStringLiteral("Archive ended inside %1").arg(name);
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
} // namespace
QMap<QString, QByteArray> readZip(const QByteArray &zip, QString *error)
{
    QMap<QString, QByteArray> files;
    qint64 totalPlain = 0;
    qsizetype at = 0;
    while (at + 30 <= zip.size() && le32(zip, at) == 0x04034b50) {
        const quint16 method = le16(zip, at + 8);
        const quint32 csize = le32(zip, at + 18);
        const quint32 psize = le32(zip, at + 22);
        const quint16 nlen = le16(zip, at + 26);
        const quint16 elen = le16(zip, at + 28);
        const qsizetype nameAt = at + 30;
        const qsizetype dataAt = nameAt + nlen + elen;
        totalPlain += psize;
        if (dataAt + csize > zip.size() || psize > 512 * 1024 * 1024 || totalPlain > 512 * 1024 * 1024 ||
            files.size() > 10000) {
            if (error)
                *error = QStringLiteral("Package is damaged.");
            return {};
        }
        const QString name = QString::fromUtf8(zip.mid(nameAt, nlen));
        const QByteArray data = zip.mid(dataAt, csize);
        at = dataAt + csize;
        if (name.isEmpty() || name.endsWith(u'/'))
            continue;
        const QString clean = QDir::cleanPath(name);
        if (clean.startsWith(u'/') || clean == ".." || clean.startsWith(QStringLiteral("../"))) {
            if (error)
                *error = QStringLiteral("Package contains an unsafe path.");
            return {};
        }
        if (method == 0)
            files.insert(clean, data);
        else if (method == 8) {
            QByteArray plain(psize, Qt::Uninitialized);
            z_stream st{};
            st.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.constData()));
            st.avail_in = uInt(data.size());
            st.next_out = reinterpret_cast<Bytef *>(plain.data());
            st.avail_out = uInt(plain.size());
            if (inflateInit2(&st, -MAX_WBITS) != Z_OK || inflate(&st, Z_FINISH) != Z_STREAM_END ||
                st.total_out != psize) {
                inflateEnd(&st);
                if (error)
                    *error = QStringLiteral("Package is damaged.");
                return {};
            }
            inflateEnd(&st);
            files.insert(clean, plain);
        } else {
            if (error)
                *error = QStringLiteral("Package uses an unsupported compression.");
            return {};
        }
    }
    if (files.isEmpty() && error)
        *error = QStringLiteral("That file is not a package.");
    return files;
}

bool checksumOk(const QByteArray &bytes, const QString &expectedSha256, bool required)
{
    const QString expected = expectedSha256.trimmed();
    if (expected.isEmpty())
        return !required;
    static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{64}$"));
    if (!hex.match(expected).hasMatch())
        return false;
    const QString sha = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    return sha.compare(expected, Qt::CaseInsensitive) == 0;
}

bool stageAndSwap(const QMap<QString, QByteArray> &files, const QString &prefix, const QString &dest,
                  const QString &entryFile, QString *error)
{
    const QString staging = dest + QStringLiteral(".staging-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto fail = [&](const QString &message) {
        QDir(staging).removeRecursively();
        if (error)
            *error = message;
        return false;
    };
    for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
        if (!it.key().startsWith(prefix))
            continue;
        const QString relative = it.key().mid(prefix.size());
        if (relative.isEmpty() || relative.endsWith(u'/'))
            continue;
        const QString path = QDir(staging).filePath(relative);
        if (!QDir().mkpath(QFileInfo(path).absolutePath()))
            return fail(QStringLiteral("Could not write the package files."));
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(it.value()) != it.value().size())
            return fail(QStringLiteral("Could not write the package files."));
        if (relative == entryFile)
            file.setPermissions(file.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeGroup |
                                QFileDevice::ExeOther);
    }
    QDir().mkpath(QFileInfo(dest).absolutePath());
    const QString backup = dest + QStringLiteral(".old-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool hadDest = QFileInfo::exists(dest);
    if (hadDest && !QDir().rename(dest, backup))
        return fail(QStringLiteral("Could not replace the previous install."));
    if (!QDir().rename(staging, dest)) {
        if (hadDest)
            QDir().rename(backup, dest); // roll back
        return fail(QStringLiteral("Could not replace the previous install."));
    }
    if (hadDest)
        QDir(backup).removeRecursively();
    return true;
}

} // namespace Archive
