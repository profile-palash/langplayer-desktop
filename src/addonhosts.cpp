#include "addonhosts.h"

#include "appsettings.h"
#include "plugins.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>

AddonHosts::AddonHosts(QObject *parent)
    : QObject(parent)
{}

AddonHosts *AddonHosts::instance()
{
    static AddonHosts *self = new AddonHosts();
    return self;
}

AddonHosts *AddonHosts::create(QQmlEngine *, QJSEngine *)
{
    return instance();
}

QString AddonHosts::tutorName() const
{
    const auto addons = Plugins::instance()->pluginsOfType(QStringLiteral("ai-tutor"));
    return addons.isEmpty() ? QString() : addons.first().name;
}

QString AddonHosts::podcastName() const
{
    const auto addons = Plugins::instance()->pluginsOfType(QStringLiteral("podcast"));
    return addons.isEmpty() ? QString() : addons.first().name;
}

QString AddonHosts::validatedTutorText(const QJsonObject &json)
{
    if (!json.value(QStringLiteral("ok")).toBool())
        return {};
    return json.value(QStringLiteral("text")).toString().trimmed().left(8000);
}

void AddonHosts::askTutor(const QString &mode, const QString &text, const QString &studyLang, const QString &nativeLang)
{
    const QString trimmed = text.trimmed().left(4000);
    if (trimmed.isEmpty() || m_tutorBusy)
        return;
    const auto addons = Plugins::instance()->pluginsOfType(QStringLiteral("ai-tutor"));
    if (addons.isEmpty()) {
        m_tutorError = tr("Install an AI tutor add-on in Settings → Add-ons first.");
        emit changed();
        return;
    }
    static const QStringList modes = {QStringLiteral("chat"), QStringLiteral("grammar"), QStringLiteral("correction")};
    const QString safeMode = modes.contains(mode) ? mode : QStringLiteral("chat");
    QJsonArray history;
    for (const QVariant &item : m_history.mid(qMax(0, int(m_history.size()) - 10)))
        history.append(QJsonObject::fromVariantMap(item.toMap()));
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("tutor")},
                              {QStringLiteral("mode"), safeMode},
                              {QStringLiteral("text"), trimmed},
                              {QStringLiteral("history"), history},
                              {QStringLiteral("studyLang"), studyLang.left(20)},
                              {QStringLiteral("nativeLang"), nativeLang.left(20)}};
    m_tutorBusy = true;
    m_tutorError.clear();
    emit changed();
    Plugins::instance()->runTyped(addons.first(), request, Plugins::kTutorTimeoutMs,
                                  [this, trimmed](const QJsonObject &json, const QString &error) {
                                      m_tutorBusy = false;
                                      m_tutorText = validatedTutorText(json);
                                      if (m_tutorText.isEmpty()) {
                                          m_tutorError =
                                              error.isEmpty()
                                                  ? tr("The AI tutor add-on could not answer. Check its settings "
                                                       "under All settings → Installed plugins.")
                                                  : error;
                                      } else {
                                          m_history << QVariantMap{{QStringLiteral("role"), QStringLiteral("user")},
                                                                   {QStringLiteral("text"), trimmed.left(1000)}};
                                          m_history << QVariantMap{{QStringLiteral("role"), QStringLiteral("tutor")},
                                                                   {QStringLiteral("text"), m_tutorText.left(1000)}};
                                          while (m_history.size() > 20)
                                              m_history.removeFirst();
                                      }
                                      emit changed();
                                  });
}

QVariantList AddonHosts::validatedEpisodes(const QJsonValue &value)
{
    QVariantList out;
    for (const QJsonValue &item : value.toArray()) {
        if (out.size() >= 100)
            break;
        const QJsonObject episode = item.toObject();
        const QString audioUrl = episode.value(QStringLiteral("audioUrl")).toString();
        const QString title = episode.value(QStringLiteral("title")).toString().trimmed().left(300);
        // Only plain http/https audio ever reaches the player (#149).
        if (title.isEmpty() || !Plugins::safeStreamUrl(audioUrl))
            continue;
        QString subtitleUrl = episode.value(QStringLiteral("subtitleUrl")).toString();
        if (!Plugins::safeStreamUrl(subtitleUrl))
            subtitleUrl.clear();
        // Duration is seconds as a number in the contract; accept a
        // numeric string too. (Reading it as a string dropped every
        // real add-on's duration: QJsonValue::toString() is empty
        // for numbers.)
        const QJsonValue durationValue = episode.value(QStringLiteral("duration"));
        const int duration = qBound(0,
                                    durationValue.isDouble() ? int(durationValue.toDouble())
                                                             : durationValue.toString().left(40).toInt(),
                                    24 * 60 * 60);
        out << QVariantMap{
            {QStringLiteral("id"), episode.value(QStringLiteral("id")).toString().left(500)},
            {QStringLiteral("title"), title},
            {QStringLiteral("description"), episode.value(QStringLiteral("description")).toString().left(2000)},
            {QStringLiteral("audioUrl"), audioUrl},
            {QStringLiteral("subtitleUrl"), subtitleUrl},
            {QStringLiteral("duration"), duration}};
    }
    return out;
}

QString AddonHosts::podcastFeedName() const
{
    for (const QVariant &item : m_podcastFeeds) {
        const QVariantMap feed = item.toMap();
        if (feed.value(QStringLiteral("id")).toString() == m_podcastFeedId)
            return feed.value(QStringLiteral("name")).toString();
    }
    return podcastName();
}

QVariantList AddonHosts::validatedPodcastFeeds(const QJsonValue &value)
{
    QVariantList out;
    QStringList seen;
    for (const QJsonValue &item : value.toArray()) {
        if (out.size() >= 24)
            break;
        const QJsonObject feed = item.toObject();
        const QString id = feed.value(QStringLiteral("id")).toString().trimmed().left(64);
        const QString name = feed.value(QStringLiteral("name")).toString().trimmed().left(80);
        if (id.isEmpty() || name.isEmpty() || seen.contains(id))
            continue;
        seen << id;
        out << QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("name"), name},
            {QStringLiteral("description"),
             feed.value(QStringLiteral("description")).toString().trimmed().left(200)},
            {QStringLiteral("language"),
             feed.value(QStringLiteral("language")).toString().trimmed().left(8)},
            {QStringLiteral("category"),
             feed.value(QStringLiteral("category")).toString().trimmed().left(40)}};
    }
    return out;
}

void AddonHosts::loadPodcastFeeds()
{
    const auto addons = Plugins::instance()->pluginsOfType(QStringLiteral("podcast"));
    if (addons.isEmpty() || m_podcastBusy)
        return;
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("feeds")}};
    m_podcastBusy = true;
    emit changed();
    Plugins::instance()->runTyped(
        addons.first(), request, Plugins::kPodcastTimeoutMs, [this](const QJsonObject &json, const QString &error) {
            m_podcastBusy = false;
            QVariantList feeds;
            if (error.isEmpty() && json.value(QStringLiteral("ok")).toBool())
                feeds = validatedPodcastFeeds(json.value(QStringLiteral("feeds")));
            // Older add-ons have no built-in list: only the user's
            // own feed from settings, exactly as before.
            feeds << QVariantMap{{QStringLiteral("id"), QStringLiteral("custom")},
                                 {QStringLiteral("name"), tr("My own feed")},
                                 {QStringLiteral("description"),
                                  tr("The podcast address in this add-on's settings.")},
                                 {QStringLiteral("language"), QString()},
                                 {QStringLiteral("category"), QString()}};
            m_podcastFeeds = feeds;
            bool known = false;
            for (const QVariant &item : feeds)
                known = known || item.toMap().value(QStringLiteral("id")).toString() == m_podcastFeedId;
            if (!known)
                m_podcastFeedId = feeds.first().toMap().value(QStringLiteral("id")).toString();
            emit changed();
            searchPodcasts(QString());
        });
}

void AddonHosts::selectPodcastFeed(const QString &feedId, const QString &query)
{
    if (m_podcastBusy)
        return;
    m_podcastFeedId = feedId.trimmed().left(64);
    emit changed();
    searchPodcasts(query);
}

void AddonHosts::searchPodcasts(const QString &query)
{
    if (m_podcastBusy)
        return;
    const auto addons = Plugins::instance()->pluginsOfType(QStringLiteral("podcast"));
    if (addons.isEmpty()) {
        m_podcastError = tr("Install a podcast add-on in Settings → Add-ons first.");
        emit changed();
        return;
    }
    // "language" lets the add-on pick the timed transcript in the
    // language being learned when a feed offers several.
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("search")},
                              {QStringLiteral("feedId"),
                               m_podcastFeedId.isEmpty() ? QStringLiteral("custom") : m_podcastFeedId},
                              {QStringLiteral("query"), query.trimmed().left(300)},
                              {QStringLiteral("language"), AppSettings::instance()->studyLang().left(20)}};
    m_podcastBusy = true;
    m_podcastError.clear();
    emit changed();
    Plugins::instance()->runTyped(
        addons.first(), request, Plugins::kPodcastTimeoutMs, [this](const QJsonObject &json, const QString &error) {
            m_podcastBusy = false;
            if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool()) {
                m_episodes.clear();
                m_podcastError = error.isEmpty() ? tr("The podcast add-on could not load episodes. Check its "
                                                      "settings under All settings → Installed plugins.")
                                                 : error;
            } else {
                m_episodes = validatedEpisodes(json.value(QStringLiteral("episodes")));
                if (m_episodes.isEmpty())
                    m_podcastError = tr("No episodes found.");
            }
            emit changed();
        });
}

void AddonHosts::clearPodcasts()
{
    m_episodes.clear();
    m_podcastError.clear();
    emit changed();
}
