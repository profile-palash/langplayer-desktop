#include "addonhosts.h"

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
        if (out.size() >= 50)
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
        out << QVariantMap{
            {QStringLiteral("id"), episode.value(QStringLiteral("id")).toString().left(500)},
            {QStringLiteral("title"), title},
            {QStringLiteral("description"), episode.value(QStringLiteral("description")).toString().left(2000)},
            {QStringLiteral("audioUrl"), audioUrl},
            {QStringLiteral("subtitleUrl"), subtitleUrl},
            {QStringLiteral("duration"), episode.value(QStringLiteral("duration")).toString().left(40)}};
    }
    return out;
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
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("search")},
                              {QStringLiteral("query"), query.trimmed().left(300)}};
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
