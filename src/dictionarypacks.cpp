#include "dictionarypacks.h"

#include "apppaths.h"
#include "archive.h"
#include "envgate.h"
#include "network.h"
#include "plugins.h"
#include "proservice.h"
#include "streamdownload.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSettings>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>

#include <algorithm>
namespace {
DictionaryPacks *g = nullptr;
constexpr qint64 kMax = 256 * 1024 * 1024;

// Partial downloads live beside the installed packs (real disk, not a
// possibly RAM-backed temp folder) and are removed on every outcome.
QString partialDownloadPath()
{
    return QDir(DictionaryPacks::packsDir())
        .filePath(QStringLiteral(".download-") + QUuid::createUuid().toString(QUuid::WithoutBraces) +
                  QStringLiteral(".part"));
}
} // namespace
DictionaryPacks::DictionaryPacks(QObject *p)
    : QObject(p)
{
    connect(ProService::instance(), &ProService::changed, this, [this] { emit changed(); });
    refresh();
}
DictionaryPacks *DictionaryPacks::instance()
{
    if (!g)
        g = new DictionaryPacks(QCoreApplication::instance());
    return g;
}
DictionaryPacks *DictionaryPacks::create(QQmlEngine *, QJSEngine *)
{
    DictionaryPacks *packs = instance();
    QQmlEngine::setObjectOwnership(packs, QQmlEngine::CppOwnership);
    return packs;
}
QString DictionaryPacks::packsDir()
{
    auto o = EnvGate::devEnv("LANGPLAYER_DICTIONARY_PACK_DIR");
    return o.isEmpty() ? AppPaths::dataDir() + "/dictionary-packs" : o;
}
bool DictionaryPacks::versionNewer(const QString &a, const QString &b)
{
    auto x = a.split('.'), y = b.split('.');
    for (int i = 0; i < qMax(x.size(), y.size()); ++i) {
        int u = i < x.size() ? x[i].toInt() : 0, v = i < y.size() ? y[i].toInt() : 0;
        if (u != v)
            return u > v;
    }
    return false;
}
void DictionaryPacks::setStatus(const QString &text, LiveStatus::Kind kind)
{
    m_busy = kind == LiveStatus::Kind::Working;
    m_live.set(text, kind);
    emit statusChanged();
}
void DictionaryPacks::refresh()
{
    const QStringList disabled = QSettings().value(QStringLiteral("dictionaryPacks/disabled")).toStringList();
    m_packs.clear();
    QDir root(packsDir());
    for (auto &d : root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile f(d.filePath() + "/pack.json");
        if (!f.open(QIODevice::ReadOnly))
            continue;
        auto j = QJsonDocument::fromJson(f.readAll()).object();
        Pack p;
        p.id = j["id"].toString();
        p.name = j["name"].toString();
        p.language = j["language"].toString().toLower();
        p.definitionLanguage = j["definitionLanguage"].toString().toLower();
        p.version = j["version"].toString();
        p.author = j["author"].toString();
        p.source = j["source"].toString();
        p.license = j["license"].toString();
        p.attribution = j["attribution"].toString();
        p.updateUrl = j["updateUrl"].toString();
        p.entryCount = j["entryCount"].toInt();
        p.dir = d.filePath();
        p.enabled = !disabled.contains(p.id);
        if (j["apiVersion"].toInt() == 1 && !p.id.isEmpty() && !p.name.isEmpty() && !p.language.isEmpty() &&
            QFile::exists(p.dir + "/dictionary.db"))
            m_packs << p;
    }
    closeStaleConnections();
    emit changed();
}
QVariantList DictionaryPacks::packs() const
{
    QVariantList o;
    for (auto &p : m_packs)
        o << QVariantMap{{"id", p.id},
                         {"name", p.name},
                         {"language", p.language},
                         {"definitionLanguage", p.definitionLanguage},
                         {"version", p.version},
                         {"author", p.author},
                         {"source", p.source},
                         {"license", p.license},
                         {"attribution", p.attribution},
                         {"entryCount", p.entryCount},
                         {"enabled", p.enabled},
                         {"canUpdate", true}};
    return o;
}
DictionaryPacks::Result DictionaryPacks::lookup(const QString &word, const QString &lang,
                                                const QString &nativeLang) const
{
    // Dictionary packs are add-ons: paused without Pro. Saved words
    // keep the meanings already stored with them.
    if (!ProService::instance()->isActive())
        return {};
    QString base = lang.section('-', 0, 0).section('_', 0, 0).toLower();
    QString nativeBase = nativeLang.section('-', 0, 0).section('_', 0, 0).toLower();
    // Bilingual packs first when their definition language is the user's
    // own language (English word, Bangla meanings), then same-language
    // packs, then any other installed pack for the study language.
    QList<Pack> ordered = m_packs;
    std::stable_sort(ordered.begin(), ordered.end(), [&](const Pack &a, const Pack &b) {
        auto rank = [&](const Pack &p) {
            QString def = p.definitionLanguage.section('-', 0, 0);
            if (!nativeBase.isEmpty() && def == nativeBase)
                return 0;
            if (def.isEmpty() || def == base)
                return 1;
            return 2;
        };
        return rank(a) < rank(b);
    });
    QString w = word.trimmed().toLower();
    static QRegularExpression punct(QStringLiteral("^[\\p{P}\\p{S}]+|[\\p{P}\\p{S}]+$"));
    w.remove(punct);
    for (auto &p : ordered) {
        if (!p.enabled || p.language.section('-', 0, 0) != base)
            continue;
        Result r;
        {
            auto db = connectionFor(p);
            if (db.isOpen()) {
                QSqlQuery q(db);
                q.prepare("SELECT phonetic,entries_json FROM entries WHERE word=?");
                q.addBindValue(w);
                if (q.exec() && q.next()) {
                    r.phonetic = q.value(0).toString();
                    r.packName = p.name;
                    r.attribution = p.attribution;
                    for (auto v : QJsonDocument::fromJson(q.value(1).toString().toUtf8()).array()) {
                        auto o = v.toObject();
                        Entry e;
                        e.partOfSpeech = o["pos"].toString();
                        for (auto d : o["defs"].toArray())
                            e.definitions << d.toString();
                        for (auto d : o["examples"].toArray())
                            e.examples << d.toString();
                        while (e.examples.size() < e.definitions.size())
                            e.examples << "";
                        if (!e.definitions.isEmpty())
                            r.entries << e;
                    }
                }
            }
        }
        if (r.found())
            return r;
    }
    return {};
}
QString DictionaryPacks::meaning(const QString &word, const QString &lang, const QString &nativeLang) const
{
    const auto r = lookup(word, lang, nativeLang);
    if (!r.found() || r.entries.first().definitions.isEmpty())
        return {};
    QString out = r.entries.first().definitions.first();
    if (out.size() > 160)
        out = out.left(157) + QStringLiteral("…");
    return out;
}
QSqlDatabase DictionaryPacks::connectionFor(const Pack &pack) const
{
    const QString path = pack.dir + "/dictionary.db";
    auto it = m_connections.find(pack.id);
    if (it != m_connections.end() && it->databaseName() == path && it->isOpen())
        return *it;
    closeConnection(pack.id);
    // Unique name per instance: tests (and a future second profile) can
    // hold packs with the same id without sharing a connection.
    const QString conn = QStringLiteral("dictpack-%1-%2").arg(pack.id, QString::number(quintptr(this), 16));
    auto db = QSqlDatabase::addDatabase("QSQLITE", conn);
    db.setDatabaseName(path);
    db.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=5000");
    if (!db.open()) {
        QSqlDatabase::removeDatabase(conn);
        return {};
    }
    m_connections.insert(pack.id, db);
    return db;
}
void DictionaryPacks::closeConnection(const QString &id) const
{
    auto it = m_connections.find(id);
    if (it == m_connections.end())
        return;
    const QString conn = it->connectionName();
    it->close();
    m_connections.erase(it);
    QSqlDatabase::removeDatabase(conn);
}
void DictionaryPacks::closeStaleConnections() const
{
    const auto ids = m_connections.keys();
    for (const QString &id : ids) {
        bool current = false;
        for (const Pack &pack : m_packs)
            current = current || (pack.id == id && pack.enabled &&
                                  m_connections.value(id).databaseName() == pack.dir + "/dictionary.db");
        if (!current)
            closeConnection(id);
    }
}
bool DictionaryPacks::installPackageFile(const QString &path, const QString &downloadedSha256,
                                         const QString &expectedSha256, QString *error, const QString &updateUrl,
                                         bool requireChecksum)
{
    if (QFileInfo(path).size() > kMax) {
        *error = tr("The dictionary download is too large.");
        return false;
    }
    QString actualSha256 = downloadedSha256;
    if (actualSha256.isEmpty() && !expectedSha256.trimmed().isEmpty())
        actualSha256 = Archive::sha256OfFile(path);
    if (!Archive::checksumMatches(actualSha256, expectedSha256, requireChecksum)) {
        *error = expectedSha256.trimmed().isEmpty()
                     ? tr("That dictionary download could not be checked, so it was not installed.")
                     : tr("The dictionary download was damaged. Please try again.");
        return false;
    }
    QList<Archive::ZipEntry> entries;
    if (!Archive::listZipEntries(path, &entries, error))
        return false;
    const auto findEntry = [&entries](const QString &name) -> const Archive::ZipEntry * {
        for (const Archive::ZipEntry &entry : entries)
            if (entry.name == name)
                return &entry;
        return nullptr;
    };
    QString prefix;
    if (!findEntry(QStringLiteral("pack.json")))
        for (const Archive::ZipEntry &entry : entries)
            if (entry.name.endsWith(QStringLiteral("/pack.json"))) {
                prefix = entry.name.left(entry.name.size() - 9);
                break;
            }
    const Archive::ZipEntry *manifestEntry = findEntry(prefix + QStringLiteral("pack.json"));
    const QJsonObject j = manifestEntry
                              ? QJsonDocument::fromJson(Archive::readZipEntry(path, *manifestEntry, error)).object()
                              : QJsonObject{};
    QString id = j["id"].toString(), name = j["name"].toString();
    static QRegularExpression idRe("^[a-z0-9][a-z0-9._-]*$");
    if (j["apiVersion"].toInt() != 1 || !idRe.match(id).hasMatch() || name.isEmpty() ||
        j["language"].toString().isEmpty() || j["license"].toString().isEmpty() ||
        j["attribution"].toString().isEmpty()) {
        *error =
            tr("This dictionary is not for this version of LangPlayer, or is missing its licence or credit.");
        return false;
    }
    // Data only: reject code/executables and unknown payloads.
    for (const Archive::ZipEntry &entry : entries) {
        if (!entry.name.startsWith(prefix))
            continue;
        QString rel = entry.name.mid(prefix.size());
        if (!(rel == "pack.json" || rel == "dictionary.db" || rel == "ATTRIBUTION.md" || rel == "README.md" ||
              rel.startsWith("LICENSE"))) {
            *error = tr("Dictionaries may contain data only, so this download was not installed.");
            return false;
        }
    }
    if (!findEntry(prefix + QStringLiteral("dictionary.db")) || !findEntry(prefix + QStringLiteral("ATTRIBUTION.md"))) {
        *error = tr("The dictionary download is missing its data or credit file.");
        return false;
    }
    QString dest = QDir(packsDir()).filePath(id);
    closeConnection(id);
    if (!Archive::stageAndSwapZip(path, entries, prefix, dest, {}, error))
        return false;
    if (!updateUrl.isEmpty()) {
        QJsonObject stored = j;
        stored["updateUrl"] = updateUrl;
        QFile pf(QDir(dest).filePath("pack.json"));
        if (pf.open(QIODevice::WriteOnly))
            pf.write(QJsonDocument(stored).toJson());
    }
    {
        // A just-installed pack starts switched on (the download path
        // already checked Pro; the test fixture installs directly).
        QSettings settings;
        QStringList disabled = settings.value(QStringLiteral("dictionaryPacks/disabled")).toStringList();
        disabled.removeAll(id);
        settings.setValue(QStringLiteral("dictionaryPacks/disabled"), disabled);
    }
    refresh();
    setStatus(tr("Installed %1 %2.").arg(name, j["version"].toString()));
    return true;
}
bool DictionaryPacks::installFromFileForTesting(const QUrl &url)
{
    QFile f(url.isLocalFile() ? url.toLocalFile() : url.toString());
    if (!f.open(QIODevice::ReadOnly) || f.size() > kMax) {
        setStatus(f.isOpen() ? tr("The dictionary download is too large.") : tr("Could not read that file."),
                  LiveStatus::Kind::Problem);
        return false;
    }
    QString e;
    bool ok = installPackageFile(f.fileName(), {}, {}, &e);
    if (!ok)
        setStatus(e, LiveStatus::Kind::Problem);
    return ok;
}
void DictionaryPacks::setEnabled(const QString &id, bool enabled)
{
    if (enabled && !ProService::instance()->isActive()) {
        setStatus(ProService::lockedMessage());
        return;
    }
    QSettings settings;
    QStringList disabled = settings.value(QStringLiteral("dictionaryPacks/disabled")).toStringList();
    if (enabled)
        disabled.removeAll(id);
    else if (!disabled.contains(id))
        disabled << id;
    settings.setValue(QStringLiteral("dictionaryPacks/disabled"), disabled);
    settings.sync();
    for (auto &p : m_packs)
        if (p.id == id)
            p.enabled = enabled;
    if (!enabled)
        closeConnection(id);
    emit changed();
}
void DictionaryPacks::removePack(const QString &id)
{
    for (auto &p : m_packs)
        if (p.id == id) {
            closeConnection(id);
            QDir(p.dir).removeRecursively();
            {
                QSettings settings;
                QStringList disabled = settings.value(QStringLiteral("dictionaryPacks/disabled")).toStringList();
                disabled.removeAll(id);
                settings.setValue(QStringLiteral("dictionaryPacks/disabled"), disabled);
            }
            setStatus(tr("Removed %1.").arg(p.name));
            break;
        }
    refresh();
}
std::function<void(qint64, qint64)> DictionaryPacks::progressReporter()
{
    return [this](qint64 received, qint64 total) {
        if (m_live.setProgress(received, total))
            emit statusChanged();
    };
}
void DictionaryPacks::checkUpdate(const QString &id)
{
    const Pack *found = nullptr;
    for (auto &p : m_packs)
        if (p.id == id)
            found = &p;
    if (!found || m_busy)
        return;
    if (!ProService::instance()->isActive()) {
        setStatus(ProService::lockedMessage());
        return;
    }
    Pack pack = *found;
    setStatus(tr("Checking %1 for updates…").arg(pack.name), LiveStatus::Kind::Working);
    ProService::instance()->requestPluginDownload(
        pack.id, QStringLiteral("dictionary"),
        [this, pack](const ProService::Download &download, const QString &error) {
            if (!error.isEmpty()) {
                setStatus(error, LiveStatus::Kind::Problem);
                return;
            }
            if (!versionNewer(download.version, pack.version)) {
                setStatus(tr("%1 is up to date (%2).").arg(pack.name, pack.version));
                return;
            }
            setStatus(tr("Downloading %1 %2…").arg(pack.name, download.version), LiveStatus::Kind::Working);
            QNetworkRequest request{QUrl(download.url)};
            request.setTransferTimeout(120000);
            const QString partial = partialDownloadPath();
            StreamDownload::Download::start(
                Network::shared(), request, partial, kMax, this,
                [this, pack, download, partial](const StreamDownload::Result &result) {
                    QString e;
                    const bool ok =
                        result.ok && installPackageFile(partial, result.sha256, download.sha256, &e, {}, true);
                    QFile::remove(partial);
                    if (!result.ok)
                        setStatus(tr("Could not download the %1 update.").arg(pack.name), LiveStatus::Kind::Problem);
                    else if (!ok)
                        setStatus(e, LiveStatus::Kind::Problem);
                },
                progressReporter());
        });
}
void DictionaryPacks::installPack(const QString &id)
{
    if (m_busy || id.isEmpty())
        return;
    if (!ProService::instance()->isActive()) {
        setStatus(ProService::lockedMessage());
        return;
    }
    // A pack's id is its language; the add-on list has the full name.
    QString name = id;
    for (const QVariant &entry : Plugins::instance()->registry())
        if (entry.toMap().value(QStringLiteral("id")).toString() == id)
            name = entry.toMap().value(QStringLiteral("name")).toString();
    setStatus(tr("Downloading %1…").arg(name), LiveStatus::Kind::Working);
    ProService::instance()->requestPluginDownload(
        id, QStringLiteral("dictionary"), [this, name](const ProService::Download &download, const QString &error) {
            if (!error.isEmpty()) {
                setStatus(error, LiveStatus::Kind::Problem);
                return;
            }
            QNetworkRequest request{QUrl(download.url)};
            request.setTransferTimeout(120000);
            const QString partial = partialDownloadPath();
            StreamDownload::Download::start(
                Network::shared(), request, partial, kMax, this,
                [this, name, download, partial](const StreamDownload::Result &result) {
                    QString e;
                    const bool ok =
                        result.ok && installPackageFile(partial, result.sha256, download.sha256, &e, {}, true);
                    QFile::remove(partial);
                    if (!ok)
                        setStatus(e.isEmpty() ? tr("Could not download %1. Try again.").arg(name) : e,
                                  LiveStatus::Kind::Problem);
                },
                progressReporter());
        });
}
