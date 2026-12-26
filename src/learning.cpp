#include "learning.h"

#include "appsettings.h"
#include "languages.h"
#include "wordstore.h"

#include <QDateTime>
#include <QHash>
#include <QLocale>
#include <QRandomGenerator>
#include <QSet>
#include <QTimer>

namespace {
struct MeaningText {
    QString text;
    QString source; // "ai" or "dictionary"
};

MeaningText meaningText(const WordStore::Row &row, const QString &mode)
{
    const QString ai = row.aiContextDefinition.trimmed();
    const QString dict = row.dictDefinition.trimmed();
    MeaningText out;
    if (mode == u"ai") {
        if (!ai.isEmpty()) {
            out.text = ai;
            out.source = QStringLiteral("ai");
        }
        return out;
    }
    if (mode == u"dictionary") {
        if (!dict.isEmpty()) {
            out.text = dict;
            out.source = QStringLiteral("dictionary");
        }
        return out;
    }
    if (!ai.isEmpty()) {
        out.text = ai;
        out.source = QStringLiteral("ai");
        return out;
    }
    if (!dict.isEmpty()) {
        out.text = dict;
        out.source = QStringLiteral("dictionary");
    }
    return out;
}

void shuffleList(QVariantList *list)
{
    for (int i = list->size() - 1; i > 0; --i) {
        const int j = int(QRandomGenerator::global()->bounded(i + 1));
        list->swapItemsAt(i, j);
    }
}

void shuffleRows(QList<WordStore::Row> *list)
{
    for (int i = list->size() - 1; i > 0; --i) {
        const int j = int(QRandomGenerator::global()->bounded(i + 1));
        list->swapItemsAt(i, j);
    }
}

QList<WordStore::Row> pickRows(const QList<WordStore::Row> &pool, const QList<qint64> &avoid, int count)
{
    QList<WordStore::Row> fresh;
    QList<WordStore::Row> repeated;
    for (const WordStore::Row &row : pool) {
        if (avoid.contains(row.id))
            repeated.append(row);
        else
            fresh.append(row);
    }
    shuffleRows(&fresh);
    shuffleRows(&repeated);
    QList<WordStore::Row> picked;
    for (const WordStore::Row &row : fresh) {
        if (picked.size() == count)
            break;
        picked.append(row);
    }
    for (const WordStore::Row &row : repeated) {
        if (picked.size() == count)
            break;
        picked.append(row);
    }
    return picked;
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
} // namespace

LearningGame::LearningGame(QObject *parent)
    : QObject(parent)
{
    connect(WordStore::instance(), &WordStore::wordsChanged, this, &LearningGame::reload);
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

QList<WordStore::Row> LearningGame::languageRows(const QString &rangeKey) const
{
    QList<WordStore::Row> out;
    const QList<WordStore::Row> rows = WordStore::instance()->rowsInRange(rangeKey);
    for (const WordStore::Row &row : rows) {
        if (inLanguage(row))
            out.append(row);
    }
    return out;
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

QList<WordStore::Row> LearningGame::eligibleRows(const QString &mode) const
{
    QList<WordStore::Row> out;
    const QList<WordStore::Row> rows = languageRows(m_range);
    for (const WordStore::Row &row : rows) {
        if (!meaningText(row, mode).text.isEmpty())
            out.append(row);
    }
    return out;
}

void LearningGame::refreshCounts()
{
    // Counts follow the language and saved-time filters, so every Practice tab
    // counts exactly what it shows. allSavedCount stays all-time for the
    // delete dialog and the "widen the filter" hints.
    m_allSaved = int(languageRows(QStringLiteral("all")).size());
    m_total = m_new = m_learning = m_mastered = 0;
    const QList<WordStore::Row> ranged = languageRows(m_range);
    for (const WordStore::Row &row : ranged) {
        ++m_total;
        if (row.status == u"learning")
            ++m_learning;
        else if (row.status == u"mastered")
            ++m_mastered;
        else
            ++m_new;
    }

    m_pool = int(ranged.size());
    int mixed = 0;
    QSet<QString> mixedTexts;
    for (const WordStore::Row &row : ranged) {
        const MeaningText any = meaningText(row, QStringLiteral("mixed"));
        if (!any.text.isEmpty()) {
            ++mixed;
            mixedTexts.insert(any.text);
        }
    }
    // The match round is 4 words, picked by SQL strictly inside the selected range.
    m_matchAvailable = int(WordStore::instance()->matchRows(m_languageFilter, m_meaningSource, m_range, {}, 4).size());
    m_matchReady = m_matchAvailable >= 4;
    m_recallReady = mixed >= 4 && mixedTexts.size() >= 3;
}

void LearningGame::refreshLibrary()
{
    m_library.clear();
    const QList<WordStore::Row> rows = languageRows(m_range);
    for (const WordStore::Row &row : rows)
        m_library.append(toVariant(row));
}

bool LearningGame::syncLive()
{
    QHash<qint64, WordStore::Row> byId;
    const QList<WordStore::Row> ranged = languageRows(m_range);
    for (const WordStore::Row &row : ranged)
        byId.insert(row.id, row);
    // A live round whose words were deleted (or fell out of the filters) must not
    // keep playing with words that are no longer there.
    bool live = true;
    if (m_roundActive) {
        for (const QVariant &value : m_words)
            live = live && byId.contains(value.toMap().value(QStringLiteral("id")).toLongLong());
    }
    if (m_recallActive) {
        for (const WordStore::Row &row : m_recallDeck)
            live = live && byId.contains(row.id);
    }

    for (int i = 0; i < m_words.size(); ++i) {
        QVariantMap map = m_words.at(i).toMap();
        const qint64 id = map.value(QStringLiteral("id")).toLongLong();
        if (!byId.contains(id))
            continue;
        const WordStore::Row &row = byId.value(id);
        map.insert(QStringLiteral("status"), row.status);
        map.insert(QStringLiteral("correctCount"), row.correctCount);
        map.insert(QStringLiteral("wrongCount"), row.wrongCount);
        map.insert(QStringLiteral("consecutiveCorrect"), row.consecutiveCorrect);
        m_words[i] = map;
    }
    for (int i = 0; i < m_recallDeck.size(); ++i) {
        if (!byId.contains(m_recallDeck.at(i).id))
            continue;
        const WordStore::Row &fresh = byId.value(m_recallDeck.at(i).id);
        m_recallDeck[i].correctCount = fresh.correctCount;
        m_recallDeck[i].wrongCount = fresh.wrongCount;
        m_recallDeck[i].consecutiveCorrect = fresh.consecutiveCorrect;
        m_recallDeck[i].status = fresh.status;
    }
    return live;
}

void LearningGame::clearMatch()
{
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
    ++m_recallToken;
    m_recallActive = false;
    m_recallComplete = false;
    m_recallRevealed = false;
    m_recallPick = -1;
    m_recallIndex = 0;
    m_recallDeck.clear();
    m_choices.clear();
}

void LearningGame::reload()
{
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

void LearningGame::deal(const QList<qint64> &avoid)
{
    // One SQL query deals the 4-word round strictly inside the selected saved range
    // (avoiding last round's words when possible).
    const QList<WordStore::Row> picked =
        WordStore::instance()->matchRows(m_languageFilter, m_meaningSource, m_range, avoid, 4);
    if (picked.size() < 4) {
        clearMatch();
        refreshCounts();
        emit changed();
        return;
    }
    m_words.clear();
    m_meanings.clear();
    m_placed.clear();
    m_lastIds.clear();
    for (const WordStore::Row &row : picked) {
        const MeaningText meaning = meaningText(row, m_meaningSource);
        m_words.append(wordCard(row));
        m_meanings.append(meaningCard(row, meaning));
        m_lastIds.append(row.id);
    }
    shuffleList(&m_meanings);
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
}

void LearningGame::startRound()
{
    if (m_roundActive)
        return;
    deal(m_lastIds);
}

void LearningGame::nextRound()
{
    const QList<qint64> avoid = m_lastIds;
    clearMatch();
    deal(avoid);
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
    const WordStore::Row &card = m_recallDeck.at(m_recallIndex);
    const MeaningText correct = meaningText(card, QStringLiteral("mixed"));
    QList<WordStore::Row> pool = eligibleRows(QStringLiteral("mixed"));
    shuffleRows(&pool);
    QList<WordStore::Row> distractors;
    QSet<QString> seen;
    for (const WordStore::Row &row : pool) {
        if (row.id == card.id)
            continue;
        const QString text = meaningText(row, QStringLiteral("mixed")).text;
        if (text.isEmpty() || text == correct.text || seen.contains(text))
            continue;
        seen.insert(text);
        distractors.append(row);
        if (distractors.size() == 2)
            break;
    }
    m_choices.append(QVariantMap{
        {QStringLiteral("id"), card.id}, {QStringLiteral("text"), correct.text}, {QStringLiteral("correct"), true}});
    for (const WordStore::Row &row : distractors) {
        m_choices.append(QVariantMap{{QStringLiteral("id"), row.id},
                                     {QStringLiteral("text"), meaningText(row, QStringLiteral("mixed")).text},
                                     {QStringLiteral("correct"), false}});
    }
    shuffleList(&m_choices);
}

QVariantList LearningGame::allWordIds() const
{
    QVariantList out;
    for (const WordStore::Row &row : languageRows(QStringLiteral("all")))
        out << row.id;
    return out;
}

int LearningGame::deleteWords(const QVariantList &ids)
{
    QList<qint64> list;
    for (const QVariant &value : ids)
        list << value.toLongLong();
    // WordStore emits wordsChanged, which reloads counts, library and live rounds.
    const int deleted = WordStore::instance()->deleteWords(list);
    if (deleted > 0)
        reload();
    return deleted;
}

void LearningGame::startRecall()
{
    ++m_recallToken;
    const QList<WordStore::Row> pool = eligibleRows(QStringLiteral("mixed"));
    const QList<WordStore::Row> picked = pickRows(pool, m_recallLastIds, 4);
    if (picked.size() < 4) {
        m_recallReady = false;
        m_recallActive = false;
        emit changed();
        return;
    }
    m_recallDeck = picked;
    m_recallLastIds.clear();
    for (const WordStore::Row &row : picked)
        m_recallLastIds.append(row.id);
    m_recallIndex = 0;
    m_recallPick = -1;
    m_recallRevealed = false;
    m_recallComplete = false;
    m_recallActive = true;
    buildChoices();
    if (m_choices.size() < 3) {
        m_recallActive = false;
        m_recallReady = false;
        m_recallDeck.clear();
        m_choices.clear();
        emit changed();
        return;
    }
    emit changed();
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
    if (!m_recallReady && !recallReady())
        return;
    m_recallComplete = false;
    m_recallActive = false;
    m_recallRevealed = false;
    startRecall();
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

QVariantList LearningGame::attemptHistory() const
{
    return WordStore::instance()->attemptHistory();
}
