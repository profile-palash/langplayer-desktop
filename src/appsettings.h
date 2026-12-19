#pragma once

#include <QObject>
#include <QSettings>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <QVariantList>

class QJSEngine;
class QQmlEngine;

// Persistent preferences (QSettings: registry on Windows, plist on macOS, ini on Linux).
class AppSettings : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Settings)
    QML_SINGLETON

    Q_PROPERTY(QString studyLang READ studyLang WRITE setStudyLang NOTIFY studyLangChanged)
    Q_PROPERTY(QString nativeLang READ nativeLang WRITE setNativeLang NOTIFY nativeLangChanged)
    Q_PROPERTY(QString layout READ layout WRITE setLayout NOTIFY layoutChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(QString translationProvider READ translationProvider WRITE setTranslationProvider NOTIFY
                   translationProviderChanged)
    Q_PROPERTY(QString apiKey READ apiKey WRITE setApiKey NOTIFY apiKeyChanged)
    Q_PROPERTY(QString openaiBaseUrl READ openaiBaseUrl WRITE setOpenaiBaseUrl NOTIFY openaiBaseUrlChanged)
    Q_PROPERTY(QString openaiModel READ openaiModel WRITE setOpenaiModel NOTIFY openaiModelChanged)
    Q_PROPERTY(double subtitleScale READ subtitleScale WRITE setSubtitleScale NOTIFY subtitleScaleChanged)
    // Play the free dictionary pronunciation when a word is clicked.
    Q_PROPERTY(bool autoPlayWordAudio READ autoPlayWordAudio WRITE setAutoPlayWordAudio NOTIFY autoPlayWordAudioChanged)
    Q_PROPERTY(QString hwdec READ hwdec WRITE setHwdec NOTIFY hwdecChanged)
    Q_PROPERTY(bool streamEngine READ streamEngine WRITE setStreamEngine NOTIFY streamEngineChanged)
    Q_PROPERTY(
        bool prefetchTranscript READ prefetchTranscript WRITE setPrefetchTranscript NOTIFY prefetchTranscriptChanged)
    Q_PROPERTY(int cacheForwardMiB READ cacheForwardMiB WRITE setCacheForwardMiB NOTIFY cacheForwardMiBChanged)
    Q_PROPERTY(int cacheBackMiB READ cacheBackMiB WRITE setCacheBackMiB NOTIFY cacheBackMiBChanged)
    Q_PROPERTY(QString asrModel READ asrModel WRITE setAsrModel NOTIFY asrModelChanged)
    Q_PROPERTY(QStringList recent READ recent NOTIFY recentChanged)
    Q_PROPERTY(QVariantList languages READ languages CONSTANT)

public:
    explicit AppSettings(QObject *parent = nullptr);

    // The app has one settings object; QML's singleton is the same instance.
    static AppSettings *instance();
    static AppSettings *create(QQmlEngine *, QJSEngine *);

    QString studyLang() const;
    void setStudyLang(const QString &v);
    QString nativeLang() const;
    void setNativeLang(const QString &v);
    QString layout() const;
    void setLayout(const QString &v);
    double volume() const;
    void setVolume(double v);
    QString translationProvider() const;
    void setTranslationProvider(const QString &v);
    QString apiKey() const;
    void setApiKey(const QString &v);
    QString openaiBaseUrl() const;
    void setOpenaiBaseUrl(const QString &v);
    QString openaiModel() const;
    void setOpenaiModel(const QString &v);
    double subtitleScale() const;
    void setSubtitleScale(double v);
    bool autoPlayWordAudio() const;
    void setAutoPlayWordAudio(bool v);
    QString hwdec() const;
    void setHwdec(const QString &v);
    bool streamEngine() const;
    void setStreamEngine(bool v);
    bool prefetchTranscript() const;
    void setPrefetchTranscript(bool v);
    int cacheForwardMiB() const;
    void setCacheForwardMiB(int v);
    int cacheBackMiB() const;
    void setCacheBackMiB(int v);
    QString asrModel() const;
    void setAsrModel(const QString &v);
    QStringList recent() const;
    QVariantList languages() const;

    Q_INVOKABLE void addRecent(const QString &location);
    Q_INVOKABLE void clearRecent();
    // Basename of a recent path or URL, for the home-screen history list.
    Q_INVOKABLE QString recentLabel(const QString &location) const;

signals:
    void studyLangChanged();
    void nativeLangChanged();
    void layoutChanged();
    void volumeChanged();
    void translationProviderChanged();
    void apiKeyChanged();
    void openaiBaseUrlChanged();
    void openaiModelChanged();
    void subtitleScaleChanged();
    void autoPlayWordAudioChanged();
    void hwdecChanged();
    void streamEngineChanged();
    void prefetchTranscriptChanged();
    void cacheForwardMiBChanged();
    void cacheBackMiBChanged();
    void asrModelChanged();
    void recentChanged();

private:
    template <typename T>
    void store(const char *key, const T &value, void (AppSettings::*signal)());

    QSettings m_settings;
};
