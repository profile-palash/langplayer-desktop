#pragma once

#include "wordstore.h"

#include <QObject>
#include <QtQml/qqmlregistration.h>
#include <QVariantList>
#include <QVariantMap>

// Practice host (#135): core keeps the saved-word library, filters, Word
// List, basic Stats, standard game screens and result recording. Each game
// is a word-game add-on: it receives filtered read-only words and returns
// simple round data (match pairs, recall cards, choices, input, or
// statistics rows). No plugin QML/HTML. A game tab exists only while its
// add-on is installed and enabled. The saved-time range and language filter
// apply to the whole Practice window.
class LearningGame : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString range READ range WRITE setRange NOTIFY changed)
    Q_PROPERTY(QString meaningSource READ meaningSource WRITE setMeaningSource NOTIFY changed)
    // Language filter of the Learning screen. Starts as the current study language and goes
    // back to it whenever the study language changes. "all" shows every language.
    Q_PROPERTY(QString languageFilter READ languageFilter WRITE setLanguageFilter NOTIFY changed)
    // [{ code, name }] : the study language, other languages that have saved words, All languages.
    Q_PROPERTY(QVariantList languageChoices READ languageChoices NOTIFY changed)
    Q_PROPERTY(int poolCount READ poolCount NOTIFY changed)
    // Saved words inside the selected saved-time range and language.
    Q_PROPERTY(int totalSaved READ totalSaved NOTIFY changed)
    // Saved words in the selected language at any time (the delete dialog's "all" count).
    Q_PROPERTY(int allSavedCount READ allSavedCount NOTIFY changed)
    Q_PROPERTY(int countNew READ countNew NOTIFY changed)
    Q_PROPERTY(int countLearning READ countLearning NOTIFY changed)
    Q_PROPERTY(int countMastered READ countMastered NOTIFY changed)
    Q_PROPERTY(bool matchReady READ matchReady NOTIFY changed)
    // Saved words the SQL match query can deal right now, capped at the 4 a round wants.
    Q_PROPERTY(int matchAvailable READ matchAvailable NOTIFY changed)
    Q_PROPERTY(bool recallReady READ recallReady NOTIFY changed)
    Q_PROPERTY(bool canStart READ canStart NOTIFY changed)
    Q_PROPERTY(bool roundActive READ roundActive NOTIFY changed)
    Q_PROPERTY(bool roundComplete READ roundComplete NOTIFY changed)
    Q_PROPERTY(int roundNumber READ roundNumber NOTIFY changed)
    Q_PROPERTY(int pairedCount READ pairedCount NOTIFY changed)
    Q_PROPERTY(int score READ score NOTIFY changed)
    Q_PROPERTY(int streak READ streak NOTIFY changed)
    Q_PROPERTY(int attempts READ attempts NOTIFY changed)
    Q_PROPERTY(double accuracy READ accuracy NOTIFY changed)
    Q_PROPERTY(QVariantList words READ words NOTIFY changed)
    Q_PROPERTY(QVariantList meanings READ meanings NOTIFY changed)
    Q_PROPERTY(qint64 selectedWordId READ selectedWordId NOTIFY changed)
    Q_PROPERTY(bool wrongFlash READ wrongFlash NOTIFY changed)
    Q_PROPERTY(qint64 wrongWordId READ wrongWordId NOTIFY changed)
    Q_PROPERTY(qint64 wrongMeaningId READ wrongMeaningId NOTIFY changed)
    Q_PROPERTY(QVariantList wrongMeaningIds READ wrongMeaningIds NOTIFY changed)
    Q_PROPERTY(int lastPoints READ lastPoints NOTIFY changed)
    // First page of the Word List (newest first). The list itself pages
    // through libraryPage() so 10,000 words never load at once (#177).
    Q_PROPERTY(QVariantList library READ library NOTIFY changed)
    Q_PROPERTY(QVariantList attemptHistory READ attemptHistory NOTIFY changed)
    // Saved times in the selected range/language, for the Stats chart.
    Q_PROPERTY(QStringList savedTimes READ savedTimes NOTIFY changed)
    Q_PROPERTY(bool recallActive READ recallActive NOTIFY changed)
    Q_PROPERTY(bool recallComplete READ recallComplete NOTIFY changed)
    Q_PROPERTY(bool recallRevealed READ recallRevealed NOTIFY changed)
    Q_PROPERTY(int recallIndex READ recallIndex NOTIFY changed)
    Q_PROPERTY(int recallCount READ recallCount NOTIFY changed)
    Q_PROPERTY(int recallPick READ recallPick NOTIFY changed)
    Q_PROPERTY(QVariantMap recallCard READ recallCard NOTIFY changed)
    Q_PROPERTY(QVariantList recallChoices READ recallChoices NOTIFY changed)
    // Installed+enabled word-game add-ons: [{id,name,version,kind,tab,description}]
    Q_PROPERTY(QVariantList games READ games NOTIFY changed)
    Q_PROPERTY(bool gameBusy READ gameBusy NOTIFY changed)
    Q_PROPERTY(QString gameError READ gameError NOTIFY changed)
    Q_PROPERTY(QString activeGameId READ activeGameId NOTIFY changed)
    // Generic choices/input/statistics round rendered by core.
    Q_PROPERTY(bool genericActive READ genericActive NOTIFY changed)
    Q_PROPERTY(QString genericKind READ genericKind NOTIFY changed)
    Q_PROPERTY(QString genericTitle READ genericTitle NOTIFY changed)
    Q_PROPERTY(QString genericQuestion READ genericQuestion NOTIFY changed)
    Q_PROPERTY(QString genericCue READ genericCue NOTIFY changed)
    Q_PROPERTY(QVariantList genericChoices READ genericChoices NOTIFY changed)
    Q_PROPERTY(QVariantList genericStats READ genericStats NOTIFY changed)
    Q_PROPERTY(int genericPick READ genericPick NOTIFY changed)
    Q_PROPERTY(bool genericRevealed READ genericRevealed NOTIFY changed)
    Q_PROPERTY(bool genericCorrect READ genericCorrect NOTIFY changed)
    Q_PROPERTY(QString genericMessage READ genericMessage NOTIFY changed)

public:
    explicit LearningGame(QObject *parent = nullptr);

    QString range() const { return m_range; }
    void setRange(const QString &range);
    QString meaningSource() const { return m_meaningSource; }
    void setMeaningSource(const QString &source);
    QString languageFilter() const { return m_languageFilter; }
    void setLanguageFilter(const QString &language);
    QVariantList languageChoices() const;

    int poolCount() const { return m_pool; }
    int totalSaved() const { return m_total; }
    int allSavedCount() const { return m_allSaved; }
    int countNew() const { return m_new; }
    int countLearning() const { return m_learning; }
    int countMastered() const { return m_mastered; }
    bool matchReady() const { return m_matchReady; }
    int matchAvailable() const { return m_matchAvailable; }
    bool recallReady() const { return m_recallReady; }
    bool canStart() const { return m_matchReady; }
    bool roundActive() const { return m_roundActive; }
    bool roundComplete() const { return m_roundComplete; }
    int roundNumber() const { return m_roundNumber; }
    int pairedCount() const;
    int score() const { return m_score; }
    int streak() const { return m_streak; }
    int attempts() const { return m_attempts; }
    double accuracy() const;
    QVariantList words() const;
    QVariantList meanings() const;
    qint64 selectedWordId() const { return m_selectedWord; }
    bool wrongFlash() const { return m_wrongFlash; }
    qint64 wrongWordId() const { return m_wrongWord; }
    qint64 wrongMeaningId() const { return m_wrongMeaning; }
    QVariantList wrongMeaningIds() const;
    int lastPoints() const { return m_lastPoints; }
    QVariantList library() const { return m_library; }
    QVariantList attemptHistory() const;
    QStringList savedTimes() const;
    // Word List paging/filtering in SQL (#177): one page of rows, the
    // filtered total, every filtered id (delete dialog), and one row by
    // id (detail page; empty when it fell out of the filters).
    Q_INVOKABLE QVariantList libraryPage(const QString &query, const QString &status, const QString &sort, int offset,
                                         int limit) const;
    Q_INVOKABLE int libraryTotal(const QString &query, const QString &status) const;
    Q_INVOKABLE QVariantList libraryIds(const QString &query, const QString &status, const QString &sort) const;
    Q_INVOKABLE QVariantMap libraryRow(qint64 id) const;

    bool recallActive() const { return m_recallActive; }
    bool recallComplete() const { return m_recallComplete; }
    bool recallRevealed() const { return m_recallRevealed; }
    int recallIndex() const { return m_recallIndex; }
    int recallCount() const { return int(m_recallDeck.size()); }
    int recallPick() const { return m_recallPick; }
    QVariantMap recallCard() const;
    QVariantList recallChoices() const { return m_choices; }
    QVariantList games() const;
    bool gameBusy() const { return m_gameBusy; }
    QString gameError() const { return m_gameError; }
    QString activeGameId() const { return m_activeGameId; }
    bool genericActive() const { return m_genericActive; }
    QString genericKind() const { return m_genericKind; }
    QString genericTitle() const { return m_genericTitle; }
    QString genericQuestion() const { return m_genericQuestion; }
    QString genericCue() const { return m_genericCue; }
    QVariantList genericChoices() const { return m_genericChoices; }
    QVariantList genericStats() const { return m_genericStats; }
    int genericPick() const { return m_genericPick; }
    bool genericRevealed() const { return m_genericRevealed; }
    bool genericCorrect() const { return m_genericCorrect; }
    QString genericMessage() const { return m_genericMessage; }

    Q_INVOKABLE void reload();
    Q_INVOKABLE void startRound(const QString &pluginId = QString());
    Q_INVOKABLE void nextRound(const QString &pluginId = QString());
    Q_INVOKABLE void selectWord(qint64 id);
    Q_INVOKABLE void selectMeaning(qint64 id);
    Q_INVOKABLE void dropWord(qint64 wordId, qint64 meaningId);
    // Take a placed word out of its slot, back to the word tiles.
    Q_INVOKABLE void unplaceWord(qint64 wordId);
    // Ids of every saved word in the selected language, any saved time: the delete
    // dialog snapshots these so its "all" count cannot drift while it is open.
    Q_INVOKABLE QVariantList allWordIds() const;
    // Deletes the given saved words and refreshes. Returns how many were deleted,
    // or -1 when the delete failed and nothing was removed.
    Q_INVOKABLE int deleteWords(const QVariantList &ids);
    Q_INVOKABLE void startRecall(const QString &pluginId = QString());
    Q_INVOKABLE void pickRecall(int index);
    Q_INVOKABLE void confirmRecall();
    Q_INVOKABLE void nextRecallRound();
    // Start any installed game by add-on id (match/recall/generic).
    Q_INVOKABLE void startGame(const QString &id);
    Q_INVOKABLE void pickGeneric(int index);
    Q_INVOKABLE void answerGeneric(const QString &text);
    Q_INVOKABLE void confirmGeneric();

signals:
    void changed();

private:
    void refreshCounts();
    void refreshLibrary();
    bool syncLive();
    void clearMatch();
    void clearRecall();
    void deal(const QList<qint64> &avoid, const QString &pluginId = QString());
    void requestRound(const QString &pluginId, const QList<qint64> &avoid);
    void clearGeneric();
    void onPluginsChanged();
    void evaluate(qint64 wordId, qint64 meaningId);
    void placeWord(qint64 wordId, qint64 meaningId);
    void gradePlacements();
    // meaning id -> word id placed in that slot but not yet checked
    QHash<qint64, qint64> m_placed;
    void buildChoices();
    bool inLanguage(const WordStore::Row &row) const;
    QVariantMap toVariant(const WordStore::Row &row) const;

    QString m_range = QStringLiteral("week");
    QString m_meaningSource = QStringLiteral("mixed");
    QString m_languageFilter;
    int m_pool = 0;
    int m_total = 0;
    int m_allSaved = 0;
    int m_new = 0;
    int m_learning = 0;
    int m_mastered = 0;
    bool m_matchReady = false;
    int m_matchAvailable = 0;
    bool m_recallReady = false;
    bool m_roundActive = false;
    bool m_roundComplete = false;
    int m_roundNumber = 0;
    int m_score = 0;
    int m_streak = 0;
    int m_attempts = 0;
    int m_correct = 0;
    int m_lastPoints = 0;
    bool m_wrongFlash = false;
    qint64 m_selectedWord = -1;
    qint64 m_wrongWord = -1;
    qint64 m_wrongMeaning = -1;
    QList<qint64> m_wrongWords;
    QList<qint64> m_wrongMeanings;
    QVariantList m_words;
    QVariantList m_meanings;
    QVariantList m_library;
    mutable QVariantList m_attemptHistory;
    mutable bool m_attemptHistoryDirty = true;
    QList<qint64> m_lastIds;

    bool m_recallActive = false;
    bool m_recallComplete = false;
    bool m_recallRevealed = false;
    int m_recallIndex = 0;
    int m_recallPick = -1;
    int m_recallToken = 0;
    QList<WordStore::Row> m_recallDeck;
    QVariantList m_choices;
    QList<qint64> m_recallLastIds;
    QList<QVariantList> m_recallChoicesByCard;
    QString m_matchPluginId;
    QString m_recallPluginId;
    QString m_activeGameId;
    bool m_gameBusy = false;
    QString m_gameError;
    int m_gameToken = 0;
    bool m_genericActive = false;
    QString m_genericKind;
    QString m_genericTitle;
    QString m_genericQuestion;
    QString m_genericCue;
    QVariantList m_genericChoices;
    QVariantList m_genericStats;
    int m_genericPick = -1;
    bool m_genericRevealed = false;
    bool m_genericCorrect = false;
    QString m_genericMessage;
    QString m_genericAnswerId;
    QStringList m_genericAnswers;
    qint64 m_genericWordId = -1;
};
