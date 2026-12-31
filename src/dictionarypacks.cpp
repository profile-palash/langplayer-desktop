#include "dictionarypacks.h"

#include "apppaths.h"
#include "archive.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSettings>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTimer>

#include <algorithm>
namespace {
DictionaryPacks *g = nullptr;
constexpr qint64 kMax = 256 * 1024 * 1024;
// Dictionary downloads must be HTTPS, like plugin downloads.
bool isHttpsUrl(const QString &url)
{
    const QUrl parsed(url);
    return parsed.scheme() == u"https" && !parsed.host().isEmpty();
}
} // namespace
DictionaryPacks::DictionaryPacks(QObject *p)
    : QObject(p)
{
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
    auto o = qEnvironmentVariable("LANGPLAYER_DICTIONARY_PACK_DIR");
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
void DictionaryPacks::setStatus(const QString &t, bool b)
{
    m_status = t;
    m_busy = b;
    emit statusChanged();
    // Finished messages clear themselves; a busy status stays until done.
    if (!b && !t.isEmpty()) {
        QTimer::singleShot(6000, this, [this, t] {
            if (!m_busy && m_status == t) {
                m_status.clear();
                emit statusChanged();
            }
        });
    }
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
                         {"canUpdate", !p.updateUrl.isEmpty()}};
    return o;
}
DictionaryPacks::Result DictionaryPacks::lookup(const QString &word, const QString &lang,
                                                const QString &nativeLang) const
{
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
        QString conn = "dictpack-" + p.id;
        Result r;
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", conn);
            db.setDatabaseName(p.dir + "/dictionary.db");
            db.setConnectOptions("QSQLITE_OPEN_READONLY");
            if (db.open()) {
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
            db.close();
        }
        QSqlDatabase::removeDatabase(conn);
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
bool DictionaryPacks::installPackage(const QByteArray &zip, const QString &sha, QString *error,
                                     const QString &updateUrl, bool requireChecksum)
{
    if (zip.size() > kMax) {
        *error = tr("Dictionary pack is too large.");
        return false;
    }
    if (!Archive::checksumOk(zip, sha, requireChecksum)) {
        *error = sha.trimmed().isEmpty() ? tr("That dictionary download has no checksum, so it was not installed.")
                                         : tr("Dictionary pack download did not match its checksum; not installed.");
        return false;
    }
    auto files = Archive::readZip(zip, error);
    if (files.isEmpty())
        return false;
    QString prefix;
    if (!files.contains("pack.json"))
        for (auto &n : files.keys())
            if (n.endsWith("/pack.json")) {
                prefix = n.left(n.size() - 9);
                break;
            }
    auto j = QJsonDocument::fromJson(files.value(prefix + "pack.json")).object();
    QString id = j["id"].toString(), name = j["name"].toString();
    static QRegularExpression idRe("^[a-z0-9][a-z0-9._-]*$");
    if (j["apiVersion"].toInt() != 1 || !idRe.match(id).hasMatch() || name.isEmpty() ||
        j["language"].toString().isEmpty() || j["license"].toString().isEmpty() ||
        j["attribution"].toString().isEmpty()) {
        *error =
            tr("This dictionary pack is not for this version of LangPlayer, or is missing its licence/attribution.");
        return false;
    }
    // Data only: reject code/executables and unknown payloads.
    for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
        if (!it.key().startsWith(prefix))
            continue;
        QString rel = it.key().mid(prefix.size());
        if (!(rel == "pack.json" || rel == "dictionary.db" || rel == "ATTRIBUTION.md" || rel == "README.md" ||
              rel.startsWith("LICENSE"))) {
            *error = tr("Dictionary packs may contain data only; this package was rejected.");
            return false;
        }
    }
    if (!files.contains(prefix + "dictionary.db") || !files.contains(prefix + "ATTRIBUTION.md")) {
        *error = tr("Dictionary pack is missing its data or attribution file.");
        return false;
    }
    QString dest = QDir(packsDir()).filePath(id);
    if (!Archive::stageAndSwap(files, prefix, dest, {}, error))
        return false;
    if (!updateUrl.isEmpty()) {
        QJsonObject stored = j;
        stored["updateUrl"] = updateUrl;
        QFile pf(QDir(dest).filePath("pack.json"));
        if (pf.open(QIODevice::WriteOnly))
            pf.write(QJsonDocument(stored).toJson());
    }
    setEnabled(id, true);
    refresh();
    setStatus(tr("Installed %1 %2.").arg(name, j["version"].toString()));
    return true;
}
bool DictionaryPacks::installFromFile(const QUrl &url)
{
    QFile f(url.isLocalFile() ? url.toLocalFile() : url.toString());
    if (!f.open(QIODevice::ReadOnly) || f.size() > kMax) {
        setStatus(f.isOpen() ? tr("Dictionary pack is too large.") : tr("Could not read that file."));
        return false;
    }
    QString e;
    bool ok = installPackage(f.readAll(), {}, &e);
    if (!ok)
        setStatus(e);
    return ok;
}
void DictionaryPacks::setEnabled(const QString &id, bool enabled)
{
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
    emit changed();
}
void DictionaryPacks::removePack(const QString &id)
{
    for (auto &p : m_packs)
        if (p.id == id) {
            QDir(p.dir).removeRecursively();
            setEnabled(id, true);
            setStatus(tr("Removed %1.").arg(p.name));
            break;
        }
    refresh();
}
void DictionaryPacks::checkUpdate(const QString &id)
{
    const Pack *found = nullptr;
    for (auto &p : m_packs)
        if (p.id == id)
            found = &p;
    if (!found || found->updateUrl.isEmpty() || m_busy)
        return;
    Pack pack = *found;
    if (!isHttpsUrl(pack.updateUrl)) {
        setStatus(tr("Could not check %1 for updates.").arg(pack.name));
        return;
    }
    setStatus(tr("Checking %1 for updates…").arg(pack.name), true);
    auto *nam = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(pack.updateUrl)};
    req.setTransferTimeout(30000);
    auto *reply = nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, nam, reply, pack] {
        reply->deleteLater();
        auto info = QJsonDocument::fromJson(reply->readAll()).object();
        QString version = info["version"].toString(), download = info["downloadUrl"].toString(),
                sha = info["sha256"].toString();
        if (reply->error() != QNetworkReply::NoError || version.isEmpty() || !isHttpsUrl(download)) {
            setStatus(tr("Could not check %1 for updates.").arg(pack.name));
            nam->deleteLater();
            return;
        }
        if (!versionNewer(version, pack.version)) {
            setStatus(tr("%1 is up to date (%2).").arg(pack.name, pack.version));
            nam->deleteLater();
            return;
        }
        setStatus(tr("Downloading %1 %2…").arg(pack.name, version), true);
        QNetworkRequest dr{QUrl(download)};
        dr.setTransferTimeout(120000);
        auto *pkg = nam->get(dr);
        connect(pkg, &QNetworkReply::downloadProgress, pkg, [pkg](qint64 got, qint64) {
            if (got > kMax)
                pkg->abort();
        });
        connect(pkg, &QNetworkReply::finished, this, [this, nam, pkg, pack, sha] {
            pkg->deleteLater();
            nam->deleteLater();
            if (pkg->error() != QNetworkReply::NoError) {
                setStatus(tr("Could not download the %1 update.").arg(pack.name));
                return;
            }
            QString e;
            if (!installPackage(pkg->readAll(), sha, &e, pack.updateUrl, true))
                setStatus(e);
        });
    });
}
void DictionaryPacks::installFromLatestUrl(const QString &latestUrl)
{
    if (m_busy)
        return;
    if (!isHttpsUrl(latestUrl)) {
        setStatus(tr("This dictionary is not ready to download yet."));
        return;
    }
    setStatus(tr("Downloading dictionary…"), true);
    auto *nam = new QNetworkAccessManager(this);
    QUrl url(latestUrl);
    QNetworkRequest metaRequest{url};
    metaRequest.setTransferTimeout(30000);
    auto *reply = nam->get(metaRequest);
    connect(reply, &QNetworkReply::finished, this, [this, nam, reply, latestUrl] {
        reply->deleteLater();
        auto info = QJsonDocument::fromJson(reply->readAll()).object();
        QString download = info["downloadUrl"].toString(), sha = info["sha256"].toString();
        if (reply->error() != QNetworkReply::NoError || !isHttpsUrl(download)) {
            setStatus(tr("This dictionary is not ready to download yet."));
            nam->deleteLater();
            return;
        }
        QNetworkRequest packageRequest{QUrl(download)};
        packageRequest.setTransferTimeout(120000);
        auto *pkg = nam->get(packageRequest);
        connect(pkg, &QNetworkReply::downloadProgress, pkg, [pkg](qint64 got, qint64) {
            if (got > kMax)
                pkg->abort();
        });
        connect(pkg, &QNetworkReply::finished, this, [this, nam, pkg, sha, latestUrl] {
            pkg->deleteLater();
            nam->deleteLater();
            QString e;
            if (pkg->error() != QNetworkReply::NoError || !installPackage(pkg->readAll(), sha, &e, latestUrl, true))
                setStatus(e.isEmpty() ? tr("Download failed. Try again.") : e);
        });
    });
}
