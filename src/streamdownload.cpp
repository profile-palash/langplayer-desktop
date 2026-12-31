#include "streamdownload.h"

#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QTimer>

#include <filesystem>

namespace StreamDownload {
namespace {

// Chunks are written to disk as they arrive; 64 KiB keeps both the
// memory footprint and the syscall rate small.
constexpr qint64 kChunkBytes = 64 * 1024;

} // namespace

Download::Download(const QString &partialPath, qint64 maxBytes, QObject *parent, Done done, Progress progress)
    : QObject(parent)
    , m_partialPath(partialPath)
    , m_maxBytes(maxBytes)
    , m_done(std::move(done))
    , m_progress(std::move(progress))
    , m_file(partialPath)
{}

Download::~Download()
{
    // The owner went away mid-download: stop the reply and do not
    // leave a partial file behind that could be mistaken for a
    // finished download.
    if (m_reply) {
        disconnect(m_reply, nullptr, this, nullptr);
        m_reply->abort();
        m_reply->deleteLater();
    }
    if (!m_finished) {
        m_file.close();
        QFile::remove(m_partialPath);
    }
}

Download *Download::start(QNetworkAccessManager *manager, const QNetworkRequest &request, const QString &partialPath,
                          qint64 maxBytes, QObject *parent, Done done, Progress progress)
{
    auto *download = new Download(partialPath, maxBytes, parent, std::move(done), std::move(progress));
    QDir().mkpath(QFileInfo(partialPath).absolutePath());
    if (!download->m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        download->m_writeFailed = true;
        // Report asynchronously: the caller has not seen the Download
        // yet, and done must still run exactly once.
        QTimer::singleShot(0, download, [download] { download->finish(); });
        return download;
    }
    download->m_reply = manager->get(request);
    connect(download->m_reply, &QNetworkReply::readyRead, download, [download] { download->drain(); });
    connect(download->m_reply, &QNetworkReply::downloadProgress, download, [download](qint64 received, qint64 total) {
        if (received > download->m_maxBytes && !download->m_tooLarge) {
            download->m_tooLarge = true;
            download->m_reply->abort();
            return;
        }
        if (download->m_progress)
            download->m_progress(received, total);
    });
    connect(download->m_reply, &QNetworkReply::finished, download, [download] { download->finish(); });
    return download;
}

void Download::abort()
{
    if (m_reply && !m_finished)
        m_reply->abort();
}

void Download::drain()
{
    if (m_tooLarge || m_writeFailed || !m_reply)
        return;
    while (m_reply->bytesAvailable() > 0) {
        const QByteArray chunk = m_reply->read(kChunkBytes);
        if (chunk.isEmpty())
            break;
        if (m_bytes + chunk.size() > m_maxBytes) {
            // Over the cap: stop now instead of buffering or writing
            // the rest. finish() removes the partial file.
            m_tooLarge = true;
            m_reply->abort();
            return;
        }
        m_hash.addData(chunk);
        if (m_file.write(chunk) != chunk.size()) {
            m_writeFailed = true;
            m_reply->abort();
            return;
        }
        m_bytes += chunk.size();
    }
    // Keep the partial file honest on disk, not just in QFile's
    // buffer: an interrupted download should show what really arrived.
    m_file.flush();
}

void Download::finish()
{
    if (m_finished)
        return;
    m_finished = true;
    Result result;
    result.bytes = m_bytes;
    if (m_reply) {
        result.networkError = m_reply->error();
        result.errorString = m_reply->errorString();
        if (result.networkError == QNetworkReply::NoError && !m_tooLarge && !m_writeFailed) {
            // Anything that arrived with the final packet.
            drain();
            result.bytes = m_bytes;
        }
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    result.tooLarge = m_tooLarge;
    result.cancelled = !m_tooLarge && !m_writeFailed && result.networkError == QNetworkReply::OperationCanceledError;
    result.ok = !m_tooLarge && !m_writeFailed && result.networkError == QNetworkReply::NoError;
    if (m_writeFailed && result.errorString.isEmpty())
        result.errorString = tr("Could not save the download.");
    m_file.close();
    if (result.ok)
        result.sha256 = QString::fromLatin1(m_hash.result().toHex());
    else
        QFile::remove(m_partialPath);
    Done done = std::move(m_done);
    // Delete after the callback: the caller may start the next
    // download (or abort this one) from inside it.
    deleteLater();
    if (done)
        done(result);
}

bool replaceFile(const QString &partialPath, const QString &destinationPath, QString *error)
{
    QDir().mkpath(QFileInfo(destinationPath).absolutePath());
    std::error_code ec;
#ifdef Q_OS_WIN
    // std::filesystem paths from narrow strings use the ANSI code
    // page on Windows, which mangles non-ASCII profile folders.
    std::filesystem::rename(std::filesystem::path(partialPath.toStdWString()),
                            std::filesystem::path(destinationPath.toStdWString()), ec);
#else
    std::filesystem::rename(std::filesystem::path(partialPath.toUtf8().constData()),
                            std::filesystem::path(destinationPath.toUtf8().constData()), ec);
#endif
    if (!ec)
        return true;
    // Some filesystems refuse to rename over an existing file; the
    // partial is already verified, so replacing by hand is safe.
    QFile::remove(destinationPath);
    if (QFile::rename(partialPath, destinationPath))
        return true;
    QFile::remove(partialPath);
    if (error)
        *error = QObject::tr("Could not save the download.");
    return false;
}

} // namespace StreamDownload
