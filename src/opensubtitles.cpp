#include "opensubtitles.h"

#include "appsettings.h"
#include "subtitles.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QUrlQuery>

#include <algorithm>
#include <zlib.h>

namespace {

QByteArray gunzip(const QByteArray &in)
{
    if (in.size() < 2 || quint8(in[0]) != 0x1f || quint8(in[1]) != 0x8b)
        return in;
    z_stream zs{};
    if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK)
        return {};
    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(in.data()));
    zs.avail_in = uInt(in.size());
    QByteArray out;
    out.resize(in.size() * 4 + 1024);
    int ret = Z_OK;
    while (ret == Z_OK) {
        if (zs.total_out >= uLong(out.size()))
            out.resize(int(out.size() * 2));
        zs.next_out = reinterpret_cast<Bytef *>(out.data() + zs.total_out);
        zs.avail_out = uInt(out.size()) - uInt(zs.total_out);
        ret = inflate(&zs, Z_NO_FLUSH);
    }
    const auto written = qsizetype(zs.total_out);
    inflateEnd(&zs);
    if (ret != Z_STREAM_END)
        return {};
    out.resize(written);
    return out;
}

QString formatDownloads(qint64 n)
{
    if (n >= 1000)
        return QStringLiteral("%L1").arg(n);
    return QString::number(n);
}

} // namespace

OpenSubtitlesClient::OpenSubtitlesClient(QObject *parent)
    : QObject(parent)
{
    m_nam.setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    if (AppSettings *s = AppSettings::instance())
        connect(s, &AppSettings::openSubtitlesApiKeyChanged, this, &OpenSubtitlesClient::apiKeyChanged);
}

bool OpenSubtitlesClient::hasApiKey() const
{
    return !apiKey().isEmpty();
}

QString OpenSubtitlesClient::apiKey() const
{
    if (const QString env = qEnvironmentVariable("OPENSUBTITLES_API_KEY"); !env.isEmpty())
        return env;
    return AppSettings::instance()->openSubtitlesApiKey();
}

QUrl OpenSubtitlesClient::endpoint(const QString &path, const QList<QPair<QString, QString>> &query) const
{
    QString base = m_baseOverride.isEmpty() ? QStringLiteral("https://api.opensubtitles.com") : m_baseOverride;
    while (base.endsWith(u'/'))
        base.chop(1);
    QUrl url(base + path);
    if (!query.isEmpty()) {
        QList<QPair<QString, QString>> sorted = query;
        std::sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        QUrlQuery q;
        for (const auto &p : sorted)
            q.addQueryItem(p.first, p.second.toLower());
        url.setQuery(q);
    }
    return url;
}

QNetworkRequest OpenSubtitlesClient::makeRequest(const QUrl &url) const
{
    QNetworkRequest req(url);
    req.setRawHeader("Api-Key", apiKey().toUtf8());
    req.setRawHeader("Accept", "application/json");
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("LangPlayer v%1").arg(QCoreApplication::applicationVersion()));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    return req;
}

void OpenSubtitlesClient::setError(const QString &text)
{
    if (m_error == text)
        return;
    m_error = text;
    emit errorTextChanged();
}

void OpenSubtitlesClient::setSearching(bool on)
{
    if (m_searching == on)
        return;
    m_searching = on;
    emit searchingChanged();
}

void OpenSubtitlesClient::setDownloading(bool on)
{
    if (m_downloading == on)
        return;
    m_downloading = on;
    emit downloadingChanged();
}

void OpenSubtitlesClient::clear()
{
    ++m_serial;
    setSearching(false);
    setDownloading(false);
    if (!m_results.isEmpty()) {
        m_results.clear();
        emit resultsChanged();
    }
    setError({});
}

void OpenSubtitlesClient::cancel()
{
    ++m_serial;
    setSearching(false);
    setDownloading(false);
}

void OpenSubtitlesClient::search(const QString &query, const QString &language)
{
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty()) {
        setError(tr("Enter a movie or TV show title."));
        return;
    }
    if (!hasApiKey()) {
        setError(tr("Add an OpenSubtitles API key in Settings (or set OPENSUBTITLES_API_KEY)."));
        return;
    }

    const int serial = ++m_serial;
    setSearching(true);
    setError({});
    if (!m_results.isEmpty()) {
        m_results.clear();
        emit resultsChanged();
    }

    QList<QPair<QString, QString>> params{{QStringLiteral("query"), trimmed}};
    if (!language.trimmed().isEmpty())
        params << qMakePair(QStringLiteral("languages"), language.trimmed());

    QNetworkReply *reply = m_nam.get(makeRequest(endpoint(QStringLiteral("/api/v1/subtitles"), params)));
    connect(reply, &QNetworkReply::finished, this, [this, reply, serial] {
        reply->deleteLater();
        if (serial != m_serial)
            return;
        setSearching(false);
        if (reply->error() != QNetworkReply::NoError) {
            const QByteArray body = reply->readAll();
            const QJsonObject obj = QJsonDocument::fromJson(body).object();
            const QString msg = obj.value(QStringLiteral("message")).toString();
            setError(msg.isEmpty() ? reply->errorString() : msg);
            return;
        }
        finishSearch(reply->readAll());
    });
}

void OpenSubtitlesClient::finishSearch(const QByteArray &body)
{
    const QJsonObject root = QJsonDocument::fromJson(body).object();
    const QJsonArray data = root.value(QStringLiteral("data")).toArray();
    QVariantList rows;
    rows.reserve(data.size());
    for (const QJsonValue &item : data) {
        const QJsonObject attrs = item.toObject().value(QStringLiteral("attributes")).toObject();
        const QJsonArray files = attrs.value(QStringLiteral("files")).toArray();
        if (files.isEmpty())
            continue;
        const QJsonObject file = files.first().toObject();
        const int fileId = file.value(QStringLiteral("file_id")).toInt();
        if (fileId <= 0)
            continue;
        QString name = file.value(QStringLiteral("file_name")).toString();
        if (name.isEmpty())
            name = attrs.value(QStringLiteral("release")).toString();
        if (name.isEmpty())
            name = attrs.value(QStringLiteral("feature_details")).toObject().value(QStringLiteral("title")).toString();
        const qint64 downloads = qint64(attrs.value(QStringLiteral("download_count")).toDouble());
        rows << QVariantMap{
            {QStringLiteral("fileId"), fileId},
            {QStringLiteral("name"), name},
            {QStringLiteral("downloads"), downloads},
            {QStringLiteral("downloadsLabel"), formatDownloads(downloads)},
            {QStringLiteral("language"), attrs.value(QStringLiteral("language")).toString()},
            {QStringLiteral("trusted"), attrs.value(QStringLiteral("from_trusted")).toBool()},
            {QStringLiteral("hearingImpaired"), attrs.value(QStringLiteral("hearing_impaired")).toBool()},
            {QStringLiteral("hd"), attrs.value(QStringLiteral("hd")).toBool()},
            {QStringLiteral("hashMatch"), attrs.value(QStringLiteral("moviehash_match")).toBool()},
        };
    }
    m_results = rows;
    emit resultsChanged();
    if (rows.isEmpty())
        setError(tr("No subtitles found."));
}

void OpenSubtitlesClient::download(int fileId, const QString &fileName)
{
    if (fileId <= 0)
        return;
    if (!hasApiKey()) {
        setError(tr("Add an OpenSubtitles API key in Settings (or set OPENSUBTITLES_API_KEY)."));
        return;
    }

    const int serial = ++m_serial;
    setDownloading(true);
    setError({});

    QNetworkRequest req = makeRequest(endpoint(QStringLiteral("/api/v1/download")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    const QJsonObject body{{QStringLiteral("file_id"), fileId}, {QStringLiteral("sub_format"), QStringLiteral("srt")}};
    QNetworkReply *reply = m_nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, serial, fileName] {
        reply->deleteLater();
        if (serial != m_serial)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            setDownloading(false);
            const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
            const QString msg = obj.value(QStringLiteral("message")).toString();
            setError(msg.isEmpty() ? reply->errorString() : msg);
            return;
        }
        finishDownloadLink(reply->readAll(), fileName);
    });
}

void OpenSubtitlesClient::finishDownloadLink(const QByteArray &body, const QString &fallbackName)
{
    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    const QString link = obj.value(QStringLiteral("link")).toString();
    QString name = obj.value(QStringLiteral("file_name")).toString();
    if (name.isEmpty())
        name = fallbackName;
    if (name.isEmpty())
        name = QStringLiteral("opensubtitles.srt");
    if (!name.contains(u'.'))
        name += QStringLiteral(".srt");

    if (link.isEmpty()) {
        setDownloading(false);
        setError(tr("OpenSubtitles did not return a download link."));
        return;
    }

    const int serial = m_serial;
    QNetworkReply *reply = m_nam.get(QNetworkRequest(QUrl(link)));
    connect(reply, &QNetworkReply::finished, this, [this, reply, serial, name] {
        reply->deleteLater();
        if (serial != m_serial)
            return;
        setDownloading(false);
        if (reply->error() != QNetworkReply::NoError) {
            setError(reply->errorString());
            return;
        }
        finishDownloadFile(reply->readAll(), name);
    });
}

void OpenSubtitlesClient::finishDownloadFile(const QByteArray &body, const QString &name)
{
    const QByteArray bytes = gunzip(body);
    if (bytes.isEmpty()) {
        setError(tr("Couldn't decode the subtitle file."));
        return;
    }
    const QString text = Subtitles::decode(bytes);
    if (Subtitles::parse(text, name).isEmpty()) {
        setError(tr("No subtitles found in the downloaded file."));
        return;
    }
    emit subtitleReady(name, text);
}
