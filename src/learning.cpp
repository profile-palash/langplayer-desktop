#include "learning.h"

#include "appsettings.h"
#include "languages.h"
#include "plugins.h"
#include "wordstore.h"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QRandomGenerator>
#include <QSet>
#include <QTimer>

namespace {
struct MeaningText {
    QString text;
    QString source; // "ai" or "dictionary"
};

void shuffleList(QVariantList *list)
{
    for (int i = list->size() - 1; i > 0; --i) {
        const int j = int(QRandomGenerator::global()->bounded(i + 1));
        list->swapItemsAt(i, j);
    }
}

QVariantMap wordCard(const WordStore::Row &row)
{
    return QVariantMap{
        {QStringLiteral("id"), row.id},
        {QStringLiteral("text"), row.word},
        {QStringLiteral("status"), row.status},
        {QStringLiteral("cues"), QVariant(row.cues)},
        {QStringLiteral("activeCue"), row.cues.value(2)},
        {QStringLiteral("locked"), false},
        {QStringLiteral("correctCount"), row.correctCount},
        {QStringLiteral("wrongCount"), row.wrongCount},
        {QStringLiteral("consecutiveCorrect"), row.consecutiveCorrect},
    };
}

QVariantMap meaningCard(const WordStore::Row &row, const MeaningText &meaning)
{
    return QVariantMap{
        {QStringLiteral("id"), row.id},
        {QStringLiteral("text"), meaning.text},
        {QStringLiteral("source"), meaning.source},
        {QStringLiteral("word"), row.word},
        {QStringLiteral("locked"), false},
        {QStringLiteral("points"), 0},
    };
}

bool isLocked(const QVariantList &list, qint64 id)
{
    for (const QVariant &value : list) {
        const QVariantMap map = value.toMap();
        if (map.value(QStringLiteral("id")).toLongLong() == id)
            return map.value(QStringLiteral("locked")).toBool();
    }
    return false;
}

void lockCard(QVariantList *list, qint64 id, int points)
{
    for (int i = 0; i < list->size(); ++i) {
        QVariantMap map = list->at(i).toMap();
        if (map.value(QStringLiteral("id")).toLongLong() != id)
            continue;
        map.insert(QStringLiteral("locked"), true);
        if (points > 0)
            map.insert(QStringLiteral("points"), points);
        (*list)[i] = map;
    }
}
QString cappedText(const QJsonValue &value, int cap)
{
    return value.toString().trimmed().left(cap);
}
} // namespace

LearningGame::LearningGame(QObject *parent)
    : QObject(parent)
{
    connect(WordStore::instance(), &WordStore::wordsChanged, this, &LearningGame::reload);
    connect(Plugins::instance(), &Plugins::changed, this, &LearningGame::onPluginsChanged);
    m_languageFilter = AppSettings::instance()->studyLang();
    connect(AppSettings::instance(), &AppSettings::studyLangChanged, this, [this] {
        m_languageFilter = AppSettings::instance()->studyLang();
        m_roundNumber = 0;
        m_lastIds.clear();
        m_recallLastIds.clear();
        clearMatch();
        clearRecall();
        reload();
    });
    reload();
}

void LearningGame::setLanguageFilter(const QString &language)
{
    const QString next = language.trimmed().isEmpty() ? AppSettings::instance()->studyLang() : language.trimmed();
    if (m_languageFilter == next)
        return;
    m_languageFilter = next;
    m_roundNumber = 0;
    m_lastIds.clear();
    m_recallLastIds.clear();
    clearMatch();
    clearRecall();
    reload();
}

bool LearningGame::inLanguage(const WordStore::Row &row) const
{
    if (m_languageFilter == u"all")
        return true;
    if (row.language.isEmpty())
        return true;
    return row.language.compare(m_languageFilter, Qt::CaseInsensitive) == 0;
}

QVariantList LearningGame::languageChoices() const
{
    QVariantList out;
    QStringList codes;
    const QString study = AppSettings::instance()->studyLang();
    codes << study;
    for (const QString &code : WordStore::instance()->savedLanguages()) {
        if (!codes.contains(code, Qt::CaseInsensitive))
            codes << code;
    }
    for (const QString &code : codes) {
        const QString name = Languages::displayName(code);
        out << QVariantMap{{QStringLiteral("code"), code}, {QStringLiteral("name"), name.isEmpty() ? code : name}};
    }
    out << QVariantMap{{QStringLiteral("code"), QStringLiteral("all")}, {QStringLiteral("name"), tr("All languages")}};
    return out;
}

void LearningGame::setRange(const QString &range)
{
    if (range != u"day" && range != u"week" && range != u"month" && range != u"all")
        return;
    if (m_range == range)
        return;
    m_range = range;
    m_roundNumber = 0;
    m_lastIds.clear();
    m_recallLastIds.clear();
    clearMatch();
    clearRecall();
    reload();
}

void LearningGame::setMeaningSource(const QString &source)
{
    if (source != u"mixed" && source != u"ai" && source != u"dictionary")
        return;
    if (m_meaningSource == source)
        return;
    m_meaningSource = source;
    m_roundNumber = 0;
    m_lastIds.clear();
    clearMatch();
    // The choice belongs to the Match add-on's settings (#135); core only
    // mirrors it for readiness counts. Writing it emits Plugins::changed,
    // which reloads through onPluginsChanged.
    bool wrote = false;
    for (const Plugins::Plugin &plugin : Plugins::instance()->gamePlugins()) {
        if (plugin.gameKind != u"match")
            continue;
        for (const QJsonValue &field : plugin.settingsSchema)
            if (field.toObject().value(QStringLiteral("key")).toString() == QStringLiteral("meaningSource")) {
                Plugins::instance()->setPluginSetting(plugin.id, QStringLiteral("meaningSource"), source);
                wrote = true;
            }
    }
    if (!wrote)
        reload();
}

double LearningGame::accuracy() const
{
    if (m_attempts <= 0)
        return 0;
    return double(m_correct) / double(m_attempts);
}

int LearningGame::pairedCount() const
{
    int n = 0;
    for (const QVariant &value : m_words) {
        if (value.toMap().value(QStringLiteral("locked")).toBool())
            ++n;
    }
    return n;
}

QVariantMap LearningGame::recallCard() const
{
    if (m_recallIndex < 0 || m_recallIndex >= m_recallDeck.size())
        return {};
    return toVariant(m_recallDeck.at(m_recallIndex));
}

QVariantMap LearningGame::toVariant(const WordStore::Row &row) const
{
    const QString ai = row.aiContextDefinition.trimmed();
    QString snippet = !ai.isEmpty() ? ai : row.dictDefinition.trimmed();
    const int lineBreak = snippet.indexOf(u'\n');
    if (lineBreak >= 0)
        snippet = snippet.left(lineBreak).trimmed();
    const int attempts = row.correctCount + row.wrongCount;
    const double accuracy = attempts == 0 ? 0.0 : double(row.correctCount) / double(attempts);

    QDateTime saved = QDateTime::fromString(row.savedAt, Qt::ISODateWithMs);
    if (!saved.isValid())
        saved = QDateTime::fromString(row.savedAt, Qt::ISODate);
    QString savedLabel;
    if (saved.isValid())
        savedLabel = QLocale(QLocale::English).toString(saved.toLocalTime(), QStringLiteral("MMM d, HH:mm"));

    return QVariantMap{
        {QStringLiteral("id"), row.id},
        {QStringLiteral("word"), row.word},
        {QStringLiteral("wordNorm"), row.wordNorm},
        {QStringLiteral("cues"), QVariant(row.cues)},
        {QStringLiteral("activeCue"), row.cues.value(2)},
        {QStringLiteral("dictDefinition"), row.dictDefinition},
        {QStringLiteral("aiContextDefinition"), row.aiContextDefinition},
        {QStringLiteral("translation"), row.translation},
        {QStringLiteral("ipa"), row.ipa},
        {QStringLiteral("language"), row.language},
        {QStringLiteral("source"), row.source},
        {QStringLiteral("snippet"), snippet},
        {QStringLiteral("status"), row.status.isEmpty() ? QStringLiteral("new") : row.status},
        {QStringLiteral("correctCount"), row.correctCount},
        {QStringLiteral("wrongCount"), row.wrongCount},
        {QStringLiteral("consecutiveCorrect"), row.consecutiveCorrect},
        {QStringLiteral("savedAt"), row.savedAt},
        {QStringLiteral("savedLabel"), savedLabel},
        {QStringLiteral("accuracy"), accuracy},
    };
}

void LearningGame::refreshCounts()
{
    // Counts follow the language and saved-time filters, so every Practice tab
    // counts exactly what it shows. allSavedCount stays all-time for the
    // delete dialog and the "widen the filter" hints. SQL aggregates only:
    // no word rows load to count them (#177).
    const WordStore::PracticeCounts counts = WordStore::instance()->practiceCounts(m_range, m_languageFilter);
    m_allSaved = counts.allSaved;
    m_total = counts.total;
    m_new = counts.countNew;
    m_learning = counts.countLearning;
    m_mastered = counts.countMastered;
    m_pool = counts.total;

    // Games exist only while their add-on is installed+enabled (#135).
    bool hasMatch = false;
    bool hasRecall = false;
    bool meaningRead = false;
    for (const Plugins::Plugin &plugin : Plugins::instance()->gamePlugins()) {
        if (plugin.gameKind == u"match") {
            hasMatch = true;
            if (!meaningRead) {
                meaningRead = true;
                const QString source =
                    Plugins::instance()->pluginSettings(plugin).value(QStringLiteral("meaningSource")).toString();
                if (source == u"mixed" || source == u"ai" || source == u"dictionary")
                    m_meaningSource = source;
            }
        }
        if (plugin.gameKind == u"recall")
            hasRecall = true;
    }
    m_matchAvailable = int(WordStore::instance()->matchRows(m_languageFilter, m_meaningSource, m_range, {}, 4).size());
    m_matchReady = hasMatch && m_matchAvailable >= 4;
    m_recallReady = hasRecall && counts.withMeaning >= 4 && counts.distinctMeanings >= 3;
}

void LearningGame::refreshLibrary()
{
    // First Word List page only; the list pages the rest in on scroll
    // and Stats reads savedTimes, so a reload never builds a variant
    // map for every saved word (#177).
    m_library = libraryPage(QString(), QStringLiteral("all"), QStringLiteral("saved"), 0, 100);
}

QVariantList LearningGame::libraryPage(const QString &query, const QString &status, const QString &sort, int offset,
                                       int limit) const
{
    QVariantList out;
    const QList<WordStore::Row> rows =
        WordStore::instance()->libraryRows(m_range, m_languageFilter, query, status, sort, offset, limit);
    for (const WordStore::Row &row : rows)
        out.append(toVariant(row));
    return out;
}

int LearningGame::libraryTotal(const QString &query, const QString &status) const
{
    int total = 0;
    WordStore::instance()->libraryRows(m_range, m_languageFilter, query, status, QStringLiteral("saved"), 0, 1, &total);
    return total;
}

QVariantList LearningGame::libraryIds(const QString &query, const QString &status, const QString &sort) const
{
    QVariantList out;
    for (const qint64 id : WordStore::instance()->libraryIds(m_range, m_languageFilter, query, status, sort))
        out << id;
    return out;
}

QVariantMap LearningGame::libraryRow(qint64 id) const
{
    WordStore::Row row;
    if (!WordStore::instance()->rowById(id, &row) || !inLanguage(row) ||
        !WordStore::inRange(row.savedAt, m_range, QDateTime::currentDateTime()))
        return {};
    return toVariant(row);
}

QStringList LearningGame::savedTimes() const
{
    return WordStore::instance()->savedTimes(m_range, m_languageFilter);
}

bool LearningGame::syncLive()
{
    // Only the live round's own words are read back (by id), not the
    // whole library (#177).
    const auto liveRow = [this](qint64 id, WordStore::Row *row) {
        return WordStore::instance()->rowById(id, row) && inLanguage(*row) &&
               WordStore::inRange(row->savedAt, m_range, QDateTime::currentDateTime());
    };
    // A live round whose words were deleted (or fell out of the filters) must not
    // keep playing with words that are no longer there.
    bool live = true;
    WordStore::Row row;
    if (m_roundActive) {
        for (const QVariant &value : m_words)
            live = live && liveRow(value.toMap().value(QStringLiteral("id")).toLongLong(), &row);
    }
    if (m_recallActive) {
        for (const WordStore::Row &deckRow : m_recallDeck)
            live = live && liveRow(deckRow.id, &row);
    }

    for (int i = 0; i < m_words.size(); ++i) {
        QVariantMap map = m_words.at(i).toMap();
        if (!liveRow(map.value(QStringLiteral("id")).toLongLong(), &row))
            continue;
        map.insert(QStringLiteral("status"), row.status);
        map.insert(QStringLiteral("correctCount"), row.correctCount);
        map.insert(QStringLiteral("wrongCount"), row.wrongCount);
        map.insert(QStringLiteral("consecutiveCorrect"), row.consecutiveCorrect);
        m_words[i] = map;
    }
    for (int i = 0; i < m_recallDeck.size(); ++i) {
        if (!liveRow(m_recallDeck.at(i).id, &row))
            continue;
        m_recallDeck[i].correctCount = row.correctCount;
        m_recallDeck[i].wrongCount = row.wrongCount;
        m_recallDeck[i].consecutiveCorrect = row.consecutiveCorrect;
        m_recallDeck[i].status = row.status;
    }
    return live;
}

void LearningGame::clearMatch()
{
    ++m_gameToken;
    m_gameBusy = false;
    m_roundActive = false;
    m_roundComplete = false;
    m_words.clear();
    m_meanings.clear();
    m_placed.clear();
    m_selectedWord = -1;
    m_wrongFlash = false;
    m_wrongWord = -1;
    m_wrongMeaning = -1;
    m_lastPoints = 0;
}

void LearningGame::clearRecall()
{
    ++m_gameToken;
    m_gameBusy = false;
    ++m_recallToken;
    m_recallActive = false;
    m_recallComplete = false;
    m_recallRevealed = false;
    m_recallPick = -1;
    m_recallIndex = 0;
    m_recallDeck.clear();
    m_choices.clear();
    m_recallChoicesByCard.clear();
}

void LearningGame::reload()
{
    m_attemptHistoryDirty = true;
    refreshCounts();
    refreshLibrary();
    const bool live = syncLive();
    if (m_roundActive && !live)
        clearMatch();
    if (m_recallActive && !live)
        clearRecall();
    if (m_roundActive && !m_roundComplete && !m_matchReady)
        clearMatch();
    if (m_recallActive && !m_recallComplete && !m_recallReady)
        clearRecall();
    emit changed();
}

void LearningGame::deal(const QList<qint64> &avoid, const QString &wantedId)
{
    // Per-id (#231): two match-kind games are two tabs, each dealing
    // its own round. No id = preferred/first match game, as before.
    const Plugins::Plugin *chosen = nullptr;
    for (const Plugins::Plugin &plugin : Plugins::instance()->gamePlugins()) {
        if (plugin.gameKind != u"match")
            continue;
        if (wantedId.isEmpty() || plugin.id == wantedId) {
            chosen = Plugins::instance()->gamePlugin(plugin.id);
            break;
        }
    }
    if (!chosen) {
        m_gameError = tr("Install a matching game add-on in Settings → Add-ons → Games.");
        clearMatch();
        emit changed();
        return;
    }
    refreshCounts();
    if (!m_matchReady) {
        m_gameError = tr("Save at least 4 words with meanings to play %1.").arg(chosen->name);
        clearMatch();
        emit changed();
        return;
    }
    requestRound(chosen->id, avoid);
}

void LearningGame::startRound(const QString &pluginId)
{
    if (m_gameBusy)
        return;
    if (m_roundActive && (pluginId.isEmpty() || pluginId == m_matchPluginId))
        return;
    deal(m_lastIds, pluginId);
}

void LearningGame::nextRound(const QString &pluginId)
{
    const QList<qint64> avoid = m_lastIds;
    const QString id = pluginId.isEmpty() ? m_matchPluginId : pluginId;
    clearMatch();
    deal(avoid, id);
}

void LearningGame::selectWord(qint64 id)
{
    if (!m_roundActive || m_roundComplete)
        return;
    if (isLocked(m_words, id))
        return;
    m_selectedWord = id;
    emit changed();
}

QVariantList LearningGame::words() const
{
    QVariantList out;
    for (const QVariant &value : m_words) {
        QVariantMap map = value.toMap();
        const qint64 id = map.value(QStringLiteral("id")).toLongLong();
        bool placed = false;
        for (auto it = m_placed.cbegin(); it != m_placed.cend(); ++it)
            placed = placed || it.value() == id;
        map.insert(QStringLiteral("placed"), placed);
        out.append(map);
    }
    return out;
}

QVariantList LearningGame::meanings() const
{
    QVariantList out;
    for (const QVariant &value : m_meanings) {
        QVariantMap map = value.toMap();
        const qint64 id = map.value(QStringLiteral("id")).toLongLong();
        const auto it = m_placed.constFind(id);
        if (it != m_placed.cend()) {
            map.insert(QStringLiteral("placedWordId"), it.value());
            for (const QVariant &w : m_words) {
                if (w.toMap().value(QStringLiteral("id")).toLongLong() == it.value())
                    map.insert(QStringLiteral("placedWord"), w.toMap().value(QStringLiteral("text")));
            }
        } else {
            map.insert(QStringLiteral("placedWordId"), -1);
            map.insert(QStringLiteral("placedWord"), QString());
        }
        out.append(map);
    }
    return out;
}

void LearningGame::selectMeaning(qint64 id)
{
    if (!m_roundActive || m_roundComplete || m_selectedWord < 0)
        return;
    placeWord(m_selectedWord, id);
}

void LearningGame::dropWord(qint64 wordId, qint64 meaningId)
{
    placeWord(wordId, meaningId);
}

void LearningGame::placeWord(qint64 wordId, qint64 meaningId)
{
    if (!m_roundActive || m_roundComplete)
        return;
    if (isLocked(m_words, wordId) || isLocked(m_meanings, meaningId))
        return;
    bool knownWord = false;
    for (const QVariant &w : m_words)
        knownWord = knownWord || w.toMap().value(QStringLiteral("id")).toLongLong() == wordId;
    bool knownMeaning = false;
    for (const QVariant &m : m_meanings)
        knownMeaning = knownMeaning || m.toMap().value(QStringLiteral("id")).toLongLong() == meaningId;
    if (!knownWord || !knownMeaning)
        return;

    const qint64 previousMeaning = [&] {
        for (auto it = m_placed.cbegin(); it != m_placed.cend(); ++it)
            if (it.value() == wordId)
                return it.key();
        return qint64(-1);
    }();
    if (previousMeaning == meaningId)
        return;
    const qint64 occupant = m_placed.value(meaningId, -1);
    if (previousMeaning >= 0)
        m_placed.remove(previousMeaning);
    // A word already in the target slot moves to the slot this word came from, or back to the tiles.
    if (occupant >= 0 && previousMeaning >= 0)
        m_placed.insert(previousMeaning, occupant);
    m_placed.insert(meaningId, wordId);
    m_selectedWord = -1;
    m_wrongFlash = false;
    m_wrongWords.clear();
    m_wrongMeanings.clear();

    int open = 0;
    for (const QVariant &m : m_meanings)
        if (!m.toMap().value(QStringLiteral("locked")).toBool())
            ++open;
    if (m_placed.size() >= open && open > 0)
        gradePlacements();
    else
        emit changed();
}

void LearningGame::unplaceWord(qint64 wordId)
{
    for (auto it = m_placed.begin(); it != m_placed.end(); ++it) {
        if (it.value() == wordId) {
            m_placed.erase(it);
            m_selectedWord = -1;
            emit changed();
            return;
        }
    }
}

void LearningGame::gradePlacements()
{
    QList<qint64> wrongWords;
    QList<qint64> wrongMeanings;
    const auto placed = m_placed;
    // Four answers, one reload at the end instead of four (#177).
    WordStore::instance()->beginBatch();
    for (auto it = placed.cbegin(); it != placed.cend(); ++it) {
        const qint64 meaningId = it.key();
        const qint64 wordId = it.value();
        ++m_attempts;
        if (wordId == meaningId) {
            ++m_streak;
            ++m_correct;
            m_lastPoints = 10 + (m_streak > 1 ? 5 * (m_streak - 1) : 0);
            m_score += m_lastPoints;
            WordStore::instance()->recordResult(wordId, true);
            lockCard(&m_words, wordId, 0);
            lockCard(&m_meanings, meaningId, m_lastPoints);
            m_placed.remove(meaningId);
        } else {
            m_streak = 0;
            m_lastPoints = 0;
            WordStore::instance()->recordResult(wordId, false);
            wrongWords << wordId;
            wrongMeanings << meaningId;
        }
    }
    int locked = 0;
    for (const QVariant &value : m_words) {
        if (value.toMap().value(QStringLiteral("locked")).toBool())
            ++locked;
    }
    if (locked >= m_words.size() && !m_words.isEmpty())
        m_roundComplete = true;
    if (!wrongWords.isEmpty()) {
        // Wrong words stay in their slots, marked, and can be dragged back or to another slot.
        m_wrongWord = wrongWords.first();
        m_wrongMeaning = wrongMeanings.first();
        m_wrongWords = wrongWords;
        m_wrongMeanings = wrongMeanings;
        m_wrongFlash = true;
    }
    WordStore::instance()->endBatch(); // reloads counts/library once
    emit changed();
}

void LearningGame::evaluate(qint64 wordId, qint64 meaningId)
{
    if (isLocked(m_words, wordId) || isLocked(m_meanings, meaningId))
        return;
    ++m_attempts;
    if (wordId == meaningId) {
        ++m_streak;
        ++m_correct;
        m_lastPoints = 10 + (m_streak > 1 ? 5 * (m_streak - 1) : 0);
        m_score += m_lastPoints;
        WordStore::instance()->recordResult(wordId, true);
        lockCard(&m_words, wordId, 0);
        lockCard(&m_meanings, meaningId, m_lastPoints);
        m_selectedWord = -1;
        m_wrongFlash = false;
        m_wrongWord = -1;
        m_wrongMeaning = -1;
        int locked = 0;
        for (const QVariant &value : m_words) {
            if (value.toMap().value(QStringLiteral("locked")).toBool())
                ++locked;
        }
        if (locked >= m_words.size() && !m_words.isEmpty())
            m_roundComplete = true;
    } else {
        m_streak = 0;
        m_lastPoints = 0;
        WordStore::instance()->recordResult(wordId, false);
        m_selectedWord = -1;
        m_wrongWord = wordId;
        m_wrongMeaning = meaningId;
        m_wrongFlash = true;
        emit changed();
        QTimer::singleShot(350, this, [this] {
            m_wrongFlash = false;
            m_wrongWord = -1;
            m_wrongMeaning = -1;
            emit changed();
        });
        return;
    }
    emit changed();
}

void LearningGame::buildChoices()
{
    m_choices.clear();
    if (m_recallIndex < 0 || m_recallIndex >= m_recallDeck.size())
        return;
    if (m_recallIndex < m_recallChoicesByCard.size() && !m_recallChoicesByCard.at(m_recallIndex).isEmpty()) {
        m_choices = m_recallChoicesByCard.at(m_recallIndex);
        return;
    }
    // No plugin choices for this card: no round. Core does not invent
    // game content behind the add-on's back.
}

QVariantList LearningGame::allWordIds() const
{
    QVariantList out;
    for (const qint64 id : WordStore::instance()->allIds(m_languageFilter))
        out << id;
    return out;
}

int LearningGame::deleteWords(const QVariantList &ids)
{
    QList<qint64> list;
    for (const QVariant &value : ids)
        list << value.toLongLong();
    // WordStore emits wordsChanged, which reloads counts, library and
    // live rounds once (#177).
    return WordStore::instance()->deleteWords(list);
}

void LearningGame::startRecall(const QString &wantedId)
{
    if (m_gameBusy)
        return;
    const Plugins::Plugin *chosen = nullptr;
    for (const Plugins::Plugin &plugin : Plugins::instance()->gamePlugins()) {
        if (plugin.gameKind != u"recall")
            continue;
        if (wantedId.isEmpty() || plugin.id == wantedId) {
            chosen = Plugins::instance()->gamePlugin(plugin.id);
            break;
        }
    }
    if (!chosen) {
        m_gameError = tr("Install a recall game add-on in Settings → Add-ons → Games.");
        clearRecall();
        emit changed();
        return;
    }
    refreshCounts();
    if (!m_recallReady) {
        m_gameError = tr("Save at least 4 words with meanings to play %1.").arg(chosen->name);
        clearRecall();
        emit changed();
        return;
    }
    requestRound(chosen->id, m_recallLastIds);
}

void LearningGame::pickRecall(int index)
{
    if (!m_recallActive || m_recallRevealed || m_recallComplete)
        return;
    if (index < 0 || index >= m_choices.size())
        return;
    m_recallPick = index;
    emit changed();
}

void LearningGame::confirmRecall()
{
    if (m_recallComplete) {
        nextRecallRound();
        return;
    }
    if (!m_recallActive || m_recallRevealed || m_recallPick < 0 || m_recallPick >= m_choices.size())
        return;
    const qint64 cardId = m_recallDeck.at(m_recallIndex).id;
    const qint64 choiceId = m_choices.at(m_recallPick).toMap().value(QStringLiteral("id")).toLongLong();
    const bool correct = choiceId == cardId;
    WordStore::instance()->recordResult(cardId, correct);
    m_recallRevealed = true;
    const bool last = m_recallIndex + 1 >= m_recallDeck.size();
    const int token = m_recallToken;
    emit changed();
    QTimer::singleShot(700, this, [this, token, last] {
        if (token != m_recallToken || !m_recallRevealed)
            return;
        if (last) {
            m_recallComplete = true;
            emit changed();
            return;
        }
        ++m_recallIndex;
        m_recallPick = -1;
        m_recallRevealed = false;
        buildChoices();
        emit changed();
    });
}

void LearningGame::nextRecallRound()
{
    refreshCounts();
    if (!m_recallReady)
        return;
    m_recallComplete = false;
    m_recallActive = false;
    m_recallRevealed = false;
    startRecall(m_recallPluginId);
}

QVariantList LearningGame::wrongMeaningIds() const
{
    QVariantList out;
    if (!m_wrongFlash)
        return out;
    for (qint64 id : m_wrongMeanings) {
        // Only slots that still hold the wrong word are marked.
        if (m_placed.contains(id))
            out << id;
    }
    return out;
}

QVariantList LearningGame::games() const
{
    QVariantList out;
    for (const Plugins::Plugin &plugin : Plugins::instance()->gamePlugins()) {
        out << QVariantMap{
            {QStringLiteral("id"), plugin.id},           {QStringLiteral("name"), plugin.name},
            {QStringLiteral("version"), plugin.version}, {QStringLiteral("kind"), plugin.gameKind},
            {QStringLiteral("tab"), plugin.gameTab},     {QStringLiteral("description"), plugin.gameDescription}};
    }
    return out;
}

void LearningGame::clearGeneric()
{
    ++m_gameToken;
    m_gameBusy = false;
    m_genericActive = false;
    m_genericKind.clear();
    m_genericTitle.clear();
    m_genericQuestion.clear();
    m_genericCue.clear();
    m_genericChoices.clear();
    m_genericStats.clear();
    m_genericPick = -1;
    m_genericRevealed = false;
    m_genericCorrect = false;
    m_genericMessage.clear();
    m_genericAnswerId.clear();
    m_genericAnswers.clear();
    m_genericWordId = -1;
}

void LearningGame::onPluginsChanged()
{
    // Installed-only tabs (#135): removing/disabling a game clears its
    // live round without restarting; installing one makes it ready.
    const QList<Plugins::Plugin> installed = Plugins::instance()->gamePlugins();
    const auto present = [&installed](const QString &id) {
        for (const Plugins::Plugin &plugin : installed)
            if (plugin.id == id)
                return true;
        return id.isEmpty();
    };
    if (!present(m_matchPluginId))
        clearMatch();
    if (!present(m_recallPluginId))
        clearRecall();
    if (m_genericActive && !present(m_activeGameId))
        clearGeneric();
    refreshCounts();
    emit changed();
}

void LearningGame::startGame(const QString &id)
{
    const Plugins::Plugin *plugin = Plugins::instance()->gamePlugin(id);
    if (!plugin) {
        m_gameError = tr("That game add-on is not installed or is switched off.");
        emit changed();
        return;
    }
    if (plugin->gameKind == u"match") {
        if (m_roundActive && m_matchPluginId == id)
            nextRound(id);
        else
            startRound(id);
        return;
    }
    if (plugin->gameKind == u"recall") {
        startRecall(id);
        return;
    }
    requestRound(id, {});
}

void LearningGame::requestRound(const QString &pluginId, const QList<qint64> &avoid)
{
    const Plugins::Plugin *found = Plugins::instance()->gamePlugin(pluginId);
    if (!found || m_gameBusy)
        return;
    const Plugins::Plugin plugin = *found;
    // The add-on only ever receives the first 200 words, so only those
    // load (#177); returned ids are validated against the same set.
    const QList<WordStore::Row> rows = WordStore::instance()->rowsInRange(m_range, m_languageFilter, 200);
    QHash<qint64, WordStore::Row> byId;
    QJsonArray words;
    for (const WordStore::Row &row : rows) {
        byId.insert(row.id, row);
        if (words.size() >= 200)
            continue;
        QJsonArray cues;
        for (const QString &cue : row.cues)
            cues << cue.left(500);
        words << QJsonObject{{QStringLiteral("id"), row.id},
                             {QStringLiteral("word"), row.word.left(200)},
                             {QStringLiteral("cues"), cues},
                             {QStringLiteral("dictDefinition"), row.dictDefinition.left(4000)},
                             {QStringLiteral("aiContextDefinition"), row.aiContextDefinition.left(4000)},
                             {QStringLiteral("translation"), row.translation.left(500)},
                             {QStringLiteral("ipa"), row.ipa.left(200)},
                             {QStringLiteral("language"), row.language},
                             {QStringLiteral("status"), row.status},
                             {QStringLiteral("correctCount"), row.correctCount},
                             {QStringLiteral("wrongCount"), row.wrongCount},
                             {QStringLiteral("consecutiveCorrect"), row.consecutiveCorrect},
                             {QStringLiteral("savedAt"), row.savedAt}};
    }
    QJsonArray avoidIds;
    for (qint64 id : avoid)
        avoidIds << id;
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("round")},
                              {QStringLiteral("game"), plugin.gameKind},
                              {QStringLiteral("meaningSource"), m_meaningSource},
                              {QStringLiteral("filter"), QJsonObject{{QStringLiteral("range"), m_range},
                                                                     {QStringLiteral("language"), m_languageFilter}}},
                              {QStringLiteral("avoidIds"), avoidIds},
                              {QStringLiteral("words"), words}};
    m_gameBusy = true;
    m_gameError.clear();
    m_activeGameId = pluginId;
    const int token = ++m_gameToken;
    emit changed();
    Plugins::instance()->runGame(
        plugin, request, [this, token, plugin, byId](const QJsonObject &answer, const QString &error) {
            if (token != m_gameToken)
                return;
            m_gameBusy = false;
            const auto fail = [this](const QString &message) {
                m_gameError = message;
                emit changed();
            };
            if (!error.isEmpty()) {
                fail(error);
                return;
            }
            if (!answer.value(QStringLiteral("ok")).toBool()) {
                fail(cappedText(answer.value(QStringLiteral("message")), 300).isEmpty()
                         ? tr("That game could not make a round from these words.")
                         : cappedText(answer.value(QStringLiteral("message")), 300));
                return;
            }
            const QString kind = cappedText(answer.value(QStringLiteral("kind")), 40);
            if (plugin.gameKind == u"match") {
                if (kind != u"match")
                    return fail(tr("That game sent a round LangPlayer cannot show."));
                const QJsonArray pairs = answer.value(QStringLiteral("pairs")).toArray();
                if (pairs.size() != 4)
                    return fail(tr("That game could not make a round from these words."));
                QVariantList newWords;
                QVariantList newMeanings;
                QList<qint64> ids;
                QSet<QString> meanings;
                for (const QJsonValue &value : pairs) {
                    const QJsonObject pair = value.toObject();
                    const qint64 id = pair.value(QStringLiteral("id")).toVariant().toLongLong();
                    const QString meaning = cappedText(pair.value(QStringLiteral("meaning")), 4000);
                    if (!byId.contains(id) || ids.contains(id) || meaning.isEmpty() || meanings.contains(meaning))
                        return fail(tr("That game sent a round LangPlayer cannot show."));
                    ids << id;
                    meanings.insert(meaning);
                    const WordStore::Row &row = byId.value(id);
                    newWords.append(wordCard(row));
                    MeaningText text;
                    text.text = meaning;
                    text.source = cappedText(pair.value(QStringLiteral("source")), 40);
                    if (text.source != u"ai" && text.source != u"dictionary")
                        text.source = QStringLiteral("dictionary");
                    newMeanings.append(meaningCard(row, text));
                }
                m_words = newWords;
                m_meanings = newMeanings;
                shuffleList(&m_meanings);
                m_placed.clear();
                m_lastIds = ids;
                m_matchPluginId = plugin.id;
                ++m_roundNumber;
                m_selectedWord = -1;
                m_wrongFlash = false;
                m_wrongWord = -1;
                m_wrongMeaning = -1;
                m_lastPoints = 0;
                m_roundActive = true;
                m_roundComplete = false;
                refreshCounts();
                emit changed();
                return;
            }
            if (plugin.gameKind == u"recall") {
                if (kind != u"recall")
                    return fail(tr("That game sent a round LangPlayer cannot show."));
                const QJsonArray cards = answer.value(QStringLiteral("cards")).toArray();
                if (cards.isEmpty() || cards.size() > 20)
                    return fail(tr("That game could not make a round from these words."));
                QList<WordStore::Row> deck;
                QList<QVariantList> choicesByCard;
                QList<qint64> ids;
                for (const QJsonValue &value : cards) {
                    const QJsonObject card = value.toObject();
                    const qint64 id = card.value(QStringLiteral("id")).toVariant().toLongLong();
                    const QJsonArray choices = card.value(QStringLiteral("choices")).toArray();
                    if (!byId.contains(id) || ids.contains(id) || choices.size() < 2 || choices.size() > 6)
                        return fail(tr("That game sent a round LangPlayer cannot show."));
                    QVariantList clean;
                    int correct = 0;
                    QSet<QString> texts;
                    for (const QJsonValue &choiceValue : choices) {
                        const QJsonObject choice = choiceValue.toObject();
                        const qint64 choiceId = choice.value(QStringLiteral("id")).toVariant().toLongLong();
                        const QString text = cappedText(choice.value(QStringLiteral("text")), 4000);
                        const bool isCorrect = choice.value(QStringLiteral("correct")).toBool();
                        if (text.isEmpty() || texts.contains(text) || (isCorrect && choiceId != id))
                            return fail(tr("That game sent a round LangPlayer cannot show."));
                        texts.insert(text);
                        correct += isCorrect ? 1 : 0;
                        clean.append(QVariantMap{{QStringLiteral("id"), choiceId},
                                                 {QStringLiteral("text"), text},
                                                 {QStringLiteral("correct"), isCorrect}});
                    }
                    if (correct != 1)
                        return fail(tr("That game sent a round LangPlayer cannot show."));
                    ids << id;
                    deck.append(byId.value(id));
                    choicesByCard.append(clean);
                }
                ++m_recallToken;
                m_recallDeck = deck;
                m_recallChoicesByCard = choicesByCard;
                m_recallLastIds = ids;
                m_recallPluginId = plugin.id;
                m_recallIndex = 0;
                m_recallPick = -1;
                m_recallRevealed = false;
                m_recallComplete = false;
                m_recallActive = true;
                buildChoices();
                emit changed();
                return;
            }
            // Generic choices / input / statistics, rendered by core.
            if (kind != u"choices" && kind != u"input" && kind != u"statistics")
                return fail(tr("That game sent a round LangPlayer cannot show."));
            clearGeneric();
            m_genericKind = kind;
            m_genericTitle = cappedText(answer.value(QStringLiteral("title")), 120);
            if (m_genericTitle.isEmpty())
                m_genericTitle = plugin.gameTab;
            m_genericQuestion = cappedText(answer.value(QStringLiteral("question")), 1000);
            m_genericCue = cappedText(answer.value(QStringLiteral("cue")), 1000);
            m_genericMessage = cappedText(answer.value(QStringLiteral("explanation")), 1000);
            const qint64 wordId = answer.value(QStringLiteral("wordId")).toVariant().toLongLong();
            m_genericWordId = byId.contains(wordId) ? wordId : -1;
            if (kind == u"choices") {
                const QJsonArray choices = answer.value(QStringLiteral("choices")).toArray();
                if (m_genericQuestion.isEmpty() || choices.size() < 2 || choices.size() > 8)
                    return fail(tr("That game sent a round LangPlayer cannot show."));
                QSet<QString> seen;
                for (const QJsonValue &value : choices) {
                    const QJsonObject choice = value.toObject();
                    const QString id = cappedText(choice.value(QStringLiteral("id")), 80);
                    const QString text = cappedText(choice.value(QStringLiteral("text")), 1000);
                    if (id.isEmpty() || text.isEmpty() || seen.contains(id))
                        return fail(tr("That game sent a round LangPlayer cannot show."));
                    seen.insert(id);
                    m_genericChoices.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("text"), text}});
                }
                m_genericAnswerId = cappedText(answer.value(QStringLiteral("answerId")), 80);
                if (!seen.contains(m_genericAnswerId)) {
                    clearGeneric();
                    return fail(tr("That game sent a round LangPlayer cannot show."));
                }
            } else if (kind == u"input") {
                if (m_genericQuestion.isEmpty())
                    return fail(tr("That game sent a round LangPlayer cannot show."));
                for (const QJsonValue &value : answer.value(QStringLiteral("answers")).toArray()) {
                    const QString text = cappedText(value, 200);
                    if (!text.isEmpty() && m_genericAnswers.size() < 10)
                        m_genericAnswers << text;
                }
                if (m_genericAnswers.isEmpty())
                    return fail(tr("That game sent a round LangPlayer cannot show."));
            } else {
                const QJsonArray rows = answer.value(QStringLiteral("rows")).toArray();
                if (rows.isEmpty() || rows.size() > 50)
                    return fail(tr("That game sent a round LangPlayer cannot show."));
                for (const QJsonValue &value : rows) {
                    const QJsonObject row = value.toObject();
                    const QString label = cappedText(row.value(QStringLiteral("label")), 120);
                    if (label.isEmpty())
                        continue;
                    m_genericStats.append(
                        QVariantMap{{QStringLiteral("label"), label},
                                    {QStringLiteral("value"), cappedText(row.value(QStringLiteral("value")), 120)},
                                    {QStringLiteral("detail"), cappedText(row.value(QStringLiteral("detail")), 300)}});
                }
                if (m_genericStats.isEmpty())
                    return fail(tr("That game sent a round LangPlayer cannot show."));
            }
            m_genericActive = true;
            emit changed();
        });
}

void LearningGame::pickGeneric(int index)
{
    if (!m_genericActive || m_genericRevealed || index < 0 || index >= m_genericChoices.size())
        return;
    m_genericPick = index;
    emit changed();
}

void LearningGame::confirmGeneric()
{
    if (!m_genericActive || m_genericKind != u"choices" || m_genericRevealed || m_genericPick < 0 ||
        m_genericPick >= m_genericChoices.size())
        return;
    const QString picked = m_genericChoices.at(m_genericPick).toMap().value(QStringLiteral("id")).toString();
    m_genericCorrect = picked == m_genericAnswerId;
    m_genericRevealed = true;
    ++m_attempts;
    if (m_genericCorrect) {
        ++m_streak;
        ++m_correct;
        m_lastPoints = 10 + (m_streak > 1 ? 5 * (m_streak - 1) : 0);
        m_score += m_lastPoints;
    } else {
        m_streak = 0;
        m_lastPoints = 0;
    }
    if (m_genericWordId >= 0)
        WordStore::instance()->recordResult(m_genericWordId, m_genericCorrect);
    emit changed();
}

void LearningGame::answerGeneric(const QString &text)
{
    if (!m_genericActive || m_genericKind != u"input" || m_genericRevealed)
        return;
    const QString given = WordStore::normalize(text);
    m_genericCorrect = false;
    for (const QString &answer : m_genericAnswers)
        m_genericCorrect = m_genericCorrect || given == WordStore::normalize(answer);
    m_genericRevealed = true;
    ++m_attempts;
    if (m_genericCorrect) {
        ++m_streak;
        ++m_correct;
        m_lastPoints = 10 + (m_streak > 1 ? 5 * (m_streak - 1) : 0);
        m_score += m_lastPoints;
    } else {
        m_streak = 0;
        m_lastPoints = 0;
        if (m_genericMessage.isEmpty() && !m_genericAnswers.isEmpty())
            m_genericMessage = tr("Answer: %1").arg(m_genericAnswers.first());
    }
    if (m_genericWordId >= 0)
        WordStore::instance()->recordResult(m_genericWordId, m_genericCorrect);
    emit changed();
}

QVariantList LearningGame::attemptHistory() const
{
    // QML re-reads this on every changed(); cache until the next reload
    // (an answer reloads, so the chart still follows answers) (#177).
    if (m_attemptHistoryDirty) {
        m_attemptHistory = WordStore::instance()->attemptHistory();
        m_attemptHistoryDirty = false;
    }
    return m_attemptHistory;
}
