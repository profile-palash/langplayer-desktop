#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>
#include <QVariantList>

// Host for subtitle-search add-ons (issue #141). Searching an outside
// subtitle service (OpenSubtitles first) is fast-changing provider work,
// so it lives in an add-on (manifest "type": "subtitle-search"), never in
// core: no service endpoints, keys or result formats are hardcoded here.
// Core keeps the stable parts: this dialog state, validating and capping
// whatever the add-on returns, parsing the downloaded subtitle text, and
// applying it safely. Manual subtitle file load stays core and always
// works with no add-on installed.
//
// Contract (docs/PLUGINS.md): core sends
//   {"action":"search","query":...,"language":"en","settings":{...}}
// and the add-on answers {"ok":true,"results":[{"id":...,"name":...,
// "language":...,"downloads":123,"trusted":true,"hearingImpaired":false,
// "hd":true}, ...]}. Download sends {"action":"download","id":...,
// "name":...,"settings":{...}} and the add-on answers
// {"ok":true,"name":...,"text":...}. The add-on is re-looked-up for
// every request, so an updated add-on is used without restarting and a
// removed/disabled one fails plainly.
class SubtitleSearchClient : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by Session")

    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchingChanged)
    Q_PROPERTY(bool downloading READ downloading NOTIFY downloadingChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY errorTextChanged)
    // Name of the installed subtitle-search add-on ("OpenSubtitles"), or
    // empty when none is installed and enabled. The dialog title uses it,
    // so core never names a service itself.
    Q_PROPERTY(QString providerName READ providerName NOTIFY providerNameChanged)

public:
    explicit SubtitleSearchClient(QObject *parent = nullptr);

    QVariantList results() const { return m_results; }
    bool searching() const { return m_searching; }
    bool downloading() const { return m_downloading; }
    QString errorText() const { return m_error; }
    QString providerName() const;

    // query: movie / show title (or release name). language: ISO 639-1 (e.g. "en").
    Q_INVOKABLE void search(const QString &query, const QString &language);
    // id is the opaque result id the add-on returned; core never parses it.
    Q_INVOKABLE void download(const QString &id, const QString &name, const QString &providerId = QString());
    Q_INVOKABLE void clear();
    Q_INVOKABLE void cancel();

signals:
    void resultsChanged();
    void searchingChanged();
    void downloadingChanged();
    void errorTextChanged();
    void providerNameChanged();
    // Emitted after a successful download; Session loads the cues from `text`.
    void subtitleReady(const QString &name, const QString &text);

private:
    void setError(const QString &text);
    void setSearching(bool on);
    void setDownloading(bool on);

    QVariantList m_results;
    QString m_error;
    bool m_searching = false;
    bool m_downloading = false;
    int m_serial = 0;
};
