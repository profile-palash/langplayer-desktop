#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

// Search and download text subtitles from the OpenSubtitles.com REST API.
class OpenSubtitlesClient : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by Session")

    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchingChanged)
    Q_PROPERTY(bool downloading READ downloading NOTIFY downloadingChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY errorTextChanged)
    Q_PROPERTY(bool hasApiKey READ hasApiKey NOTIFY apiKeyChanged)

public:
    explicit OpenSubtitlesClient(QObject *parent = nullptr);

    QVariantList results() const { return m_results; }
    bool searching() const { return m_searching; }
    bool downloading() const { return m_downloading; }
    QString errorText() const { return m_error; }
    bool hasApiKey() const;

    // query: movie / show title (or release name). language: ISO 639-1 (e.g. "en").
    Q_INVOKABLE void search(const QString &query, const QString &language);
    Q_INVOKABLE void download(int fileId, const QString &fileName);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void cancel();

    // For tests: requests go here instead of api.opensubtitles.com.
    void setBaseUrlOverride(const QString &url) { m_baseOverride = url; }

signals:
    void resultsChanged();
    void searchingChanged();
    void downloadingChanged();
    void errorTextChanged();
    void apiKeyChanged();
    // Emitted after a successful download; Session loads the cues from `text`.
    void subtitleReady(const QString &name, const QString &text);

private:
    QString apiKey() const;
    QUrl endpoint(const QString &path, const QList<QPair<QString, QString>> &query = {}) const;
    QNetworkRequest makeRequest(const QUrl &url) const;
    void setError(const QString &text);
    void setSearching(bool on);
    void setDownloading(bool on);
    void finishSearch(const QByteArray &body);
    void finishDownloadLink(const QByteArray &body, const QString &fallbackName);
    void finishDownloadFile(const QByteArray &body, const QString &name);

    QNetworkAccessManager m_nam;
    QVariantList m_results;
    QString m_error;
    QString m_baseOverride;
    bool m_searching = false;
    bool m_downloading = false;
    int m_serial = 0;
};
