#include "addonhosts.h"

#include "appsettings.h"
#include "plugins.h"

#include <QDate>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>

#include <memory>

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

QVariantList AddonHosts::tutorModes() const
{
    const auto addons = Plugins::instance()->pluginsOfType(QStringLiteral("ai-tutor"));
    if (!addons.isEmpty() && !addons.first().modes.isEmpty())
        return addons.first().modes.toVariantList();
    return QVariantList{
        QVariantMap{{QStringLiteral("id"), QStringLiteral("chat")}, {QStringLiteral("label"), tr("Chat")}},
        QVariantMap{{QStringLiteral("id"), QStringLiteral("grammar")}, {QStringLiteral("label"), tr("Grammar")}},
        QVariantMap{{QStringLiteral("id"), QStringLiteral("correction")},
                    {QStringLiteral("label"), tr("Correct my sentence")}}};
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
    if (Plugins::instance()->pluginsOfType(QStringLiteral("ai-tutor")).isEmpty()) {
        m_tutorError = tr("Install an AI tutor add-on in Settings → Add-ons first.");
        emit changed();
        return;
    }
    m_tutorBusy = true;
    m_tutorError.clear();
    emit changed();
    askTutorWith(0, mode, trimmed, studyLang, nativeLang);
}

void AddonHosts::askTutorWith(int providerIndex, const QString &mode, const QString &text, const QString &studyLang,
                              const QString &nativeLang)
{
    // Preferred tutor first; on failure the next enabled tutor is
    // tried, then a plain error (#227).
    const auto addons = Plugins::instance()->pluginsOfType(QStringLiteral("ai-tutor"));
    if (providerIndex >= addons.size()) {
        m_tutorBusy = false;
        m_tutorError = tr("The AI tutor add-on could not answer. Check its settings "
                          "under All settings → Installed plugins.");
        emit changed();
        return;
    }
    const Plugins::Plugin plugin = addons.at(providerIndex);
    QStringList modes;
    for (const QJsonValue &item : plugin.modes)
        modes << item.toObject().value(QStringLiteral("id")).toString();
    if (modes.isEmpty())
        modes = {QStringLiteral("chat"), QStringLiteral("grammar"), QStringLiteral("correction")};
    const QString safeMode = modes.contains(mode) ? mode : modes.first();
    QJsonArray history;
    for (const QVariant &item : m_history.mid(qMax(0, int(m_history.size()) - 10)))
        history.append(QJsonObject::fromVariantMap(item.toMap()));
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("tutor")},
                              {QStringLiteral("mode"), safeMode},
                              {QStringLiteral("text"), text},
                              {QStringLiteral("history"), history},
                              {QStringLiteral("studyLang"), studyLang.left(20)},
                              {QStringLiteral("nativeLang"), nativeLang.left(20)}};
    Plugins::instance()->runTyped(
        plugin, request, Plugins::kTutorTimeoutMs,
        [this, providerIndex, mode, text, studyLang, nativeLang](const QJsonObject &json, const QString &error) {
            const QString answer = error.isEmpty() ? validatedTutorText(json) : QString();
            if (answer.isEmpty()) {
                askTutorWith(providerIndex + 1, mode, text, studyLang, nativeLang);
                return;
            }
            m_tutorBusy = false;
            m_tutorText = answer;
            m_history << QVariantMap{{QStringLiteral("role"), QStringLiteral("user")},
                                     {QStringLiteral("text"), text.left(1000)}};
            m_history << QVariantMap{{QStringLiteral("role"), QStringLiteral("tutor")},
                                     {QStringLiteral("text"), m_tutorText.left(1000)}};
            while (m_history.size() > 20)
                m_history.removeFirst();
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
        const int duration = qBound(
            0, durationValue.isDouble() ? int(durationValue.toDouble()) : durationValue.toString().left(40).toInt(),
            24 * 60 * 60);
        // Published date (#243): plain YYYY-MM-DD only, anything
        // else from an add-on is dropped.
        QString published = episode.value(QStringLiteral("published")).toString().left(10);
        if (!QDate::fromString(published, Qt::ISODate).isValid())
            published.clear();
        out << QVariantMap{
            {QStringLiteral("id"), episode.value(QStringLiteral("id")).toString().left(500)},
            {QStringLiteral("title"), title},
            {QStringLiteral("description"), episode.value(QStringLiteral("description")).toString().left(2000)},
            {QStringLiteral("audioUrl"), audioUrl},
            {QStringLiteral("subtitleUrl"), subtitleUrl},
            {QStringLiteral("duration"), duration},
            {QStringLiteral("published"), published}};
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
            {QStringLiteral("description"), feed.value(QStringLiteral("description")).toString().trimmed().left(200)},
            {QStringLiteral("language"), feed.value(QStringLiteral("language")).toString().trimmed().left(8)},
            {QStringLiteral("category"), feed.value(QStringLiteral("category")).toString().trimmed().left(40)},
            {QStringLiteral("feedUrl"), feed.value(QStringLiteral("feedUrl")).toString().trimmed().left(2000)}};
    }
    return out;
}

void AddonHosts::loadPodcastFeeds()
{
    // Every podcast source contributes its feeds, namespaced
    // pluginId:feedId so two sources never collide (#230). The
    // preferred source's feeds come first.
    const auto addons = Plugins::instance()->pluginsOfType(QStringLiteral("podcast"));
    if (addons.isEmpty() || m_podcastBusy)
        return;
    m_podcastBusy = true;
    emit changed();
    auto remaining = std::make_shared<int>(int(addons.size()));
    auto collected = std::make_shared<QVariantList>();
    for (const Plugins::Plugin &addon : addons) {
        const Plugins::Plugin plugin = addon;
        Plugins::instance()->runTyped(
            plugin,
            QJsonObject{{QStringLiteral("action"), QStringLiteral("feeds")},
                        {QStringLiteral("language"), AppSettings::instance()->studyLang().left(20)}},
            Plugins::kPodcastTimeoutMs,
            [this, plugin, remaining, collected](const QJsonObject &json, const QString &error) {
                QVariantList feeds;
                if (error.isEmpty() && json.value(QStringLiteral("ok")).toBool())
                    feeds = validatedPodcastFeeds(json.value(QStringLiteral("feeds")));
                feeds.prepend(
                    QVariantMap{{QStringLiteral("id"), QStringLiteral("custom")},
                                {QStringLiteral("name"), tr("My own feed")},
                                {QStringLiteral("description"), tr("The podcast address in this add-on's settings.")},
                                {QStringLiteral("language"), QString()},
                                {QStringLiteral("category"), QString()}});
                for (const QVariant &item : feeds) {
                    QVariantMap feed = item.toMap();
                    feed.insert(QStringLiteral("feedId"), feed.value(QStringLiteral("id")));
                    feed.insert(QStringLiteral("id"), plugin.id + u':' + feed.value(QStringLiteral("id")).toString());
                    feed.insert(QStringLiteral("pluginId"), plugin.id);
                    feed.insert(QStringLiteral("pluginName"), plugin.name);
                    *collected << feed;
                }
                if (--(*remaining) > 0)
                    return;
                m_podcastBusy = false;
                m_podcastFeeds = *collected;
                bool known = false;
                for (const QVariant &item : m_podcastFeeds)
                    known = known || item.toMap().value(QStringLiteral("id")).toString() == m_podcastFeedId;
                if (!known && !m_podcastFeeds.isEmpty()) {
                    // Default to the first top podcast, not "My own feed"
                    // (pinned first so it stays visible).
                    m_podcastFeedId = m_podcastFeeds.first().toMap().value(QStringLiteral("id")).toString();
                    for (const QVariant &item : m_podcastFeeds) {
                        if (item.toMap().value(QStringLiteral("feedId")).toString() != QStringLiteral("custom")) {
                            m_podcastFeedId = item.toMap().value(QStringLiteral("id")).toString();
                            break;
                        }
                    }
                }
                emit changed();
                searchPodcasts(QString());
            });
    }
}

void AddonHosts::selectPodcastFeed(const QString &feedId, const QString &query)
{
    if (m_podcastBusy)
        return;
    m_podcastFeedId = feedId.trimmed().left(200);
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
    // The feed id names its provider; a bare legacy id means the
    // preferred source.
    QString pluginId;
    QString feedId = m_podcastFeedId;
    const qsizetype colon = feedId.indexOf(u':');
    if (colon > 0) {
        pluginId = feedId.left(colon);
        feedId = feedId.mid(colon + 1);
    }
    Plugins::Plugin plugin = addons.first();
    for (const Plugins::Plugin &addon : addons)
        if (addon.id == pluginId)
            plugin = addon;
    if (feedId.isEmpty())
        feedId = QStringLiteral("custom");
    QString foundUrl;
    for (const QVariant &item : m_podcastFeeds)
        if (item.toMap().value(QStringLiteral("id")).toString() == m_podcastFeedId)
            foundUrl = item.toMap().value(QStringLiteral("feedUrl")).toString();
    if (!foundUrl.isEmpty())
        feedId = QStringLiteral("found");
    QJsonObject request{{QStringLiteral("action"), QStringLiteral("search")},
                        {QStringLiteral("feedId"), feedId.left(64)},
                        {QStringLiteral("query"), query.trimmed().left(300)},
                        {QStringLiteral("language"), AppSettings::instance()->studyLang().left(20)}};
    if (!foundUrl.isEmpty())
        request.insert(QStringLiteral("settings"), QJsonObject{{QStringLiteral("feedUrl"), foundUrl}});
    m_podcastBusy = true;
    m_podcastError.clear();
    emit changed();
    Plugins::instance()->runTyped(
        plugin, request, Plugins::kPodcastTimeoutMs, [this](const QJsonObject &json, const QString &error) {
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

void AddonHosts::searchPodcastChannels(const QString &query)
{
    if (m_podcastBusy || query.trimmed().isEmpty())
        return;
    const auto addons = Plugins::instance()->pluginsOfType(QStringLiteral("podcast"));
    if (addons.isEmpty())
        return;
    const Plugins::Plugin plugin = addons.first();
    m_podcastBusy = true;
    m_podcastError.clear();
    emit changed();
    Plugins::instance()->runTyped(
        plugin,
        QJsonObject{{QStringLiteral("action"), QStringLiteral("searchFeeds")},
                    {QStringLiteral("query"), query.trimmed().left(300)},
                    {QStringLiteral("language"), AppSettings::instance()->studyLang().left(20)}},
        Plugins::kPodcastTimeoutMs, [this, plugin](const QJsonObject &json, const QString &error) {
            m_podcastBusy = false;
            if (!error.isEmpty() || !json.value(QStringLiteral("ok")).toBool()) {
                m_podcastError = error.isEmpty() ? tr("Podcast search is not available yet.") : error;
            } else {
                QVariantList found = validatedPodcastFeeds(json.value(QStringLiteral("feeds")));
                QVariantList list;
                int i = 0;
                for (const QVariant &item : found) {
                    QVariantMap feed = item.toMap();
                    const QString url = feed.value(QStringLiteral("feedUrl")).toString();
                    if (!url.startsWith(QStringLiteral("https://")))
                        continue;
                    feed.insert(QStringLiteral("feedId"), QStringLiteral("found"));
                    feed.insert(QStringLiteral("id"), plugin.id + QStringLiteral(":found-") + QString::number(i++));
                    feed.insert(QStringLiteral("pluginId"), plugin.id);
                    feed.insert(QStringLiteral("pluginName"), plugin.name);
                    list << feed;
                }
                if (list.isEmpty())
                    m_podcastError = tr("No podcasts found. Try another name.");
                else
                    m_podcastFeeds = list;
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
