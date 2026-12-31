#pragma once

#include <QCryptographicHash>
#include <QFile>
#include <QNetworkReply>
#include <QObject>
#include <QString>

#include <functional>

class QNetworkAccessManager;
class QNetworkRequest;

// Streaming downloads to disk (#179, #185): a speech model (~514 MiB),
// a dictionary pack (up to 256 MiB) or an add-on package used to be
// held whole in a QByteArray before its checksum was checked, so the
// download alone could use hundreds of megabytes. A Download instead
// writes each arriving chunk straight to a partial file and feeds it
// to an incremental SHA-256, so peak memory stays near zero however
// large the file is. The size cap is enforced while downloading, and
// a failed, cancelled or oversized download removes its partial file,
// so an interrupted download never looks like an installed one.
namespace StreamDownload {

struct Result {
    bool ok = false;
    // The download grew past the size cap and was aborted.
    bool tooLarge = false;
    // Aborted by the caller (or a network cancellation).
    bool cancelled = false;
    qint64 bytes = 0;
    // SHA-256 of the downloaded bytes, hex. Only meaningful when ok.
    QString sha256;
    QNetworkReply::NetworkError networkError = QNetworkReply::NoError;
    QString errorString;
};

class Download : public QObject
{
    Q_OBJECT

public:
    using Done = std::function<void(const Result &)>;
    using Progress = std::function<void(qint64 received, qint64 total)>;

    // Starts downloading request to partialPath (created/truncated;
    // the caller picks a ".part" name beside the final destination or
    // in a temp folder). At most maxBytes are accepted. done runs
    // exactly once; on success the partial file is left in place for
    // the caller to verify (size/checksum) and rename or install, on
    // any failure it is removed. The Download deletes itself after
    // done returns; abort() cancels an in-flight download.
    static Download *start(QNetworkAccessManager *manager, const QNetworkRequest &request, const QString &partialPath,
                           qint64 maxBytes, QObject *parent, Done done, Progress progress = {});

    void abort();

private:
    Download(const QString &partialPath, qint64 maxBytes, QObject *parent, Done done, Progress progress);
    ~Download() override;
    void drain();
    void finish();

    QString m_partialPath;
    qint64 m_maxBytes = 0;
    Done m_done;
    Progress m_progress;
    QNetworkReply *m_reply = nullptr;
    QFile m_file;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
    qint64 m_bytes = 0;
    bool m_tooLarge = false;
    bool m_writeFailed = false;
    bool m_finished = false;
};

// Rename a verified partial file onto its destination, replacing any
// previous file. The partial file is consumed either way: on failure
// it is removed and error (when given) says why in plain words.
bool replaceFile(const QString &partialPath, const QString &destinationPath, QString *error = nullptr);

} // namespace StreamDownload
