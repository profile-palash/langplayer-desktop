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
    // "fit" (default, whole picture), "fill" (crop edges), "unscaled" (original size, centred).
    Q_PROPERTY(QString videoFit READ videoFit WRITE setVideoFit NOTIFY videoFitChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(QString translationProvider READ translationProvider WRITE setTranslationProvider NOTIFY
                   translationProviderChanged)
    // AI APIs (Settings → AI APIs). Translation and Context AI only pick one of these.
    Q_PROPERTY(QString deeplApiKey READ deeplApiKey WRITE setDeeplApiKey NOTIFY aiApisChanged)
    Q_PROPERTY(QString geminiApiKey READ geminiApiKey WRITE setGeminiApiKey NOTIFY aiApisChanged)
    Q_PROPERTY(QString openaiApiKey READ openaiApiKey WRITE setOpenaiApiKey NOTIFY aiApisChanged)
    Q_PROPERTY(QString openaiBaseUrl READ openaiBaseUrl WRITE setOpenaiBaseUrl NOTIFY aiApisChanged)
    Q_PROPERTY(QString openaiModel READ openaiModel WRITE setOpenaiModel NOTIFY aiApisChanged)
    // Bumped whenever an AI API key, base URL or model changes, so QML can rebuild its lists.
    Q_PROPERTY(int aiApisRevision READ aiApisRevision NOTIFY aiApisChanged)
    // Managed list of AI APIs. Each entry: {id, name, type, apiKey, baseUrl, model}.
    // type is openai | gemini | deepl | anthropic.
    Q_PROPERTY(QVariantList aiApis READ aiApis NOTIFY aiApisChanged)
    Q_PROPERTY(double subtitleScale READ subtitleScale WRITE setSubtitleScale NOTIFY subtitleScaleChanged)
    // Text size in the Practice games (0.8-1.4, chosen beside the language picker there).
    Q_PROPERTY(double gameFontScale READ gameFontScale WRITE setGameFontScale NOTIFY gameFontScaleChanged)
    // Speak a word with Qt text-to-speech when it is clicked.
    Q_PROPERTY(bool autoPlayWordAudio READ autoPlayWordAudio WRITE setAutoPlayWordAudio NOTIFY autoPlayWordAudioChanged)
    // How many times Auto plays each subtitle before continuing: 3, 5, 10, 20, or 0 = keep repeating.
    Q_PROPERTY(int autoRepeatCount READ autoRepeatCount WRITE setAutoRepeatCount NOTIFY autoRepeatCountChanged)
    // Dictionary lookups use downloaded packs only, with no online dictionary, translation or word help.
    Q_PROPERTY(bool offlineDictionary READ offlineDictionary WRITE setOfflineDictionary NOTIFY offlineDictionaryChanged)
    // Touchpad gestures on the video (tap, swipe, scroll, pinch). On by default.
    Q_PROPERTY(bool touchpadGestures READ touchpadGestures WRITE setTouchpadGestures NOTIFY touchpadGesturesChanged)
    // light | dark | system
    Q_PROPERTY(QString themeMode READ themeMode WRITE setThemeMode NOTIFY themeModeChanged)
    Q_PROPERTY(QString hwdec READ hwdec WRITE setHwdec NOTIFY hwdecChanged)
    // Default height for plugin videos (720 unless changed; 0 = Auto).
    Q_PROPERTY(int defaultQualityHeight READ defaultQualityHeight WRITE setDefaultQualityHeight NOTIFY
                   defaultQualityHeightChanged)
    Q_PROPERTY(bool streamEngine READ streamEngine WRITE setStreamEngine NOTIFY streamEngineChanged)
    Q_PROPERTY(
        bool prefetchTranscript READ prefetchTranscript WRITE setPrefetchTranscript NOTIFY prefetchTranscriptChanged)
    Q_PROPERTY(int cacheForwardMiB READ cacheForwardMiB WRITE setCacheForwardMiB NOTIFY cacheForwardMiBChanged)
    Q_PROPERTY(int cacheBackMiB READ cacheBackMiB WRITE setCacheBackMiB NOTIFY cacheBackMiBChanged)
    Q_PROPERTY(QString asrModel READ asrModel WRITE setAsrModel NOTIFY asrModelChanged)
    Q_PROPERTY(QString contextProvider READ contextProvider WRITE setContextProvider NOTIFY contextProviderChanged)
    Q_PROPERTY(QString contextPrompt READ contextPrompt WRITE setContextPrompt NOTIFY contextPromptChanged)
    // Model chosen for Context AI on the selected AI API. Empty means the model saved on that API.
    Q_PROPERTY(QString contextModel READ contextModel WRITE setContextModel NOTIFY contextModelChanged)
    Q_PROPERTY(QStringList contextModelChoices READ contextModelChoices NOTIFY contextModelsChanged)
    Q_PROPERTY(bool contextModelsBusy READ contextModelsBusy NOTIFY contextModelsChanged)
    Q_PROPERTY(QString contextModelsError READ contextModelsError NOTIFY contextModelsChanged)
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
    // No default parent: QML must use create() below, so QML and C++ share one instance.
    explicit AppSettings(QObject *parent);

    // The app has one settings object; QML's singleton is the same instance.
    static AppSettings *instance();
    static AppSettings *create(QQmlEngine *, QJSEngine *);

    QString studyLang() const;
    void setStudyLang(const QString &v);
    QString nativeLang() const;
    void setNativeLang(const QString &v);
    QString layout() const;
    void setLayout(const QString &v);
    QString videoFit() const;
    void setVideoFit(const QString &v);
    double volume() const;
    void setVolume(double v);
    QString translationProvider() const;
    void setTranslationProvider(const QString &v);
    QString deeplApiKey() const;
    void setDeeplApiKey(const QString &v);
    QString geminiApiKey() const;
    void setGeminiApiKey(const QString &v);
    QString openaiApiKey() const;
    void setOpenaiApiKey(const QString &v);
    QString openaiBaseUrl() const;
    void setOpenaiBaseUrl(const QString &v);
    QString openaiModel() const;
    void setOpenaiModel(const QString &v);
    int aiApisRevision() const { return m_aiApisRevision; }
    // The key Translation or Context AI should send for "deepl", "gemini" or "openai".
    QString aiApiKey(const QString &provider) const;
    // True when that AI API has what it needs (a key; OpenAI-compatible also a base URL).
    Q_INVOKABLE bool aiApiConfigured(const QString &provider) const;
    QVariantList aiApis() const;
    Q_INVOKABLE QString addAiApi(const QString &name, const QString &type);
    Q_INVOKABLE void updateAiApi(const QString &id, const QString &field, const QString &value);
    Q_INVOKABLE void removeAiApi(const QString &id);
    // Entry with this id, or empty map.
    Q_INVOKABLE QVariantMap aiApi(const QString &id) const;
    // The AI API entry chosen for Translation / Context AI (empty if none).
    QVariantMap translationApi() const;
    QVariantMap contextApi() const;
    QString contextModel() const;
    void setContextModel(const QString &v);
    QStringList contextModelChoices() const { return m_contextModelChoices; }
    bool contextModelsBusy() const { return m_contextModelsBusy; }
    QString contextModelsError() const { return m_contextModelsError; }
    // Asks the selected Context AI API for its model list (OpenAI-compatible /models,
    // Gemini models, Anthropic /v1/models). Typing a model name always stays possible.
    Q_INVOKABLE void refreshContextModels();
    double subtitleScale() const;
    void setSubtitleScale(double v);
    double gameFontScale() const;
    void setGameFontScale(double v);
    bool autoPlayWordAudio() const;
    void setAutoPlayWordAudio(bool v);
    int autoRepeatCount() const;
    void setAutoRepeatCount(int v);
    bool offlineDictionary() const;
    void setOfflineDictionary(bool v);
    bool touchpadGestures() const;
    void setTouchpadGestures(bool v);
    QString themeMode() const;
    void setThemeMode(const QString &v);
    QString hwdec() const;
    void setHwdec(const QString &v);
    int defaultQualityHeight() const;
    void setDefaultQualityHeight(int v);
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
    QString googleEmail() const;
    void setGoogleEmail(const QString &v);
    QString googleRefreshToken() const;
    void setGoogleRefreshToken(const QString &v);
    // Bring-your-own Google OAuth client (for builds without a compiled-in
    // secret, e.g. self-compiled). Stored in the settings file, not encrypted, and
    // never included in backup exports. Empty when not set.
    QString googleOwnClientId() const;
    void setGoogleOwnClientId(const QString &v);
    QString googleOwnClientSecret() const;
    void setGoogleOwnClientSecret(const QString &v);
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

    Q_INVOKABLE void addRecent(const QString &location, const QString &title = QString());
    Q_INVOKABLE void removeRecent(const QString &location);
    // Remember the real title (e.g. from an online video) for a history entry.
    Q_INVOKABLE void setRecentTitle(const QString &location, const QString &title);
    Q_INVOKABLE void setRecentSource(const QString &location, const QString &source);
    Q_INVOKABLE void clearRecent();
    // Stored title if known, else basename of a recent path or URL, for the home history list.
    Q_INVOKABLE QString recentLabel(const QString &location) const;
    // Small source tag: "Local" file, "Web" direct link, or the source plugin name.
    Q_INVOKABLE QString recentSource(const QString &location) const;
    // The subtitle track/language the user chose as the translation for one
    // video (keyed by its source link/path, like watch history), as an opaque
    // descriptor string Session builds. Empty means automatic translation.
    QString translationChoice(const QString &location) const;
    void setTranslationChoice(const QString &location, const QString &choice);

signals:
    void studyLangChanged();
    void nativeLangChanged();
    void layoutChanged();
    void videoFitChanged();
    void volumeChanged();
    void translationProviderChanged();
    void aiApisChanged();
    void subtitleScaleChanged();
    void gameFontScaleChanged();
    void autoPlayWordAudioChanged();
    void autoRepeatCountChanged();
    void offlineDictionaryChanged();
    void touchpadGesturesChanged();
    void themeModeChanged();
    void hwdecChanged();
    void defaultQualityHeightChanged();
    void streamEngineChanged();
    void prefetchTranscriptChanged();
    void cacheForwardMiBChanged();
    void cacheBackMiBChanged();
    void asrModelChanged();
    void contextProviderChanged();
    void contextPromptChanged();
    void contextModelChanged();
    void contextModelsChanged();
    void googleEmailChanged();
    void googleRefreshTokenChanged();
    void googleOwnClientChanged();
    void backupScheduleChanged();
    void lastBackupAtChanged();
    void lastBackupBytesChanged();
    void lastBackupFileIdChanged();
    void recentChanged();

private:
    template <typename T>
    void store(const char *key, const T &value, void (AppSettings::*signal)());

    void migrate();
    void migrateAiList();
    QJsonArray aiList() const;
    void setAiList(const QJsonArray &list);

    mutable QSettings m_settings; // history migration runs from const getters
    int m_aiApisRevision = 0;
    QStringList m_contextModelChoices;
    QString m_contextModelsError;
    QString m_contextModelsApiId;
    bool m_contextModelsBusy = false;
    int m_contextModelsSerial = 0;
    class QNetworkAccessManager *m_nam = nullptr;
};
