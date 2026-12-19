#pragma once

#include <QJsonObject>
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
    Q_PROPERTY(QString contextProvider READ contextProvider WRITE setContextProvider NOTIFY contextProviderChanged)
    Q_PROPERTY(QString contextPrompt READ contextPrompt WRITE setContextPrompt NOTIFY contextPromptChanged)
    Q_PROPERTY(QString googleClientId READ googleClientId WRITE setGoogleClientId NOTIFY googleClientIdChanged)
    Q_PROPERTY(
        QString googleClientSecret READ googleClientSecret WRITE setGoogleClientSecret NOTIFY googleClientSecretChanged)
    Q_PROPERTY(QString googleEmail READ googleEmail WRITE setGoogleEmail NOTIFY googleEmailChanged)
    Q_PROPERTY(
        QString googleRefreshToken READ googleRefreshToken WRITE setGoogleRefreshToken NOTIFY googleRefreshTokenChanged)
    Q_PROPERTY(QString backupSchedule READ backupSchedule WRITE setBackupSchedule NOTIFY backupScheduleChanged)
    Q_PROPERTY(QString lastBackupAt READ lastBackupAt WRITE setLastBackupAt NOTIFY lastBackupAtChanged)
    Q_PROPERTY(qint64 lastBackupBytes READ lastBackupBytes WRITE setLastBackupBytes NOTIFY lastBackupBytesChanged)
    Q_PROPERTY(QString lastBackupFileId READ lastBackupFileId WRITE setLastBackupFileId NOTIFY lastBackupFileIdChanged)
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
    QString contextProvider() const;
    void setContextProvider(const QString &v);
    QString contextPrompt() const;
    void setContextPrompt(const QString &v);
    Q_INVOKABLE void resetContextPrompt();
    QString googleClientId() const;
    void setGoogleClientId(const QString &v);
    QString googleClientSecret() const;
    void setGoogleClientSecret(const QString &v);
    QString googleEmail() const;
    void setGoogleEmail(const QString &v);
    QString googleRefreshToken() const;
    void setGoogleRefreshToken(const QString &v);
    QString backupSchedule() const;
    void setBackupSchedule(const QString &v);
    QString lastBackupAt() const;
    void setLastBackupAt(const QString &v);
    qint64 lastBackupBytes() const;
    void setLastBackupBytes(qint64 v);
    QString lastBackupFileId() const;
    void setLastBackupFileId(const QString &v);
    QJsonObject exportJson() const;
    void importJson(const QJsonObject &object);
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
    void contextProviderChanged();
    void contextPromptChanged();
    void googleClientIdChanged();
    void googleClientSecretChanged();
    void googleEmailChanged();
    void googleRefreshTokenChanged();
    void backupScheduleChanged();
    void lastBackupAtChanged();
    void lastBackupBytesChanged();
    void lastBackupFileIdChanged();
    void recentChanged();

private:
    template <typename T>
    void store(const char *key, const T &value, void (AppSettings::*signal)());

    QSettings m_settings;
};
