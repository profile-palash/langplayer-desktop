#include "subtitlesearch.h"

#include "plugins.h"
#include "subtitles.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>
#include <functional>
#include <memory>

namespace {
// An add-on answer is untrusted input: cap every field core shows or
// applies, and drop rows that are not usable instead of trusting them.
constexpr int kMaxResults = 100;
constexpr int kMaxIdChars = 200;
constexpr int kMaxNameChars = 300;
constexpr qsizetype kMaxSubtitleChars = 4 * 1024 * 1024;

QString formatDownloads(qint64 n)
{
    if (n >= 1000)
        return QStringLiteral("%L1").arg(n);
    return QString::number(n);
}

// Keep only a plain file name from whatever the add-on returned.
QString safeSubtitleName(const QString &name, const QString &fallback)
{
    QString clean = QFileInfo(name.trimmed()).fileName().left(kMaxNameChars);
    if (clean.isEmpty())
        clean = QFileInfo(fallback.trimmed()).fileName().left(kMaxNameChars);
    if (clean.isEmpty())
        clean = QStringLiteral("subtitles.srt");
    if (!clean.contains(u'.'))
        clean += QStringLiteral(".srt");
    return clean;
}
} // namespace

SubtitleSearchClient::SubtitleSearchClient(QObject *parent)
    : QObject(parent)
{
    connect(Plugins::instance(), &Plugins::changed, this, [this] {
        emit providerNameChanged();
        // Removed/disabled while the dialog is open: its results and any
        // in-flight request go away with it (#133 installed-only UI).
        if (!Plugins::instance()->subtitleSearchAvailable())
            clear();
    });
}

QString SubtitleSearchClient::providerName() const
{
    const QList<Plugins::Plugin> found = Plugins::instance()->subtitleSearchPlugins();
    return found.isEmpty() ? QString() : found.first().name;
}

void SubtitleSearchClient::setError(const QString &text)
{
    const QString capped = text.left(400);
    if (m_error == capped)
        return;
    m_error = capped;
    emit errorTextChanged();
}

void SubtitleSearchClient::setSearching(bool on)
{
    if (m_searching == on)
        return;
    m_searching = on;
    emit searchingChanged();
}

void SubtitleSearchClient::setDownloading(bool on)
{
    if (m_downloading == on)
        return;
    m_downloading = on;
    emit downloadingChanged();
}

void SubtitleSearchClient::clear()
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

void SubtitleSearchClient::cancel()
{
    ++m_serial;
    setSearching(false);
    setDownloading(false);
}

void SubtitleSearchClient::search(const QString &query, const QString &language)
{
    const QString trimmed = query.trimmed().left(300);
    if (trimmed.isEmpty()) {
        setError(tr("Enter a movie or TV show title."));
        return;
    }
    const QList<Plugins::Plugin> found = Plugins::instance()->subtitleSearchPlugins();
    if (found.isEmpty()) {
        setError(tr("Install a subtitle search add-on in Settings → Add-ons."));
        return;
    }
    const int serial = ++m_serial;
    setSearching(true);
    setError({});
    if (!m_results.isEmpty()) {
        m_results.clear();
        emit resultsChanged();
    }
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("search")},
                              {QStringLiteral("query"), trimmed},
                              {QStringLiteral("language"), language.trimmed().left(20)}};
    // Preferred provider first, next enabled on failure (#227).
    auto tryNext = std::make_shared<std::function<void(int, const QString &)>>();
    *tryNext = [this, serial, found, request, tryNext](int index, const QString &lastError) {
        if (index >= found.size()) {
            if (serial == m_serial) {
                setSearching(false);
                // The provider's plain message (quota, key) reaches
                // the dialog as-is; generic only when none was given.
                setError(lastError.isEmpty() ? tr("The subtitle search add-on could not search.")
                                             : lastError.left(400));
            }
            return;
        }
        Plugins::instance()->runSubtitleSearch(
            found.at(index), request, Plugins::kSubtitleSearchTimeoutMs,
            [this, serial, index, found, tryNext](const QJsonObject &json, const QString &error) {
                if (serial != m_serial)
                    return;
                if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool()) {
                    QString message = json.value(QStringLiteral("message")).toString().trimmed();
                    if (message.isEmpty())
                        message = error;
                    (*tryNext)(index + 1, message);
                    return;
                }
                setSearching(false);
                QVariantList rows;
                for (const QJsonValue &item : json.value(QStringLiteral("results")).toArray()) {
                    if (rows.size() >= kMaxResults)
                        break;
                    const QJsonObject row = item.toObject();
                    const QString id = row.value(QStringLiteral("id")).toString().trimmed();
                    const QString name = row.value(QStringLiteral("name")).toString().trimmed().left(kMaxNameChars);
                    if (id.isEmpty() || id.size() > kMaxIdChars || name.isEmpty())
                        continue;
                    const qint64 downloads =
                        std::clamp<qint64>(qint64(row.value(QStringLiteral("downloads")).toDouble()), 0, 1000000000);
                    rows << QVariantMap{
                        {QStringLiteral("id"), id},
                        {QStringLiteral("providerId"), found.at(index).id},
                        {QStringLiteral("providerName"), found.at(index).name},
                        {QStringLiteral("name"), name},
                        {QStringLiteral("downloads"), downloads},
                        {QStringLiteral("downloadsLabel"), formatDownloads(downloads)},
                        {QStringLiteral("language"),
                         row.value(QStringLiteral("language")).toString().trimmed().left(20)},
                        {QStringLiteral("trusted"), row.value(QStringLiteral("trusted")).toBool()},
                        {QStringLiteral("hearingImpaired"), row.value(QStringLiteral("hearingImpaired")).toBool()},
                        {QStringLiteral("hd"), row.value(QStringLiteral("hd")).toBool()},
                    };
                }
                m_results = rows;
                emit resultsChanged();
                if (rows.isEmpty())
                    setError(tr("No subtitles found."));
            });
    };
    (*tryNext)(0, QString());
}

void SubtitleSearchClient::download(const QString &id, const QString &name, const QString &providerId)
{
    if (id.trimmed().isEmpty() || id.size() > kMaxIdChars)
        return;
    const QList<Plugins::Plugin> found = Plugins::instance()->subtitleSearchPlugins();
    if (found.isEmpty()) {
        setError(tr("Install a subtitle search add-on in Settings → Add-ons."));
        return;
    }
    const int serial = ++m_serial;
    setDownloading(true);
    setError({});
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("download")},
                              {QStringLiteral("id"), id},
                              {QStringLiteral("name"), name.left(kMaxNameChars)}};
    Plugins::Plugin provider = found.first();
    for (const Plugins::Plugin &candidate : found)
        if (candidate.id == providerId)
            provider = candidate;
    Plugins::instance()->runSubtitleSearch(
        provider, request, Plugins::kSubtitleDownloadTimeoutMs,
        [this, serial, name](const QJsonObject &json, const QString &error) {
            if (serial != m_serial)
                return;
            setDownloading(false);
            if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool()) {
                setError(error.isEmpty() ? tr("The subtitle search add-on could not download that subtitle.") : error);
                return;
            }
            const QString text = json.value(QStringLiteral("text")).toString();
            if (text.isEmpty() || text.size() > kMaxSubtitleChars) {
                setError(tr("No subtitles found in the downloaded file."));
                return;
            }
            const QString cleanName = safeSubtitleName(json.value(QStringLiteral("name")).toString(), name);
            if (Subtitles::parse(text, cleanName).isEmpty()) {
                setError(tr("No subtitles found in the downloaded file."));
                return;
            }
            emit subtitleReady(cleanName, text);
        });
}
