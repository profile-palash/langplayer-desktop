#pragma once

#include <QByteArray>
#include <QFile>
#include <QUrl>
#include <QVector>

#include <atomic>

// Random-access reads for the background subtitle index scanner. Unlike ByteSource (the
// sequential stream mpv plays from) these are independent reads at arbitrary offsets.
class RandomReader
{
public:
    struct Range {
        qint64 pos = 0;
        qint64 len = 0;
    };

    virtual ~RandomReader() = default;
    virtual qint64 size() = 0;
    // One result per range, in order. A failed read yields an empty QByteArray; a read past the
    // end yields a short one.
    virtual QVector<QByteArray> readMany(const QVector<Range> &ranges) = 0;
    // Local files are cheap to walk element by element; network sources are not.
    virtual bool isLocal() const = 0;

    QByteArray readAt(qint64 pos, qint64 len) { return readMany({Range{pos, len}}).value(0); }
};

class FileRandomReader final : public RandomReader
{
public:
    explicit FileRandomReader(const QString &path);
    bool open();
    qint64 size() override;
    QVector<QByteArray> readMany(const QVector<Range> &ranges) override;
    bool isLocal() const override { return true; }

private:
    QFile m_file;
};

// Must be created and used on one thread that runs no other event loop work (it spins its own).
class HttpRandomReader final : public RandomReader
{
public:
    HttpRandomReader(const QUrl &url, const std::atomic_bool *cancel);
    ~HttpRandomReader() override;
    qint64 size() override;
    QVector<QByteArray> readMany(const QVector<Range> &ranges) override;
    bool isLocal() const override { return false; }

private:
    struct Private;
    Private *d;
};
