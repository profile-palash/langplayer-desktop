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
    Q_PROPERTY(double subtitleScale READ subtitleScale WRITE setSubtitleScale NOTIFY subtitleScaleChanged)
    // Text size in the Practice games (0.8-1.4, chosen beside the language picker there).
    Q_PROPERTY(double gameFontScale READ gameFontScale WRITE setGameFontScale NOTIFY gameFontScaleChanged)
    // Speak a word with Qt text-to-speech when it is clicked.
    Q_PROPERTY(bool autoPlayWordAudio READ autoPlayWordAudio WRITE setAutoPlayWordAudio NOTIFY autoPlayWordAudioChanged)
    // Who speaks a word (#161, #229): "system" (the computer voice,
    // Qt text-to-speech, always available as a choice) or the id of
    // one installed voice add-on, named by its manifest name in the
    // picker. The old stored value "voice" is migrated once to the
    // installed voice add-on's id. If the chosen add-on is removed or
    // switched off the computer voice speaks instead, and the choice
    // is kept for when it returns.
    Q_PROPERTY(QString speechProvider READ speechProvider WRITE setSpeechProvider NOTIFY speechProviderChanged)
    // How many times Auto plays each subtitle before continuing: 3, 5, 10, 20, or 0 = keep repeating.
    Q_PROPERTY(int autoRepeatCount READ autoRepeatCount WRITE setAutoRepeatCount NOTIFY autoRepeatCountChanged)
    // Dictionary lookups use downloaded packs only, with no online dictionary, translation or word help.
    Q_PROPERTY(bool offlineDictionary READ offlineDictionary WRITE setOfflineDictionary NOTIFY offlineDictionaryChanged)
    // Touchpad gestures on the video (tap, swipe, scroll, pinch). On by default.
    Q_PROPERTY(bool touchpadGestures READ touchpadGestures WRITE setTouchpadGestures NOTIFY touchpadGesturesChanged)
    // light | dark | system
    Q_PROPERTY(QString themeMode READ themeMode WRITE setThemeMode NOTIFY themeModeChanged)
    // Installed theme add-on chosen in Settings > Look; empty = the
    // built-in Default look. If that add-on is removed or switched off,
    // the Default look returns at once (issue #150).
    Q_PROPERTY(QString activeThemeId READ activeThemeId WRITE setActiveThemeId NOTIFY activeThemeIdChanged)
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
    Q_PROPERTY(QString asrPluginId READ asrPluginId WRITE setAsrPluginId NOTIFY asrPluginIdChanged)
    Q_PROPERTY(QString asrLanguage READ asrLanguage WRITE setAsrLanguage NOTIFY asrLanguageChanged)
    // Google email/refresh token stay C++-only: QML shows sign-in state
    // through GoogleAuth, never the token itself (#134).
    Q_PROPERTY(QString backupSchedule READ backupSchedule WRITE setBackupSchedule NOTIFY backupScheduleChanged)
    Q_PROPERTY(QString backupPluginId READ backupPluginId WRITE setBackupPluginId NOTIFY backupPluginIdChanged)
    Q_PROPERTY(QStringList recent READ recent NOTIFY recentChanged)
    // Preferred add-on per capability (#227): capability -> plugin id,
    // empty/absent = automatic (today's choice). Capabilities are
    // plain keys like "translate", "translate:en>bn", "source:host",
    // "word-game:match"; see Plugins::providerGroups().
    Q_PROPERTY(QVariantMap preferredProviders READ preferredProviders NOTIFY preferredProvidersChanged)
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
    double subtitleScale() const;
    void setSubtitleScale(double v);
    double gameFontScale() const;
    void setGameFontScale(double v);
    bool autoPlayWordAudio() const;
    void setAutoPlayWordAudio(bool v);
    QString speechProvider() const;
    void setSpeechProvider(const QString &v);
    int autoRepeatCount() const;
    void setAutoRepeatCount(int v);
    bool offlineDictionary() const;
    void setOfflineDictionary(bool v);
    bool touchpadGestures() const;
    void setTouchpadGestures(bool v);
    QString themeMode() const;
    void setThemeMode(const QString &v);
    QString activeThemeId() const;
    void setActiveThemeId(const QString &v);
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
    QString asrPluginId() const;
    void setAsrPluginId(const QString &v);
    QString asrLanguage() const;
    void setAsrLanguage(const QString &v);
    QString googleEmail() const;
    void setGoogleEmail(const QString &v);
    QString googleRefreshToken() const;
    void setGoogleRefreshToken(const QString &v);
    QString backupSchedule() const;
    void setBackupSchedule(const QString &v);
    QString backupPluginId() const;
    void setBackupPluginId(const QString &v);
    // Per-backup-add-on last-backup state (#134), stored on this
    // computer only and never exported in a backup archive.
    QString backupState(const QString &pluginId, const QString &field) const;
    void setBackupState(const QString &pluginId, const QString &field, const QString &value);
    QJsonObject exportJson() const;
    // mergeHistory: keep this computer's history and merge the backup's in (#173).
    void importJson(const QJsonObject &object, bool mergeHistory = false);
    QStringList recent() const;
    QVariantList languages() const;

    QString preferredProvider(const QString &capability) const;
    Q_INVOKABLE void setPreferredProvider(const QString &capability, const QString &pluginId);
    QVariantMap preferredProviders() const;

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
    // Source plugin id recorded with the entry (#230), empty for
    // local/web/legacy entries that only stored a display name.
    Q_INVOKABLE QString recentSourcePluginId(const QString &location) const;
    bool recentHasStoredSource(const QString &location) const;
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
    void subtitleScaleChanged();
    void gameFontScaleChanged();
    void autoPlayWordAudioChanged();
    void speechProviderChanged();
    void autoRepeatCountChanged();
    void offlineDictionaryChanged();
    void touchpadGesturesChanged();
    void themeModeChanged();
    void activeThemeIdChanged();
    void hwdecChanged();
    void defaultQualityHeightChanged();
    void streamEngineChanged();
    void prefetchTranscriptChanged();
    void cacheForwardMiBChanged();
    void cacheBackMiBChanged();
    void asrModelChanged();
    void asrPluginIdChanged();
    void asrLanguageChanged();
    void googleEmailChanged();
    void googleRefreshTokenChanged();
    void backupScheduleChanged();
    void backupPluginIdChanged();
    void backupStateChanged();
    void recentChanged();
    void preferredProvidersChanged();

private:
    template <typename T>
    void store(const char *key, const T &value, void (AppSettings::*signal)());

    void migrate();

    mutable QSettings m_settings; // history migration runs from const getters
};
