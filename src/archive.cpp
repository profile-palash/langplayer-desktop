#include "archive.h"

#include <QFile>
#include <QSaveFile>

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

} // namespace Archive
