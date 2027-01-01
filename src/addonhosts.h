#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>
#include <QVariantList>

class QJSEngine;
class QQmlEngine;

// Installed-only hosts for the AI tutor (#148) and podcast (#149)
// add-on contracts. Core keeps the plain screens and validates/caps
// every answer; each provider/service is its own separate add-on with
// its own settings, never combined. No add-on means no surface.
class AddonHosts : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(AddonHosts)
    QML_SINGLETON

    Q_PROPERTY(bool tutorBusy READ tutorBusy NOTIFY changed)
    Q_PROPERTY(QString tutorText READ tutorText NOTIFY changed)
    Q_PROPERTY(QString tutorError READ tutorError NOTIFY changed)
    Q_PROPERTY(QString tutorName READ tutorName NOTIFY changed)
    // Modes the chosen tutor add-on declares ([{id,label}]); old
    // add-ons get chat/grammar/correction (#227).
    Q_PROPERTY(QVariantList tutorModes READ tutorModes NOTIFY changed)
    Q_PROPERTY(bool podcastBusy READ podcastBusy NOTIFY changed)
    Q_PROPERTY(QVariantList episodes READ episodes NOTIFY changed)
    Q_PROPERTY(QString podcastError READ podcastError NOTIFY changed)
    Q_PROPERTY(QString podcastName READ podcastName NOTIFY changed)
    Q_PROPERTY(QVariantList podcastFeeds READ podcastFeeds NOTIFY changed)
    Q_PROPERTY(QString podcastFeedId READ podcastFeedId NOTIFY changed)
    Q_PROPERTY(QString podcastFeedName READ podcastFeedName NOTIFY changed)

public:
    explicit AddonHosts(QObject *parent = nullptr);
    static AddonHosts *instance();
    static AddonHosts *create(QQmlEngine *, QJSEngine *);

    bool tutorBusy() const { return m_tutorBusy; }
    QString tutorText() const { return m_tutorText; }
    QString tutorError() const { return m_tutorError; }
    QString tutorName() const;
    QVariantList tutorModes() const;
    bool podcastBusy() const { return m_podcastBusy; }
    QVariantList episodes() const { return m_episodes; }
    QString podcastError() const { return m_podcastError; }
    QString podcastName() const;
    QVariantList podcastFeeds() const { return m_podcastFeeds; }
    QString podcastFeedId() const { return m_podcastFeedId; }
    QString podcastFeedName() const;

    // mode: one of tutorModes(). History is capped by core.
    Q_INVOKABLE void askTutor(const QString &mode, const QString &text, const QString &studyLang,
                              const QString &nativeLang);
    // Built-in common podcasts from the add-on (one tap to play),
    // plus "My own feed" for the user's RSS address in settings.
    Q_INVOKABLE void loadPodcastFeeds();
    Q_INVOKABLE void selectPodcastFeed(const QString &feedId, const QString &query);
    Q_INVOKABLE void searchPodcasts(const QString &query);
    // Search channels (Podcast Index via server proxy; no key in app/add-on).
    Q_INVOKABLE void searchPodcastChannels(const QString &query);
    Q_INVOKABLE void clearPodcasts();

    // Answer validation, public for tests.
    static QVariantList validatedEpisodes(const QJsonValue &value);
    static QVariantList validatedPodcastFeeds(const QJsonValue &value);
    static QString validatedTutorText(const QJsonObject &json);

signals:
    void changed();

private:
    void askTutorWith(int providerIndex, const QString &mode, const QString &text, const QString &studyLang,
                      const QString &nativeLang);
    bool m_tutorBusy = false;
    QString m_tutorText;
    QString m_tutorError;
    QVariantList m_history;
    bool m_podcastBusy = false;
    QVariantList m_episodes;
    QVariantList m_podcastFeeds;
    QString m_podcastFeedId;
    QString m_podcastError;
};
