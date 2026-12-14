#include "bethesda_deploy.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

#include <algorithm>
#include <utility>    // std::as_const, so a read-only walk does not detach

#include <cerrno>
#include <sys/stat.h>  // ::lstat, one call where two QFileInfos were
#include <unistd.h>    // ::link; Qt has no hardlink primitive

namespace bethesda_deploy {

namespace {

QString methodToStr(LinkMethod m)
{
    switch (m) {
    case LinkMethod::Hardlink: return QStringLiteral("hardlink");
    case LinkMethod::Symlink:  return QStringLiteral("symlink");
    case LinkMethod::Copy:     return QStringLiteral("copy");
    }
    return QStringLiteral("copy");
}

LinkMethod methodFromStr(const QString &s)
{
    if (s == QLatin1String("hardlink")) return LinkMethod::Hardlink;
    if (s == QLatin1String("symlink"))  return LinkMethod::Symlink;
    return LinkMethod::Copy;
}

// Place src -> dst with one method. dst's parent must exist and dst must not
// (link/copy/symlink all fail on an existing target).
//
// `crossDevice` comes back true when a hardlink failed because the two sides
// are on different filesystems. That is worth knowing: it is the one failure
// that is a property of the pair of trees rather than of this file, so the
// caller can stop asking.
bool tryMethod(const QString &src, const QString &dst, LinkMethod m,
               bool *crossDevice = nullptr)
{
    switch (m) {
    case LinkMethod::Hardlink:
        if (::link(QFile::encodeName(src).constData(),
                   QFile::encodeName(dst).constData()) == 0)
            return true;
        if (crossDevice && errno == EXDEV) *crossDevice = true;
        return false;
    case LinkMethod::Symlink:
        return QFile::link(src, dst);     // symlink on Unix
    case LinkMethod::Copy:
        return QFile::copy(src, dst);
    }
    return false;
}

// Anything at `path` at all, file or link, without following it.
//
// One lstat where QFileInfo::exists(p) || QFileInfo(p).isSymLink() costs two:
// exists() follows the link, so it answers false for a dangling one and the
// second call then ran on exactly the paths a stale deployment leaves behind.
bool somethingAt(const QString &path)
{
    struct stat st;
    return ::lstat(QFile::encodeName(path).constData(), &st) == 0;
}

// Try `preferred`, falling back Hardlink -> Symlink -> Copy. Copy ends the
// ladder.
bool placeFile(const QString &src, const QString &dst,
               LinkMethod preferred, LinkMethod &used,
               bool *crossDevice = nullptr)
{
    QList<LinkMethod> ladder;
    switch (preferred) {
    case LinkMethod::Hardlink: ladder = {LinkMethod::Hardlink, LinkMethod::Symlink, LinkMethod::Copy}; break;
    case LinkMethod::Symlink:  ladder = {LinkMethod::Symlink, LinkMethod::Copy}; break;
    case LinkMethod::Copy:     ladder = {LinkMethod::Copy}; break;
    }
    for (LinkMethod m : ladder) {
        if (tryMethod(src, dst, m, crossDevice)) { used = m; return true; }
    }
    return false;
}

// One spelling per path under a deploy root.
//
// The game reads its folder the way Windows does, without case, and Proton
// finds a path one component at a time: on a Linux disk, which keeps case,
// one mod's "textures/" and another's "Textures/" are two folders, and
// whatever sits in the one Proton does not walk into is never seen. Fallout
// 4's Data/ had F4SE and f4se, Meshes and meshes, and three more pairs; a
// translation that spelled its plugin's name differently landed beside the
// original instead of replacing it.
//
// canonical() spells each component as the root already does - an entry
// that is there in another case keeps its spelling, the first in name order
// if two are - and remembers each new one, so the next mod that spells it
// otherwise lands in the same place. Each folder is listed once, lazily.
class CaseFold
{
public:
    explicit CaseFold(const QString &root) : m_root(root) {}

    QString canonical(const QString &rel)
    {
        const QStringList parts = rel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        QString actualDir, foldedDir;
        QStringList out;
        out.reserve(parts.size());
        for (const QString &part : parts) {
            QHash<QString, QString> &kids = childrenOf(foldedDir, actualDir);
            const QString folded = part.toCaseFolded();
            auto it = kids.constFind(folded);
            if (it == kids.cend()) it = kids.insert(folded, part);
            out << it.value();
            actualDir = actualDir.isEmpty() ? it.value()
                                            : actualDir + QLatin1Char('/') + it.value();
            foldedDir = foldedDir.isEmpty() ? folded : foldedDir + QLatin1Char('/') + folded;
        }
        return out.join(QLatin1Char('/'));
    }

private:
    QHash<QString, QString> &childrenOf(const QString &foldedDir, const QString &actualDir)
    {
        auto it = m_children.find(foldedDir);
        if (it != m_children.end()) return it.value();
        QHash<QString, QString> kids;
        const QDir dir(actualDir.isEmpty() ? m_root : QDir(m_root).filePath(actualDir));
        // Name order, so of two twins already there the same one always wins.
        const QStringList names = dir.entryList(
            QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
            QDir::Name);
        for (const QString &n : names) {
            const QString folded = n.toCaseFolded();
            if (!kids.contains(folded)) kids.insert(folded, n);
        }
        return m_children.insert(foldedDir, kids).value();
    }

    QString m_root;
    QHash<QString, QHash<QString, QString>> m_children;  // folded dir -> folded name -> name
};

// The folders that held the files an undeploy took out, emptied by it: gone
// too, deepest first, up to (never including) the root. Left standing, an old
// deployment's "meshes" beside the game's "Meshes" kept the spellings apart
// for the next deploy. QDir::rmdir only ever removes an empty folder, so one
// that still holds anything - a restored original, a file of the user's - is
// left as it is.
void pruneEmptyDirs(const QString &root, const QSet<QString> &dirs)
{
    const QString cleanRoot = QDir::cleanPath(root);
    QStringList todo(dirs.cbegin(), dirs.cend());
    std::sort(todo.begin(), todo.end(), [](const QString &a, const QString &b) {
        return a.size() > b.size();
    });
    for (QString d : std::as_const(todo)) {
        d = QDir::cleanPath(d);
        while (d.startsWith(cleanRoot + QLatin1Char('/'))) {
            if (!QDir().rmdir(d)) break;
            d = QFileInfo(d).path();
        }
    }
}

// Move `from` to `to`, crossing filesystems via copy+remove if rename fails.
bool moveFile(const QString &from, const QString &to)
{
    QDir().mkpath(QFileInfo(to).absolutePath());
    if (QFile::exists(to)) QFile::remove(to);
    if (QFile::rename(from, to)) return true;
    if (QFile::copy(from, to)) { QFile::remove(from); return true; }
    return false;
}

} // namespace

QList<PlannedFile> plan(const QString &dataDir, const QList<DeploySource> &sources)
{
    QList<PlannedFile> out;
    QHash<QString, int> relToIdx;   // rel -> index in out, so rel is one key
    CaseFold fold(dataDir);         // one spelling per path

    for (const DeploySource &src : sources) {
        const QDir base(src.dir);
        // QDirIterator hands back paths that begin with src.dir, so the
        // relative part is a slice of the string we already have.
        // QDir::relativeFilePath cleans and splits both sides to reach the
        // same answer, once per file.
        const QString prefix = QDir::cleanPath(src.dir) + QLatin1Char('/');

        // Either the named files or everything under `dir`. Materialised
        // rather than iterated lazily so both cases share one loop body; the
        // cost is a QString per file, which is nothing beside linking them.
        QStringList absFiles;
        if (!src.onlyFiles.isEmpty()) {
            for (const QString &name : src.onlyFiles) {
                const QString abs = base.filePath(name);
                if (QFileInfo::exists(abs)) absFiles << abs;
            }
        } else {
            // A set, because a routed mod can name several files and this walk
            // sees every one of them.
            QSet<QString> skip;
            for (const QString &r : src.skipRels) skip.insert(QDir::cleanPath(r));
            QDirIterator it(src.dir,
                            QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString abs = it.next();
                if (!skip.isEmpty() && skip.contains(base.relativeFilePath(abs)))
                    continue;
                absFiles << abs;
            }
        }

        for (const QString &abs : std::as_const(absFiles)) {
            QString rel = abs.startsWith(prefix) ? abs.mid(prefix.size())
                                                 : base.relativeFilePath(abs);
            if (rel.startsWith(QLatin1String(".."))) continue;   // don't escape Data/
            if (!src.destSubdir.isEmpty()) rel = src.destSubdir + QLatin1Char('/') + rel;
            // As Data/ already spells it: a mod's "textures/" joins the game's
            // "Textures/", and a file another mod placed in another case is
            // the same file, which this one now wins.
            rel = fold.canonical(rel);

            const auto at = relToIdx.constFind(rel);
            if (at != relToIdx.constEnd()) {     // later in load order wins
                out[at.value()] = {rel, abs, src.label};
                continue;
            }
            relToIdx.insert(rel, int(out.size()));
            out.append({rel, abs, src.label});
        }
    }
    return out;
}

DeployResult apply(const QString &dataDir,
                   const QString &backupDir,
                   const QList<PlannedFile> &planned,
                   const Manifest &prev,
                   LinkMethod preferred,
                   const ProgressFn &progress)
{
    DeployResult res;
    const QDir data(dataDir);

    // What the last deploy put where, so a planned path can be compared with
    // what is already on disk instead of being laid down again.
    QHash<QString, DeployedFile> was;
    was.reserve(prev.files.size());
    for (const DeployedFile &f : prev.files) was.insert(f.rel, f);

    // Which paths this deploy still wants, for the removal pass below.
    QSet<QString> wanted;
    wanted.reserve(planned.size());
    for (const PlannedFile &p : planned) wanted.insert(p.rel);

    // One mkpath per destination folder rather than per file: 33,811 files of
    // a real list sit in some 2,100 folders, and mkpath stats every component
    // of the path it is handed.
    QSet<QString> haveDir;
    // Source folders already known to sit on another filesystem than dataDir.
    // A cross-filesystem ::link() fails with EXDEV, and a mods library is one
    // mount, so the answer for the first file of a folder is the answer for
    // all of them - and it costs no extra stat to learn, only the one failure
    // that was going to happen anyway.
    QSet<QString> crossDev;

    // Both passes report, since on a re-deploy the removals are real work too.
    const int total = int(planned.size()) + int(prev.files.size());
    if (progress) progress(0, total);
    // Report every 64 files, not every file: each callback hops a value onto
    // the UI thread, and a 33,000-file list would post 33,000 events to move a
    // bar by fractions of a pixel.
    constexpr int kReportEvery = 64;
    int seen = 0;

    for (const PlannedFile &p : planned) {
        if (progress && (++seen % kReportEvery) == 0) progress(seen, total);
        const QString dst = data.filePath(p.rel);

        const auto old   = was.constFind(p.rel);
        const bool known = old != was.cend();

        // Ours already, placed from this very file, and still on disk: the
        // whole point of planning first. Nothing is unlinked and nothing is
        // linked. An empty recorded source means a manifest from before that
        // field existed, which says nothing, so it falls through to a relink.
        if (known && !old->source.isEmpty() && old->source == p.source
            && somethingAt(dst)) {
            DeployedFile f = *old;
            f.sourceMod = p.sourceMod;
            res.manifest.files.append(f);
            ++res.kept;
            continue;
        }

        const QString dir = QFileInfo(dst).path();
        if (!haveDir.contains(dir)) { QDir().mkpath(dir); haveDir.insert(dir); }

        // Already ours, so what is there is ours to replace: the game's own
        // file underneath was backed up when this path was first displaced,
        // and that fact has to outlive the relink.
        bool displaced = known && old->displacedVanilla;
        if (known) {
            if (somethingAt(dst)) QFile::remove(dst);
        } else if (somethingAt(dst)) {
            // First time we place this path: anything here is the game's own.
            const QString bak = QDir(backupDir).filePath(p.rel);
            if (!moveFile(dst, bak)) {
                res.errors << QStringLiteral("backup failed: %1").arg(p.rel);
                continue;
            }
            displaced = true;
            ++res.vanillaBackedUp;
        }

        const QString srcDir = QFileInfo(p.source).path();
        LinkMethod start = preferred;
        if (start == LinkMethod::Hardlink && crossDev.contains(srcDir))
            start = LinkMethod::Symlink;

        LinkMethod used;
        bool exdev = false;
        if (!placeFile(p.source, dst, start, used, &exdev)) {
            res.errors << QStringLiteral("deploy failed: %1").arg(p.rel);
            // Displaced the game's own file then failed to place ours: put the
            // original back, so Data/ is not left with a hole.
            if (displaced && !known) {
                moveFile(QDir(backupDir).filePath(p.rel), dst);
                --res.vanillaBackedUp;
            }
            continue;
        }
        if (exdev) crossDev.insert(srcDir);

        res.manifest.files.append({p.rel, p.sourceMod, used, displaced, p.source});
        if (known) ++res.relinked;
        else       ++res.added;
    }

    // In the old deployment and not in this one: ours to take back out.
    QSet<QString> emptied;   // folders a removal may have left empty
    for (const DeployedFile &f : prev.files) {
        if (progress && (++seen % kReportEvery) == 0) progress(seen, total);
        if (wanted.contains(f.rel)) continue;
        const QString dst = data.filePath(f.rel);
        if (somethingAt(dst)) {
            if (QFile::remove(dst)) {
                ++res.removed;
                emptied.insert(QFileInfo(dst).path());
            } else {
                res.errors << QStringLiteral("remove failed: %1").arg(f.rel);
            }
        }
        if (f.displacedVanilla) {
            const QString bak = QDir(backupDir).filePath(f.rel);
            if (somethingAt(bak) && !moveFile(bak, dst))
                res.errors << QStringLiteral("restore failed: %1").arg(f.rel);
        }
    }
    pruneEmptyDirs(dataDir, emptied);

    res.filesDeployed = res.manifest.files.size();
    return res;
}

DeployResult deploy(const QString &dataDir,
                    const QString &backupDir,
                    const QList<DeploySource> &sources,
                    LinkMethod preferred,
                    const ProgressFn &progress)
{
    // A deploy onto nothing: every planned file is an addition, which is what
    // this always was. The counting pass it used to make is gone - the plan is
    // the count.
    return apply(dataDir, backupDir, plan(dataDir, sources), Manifest{},
                 preferred, progress);
}

UndeployResult undeploy(const QString &dataDir,
                        const QString &backupDir,
                        const Manifest &manifest,
                        const ProgressFn &progress)
{
    UndeployResult res;
    const QDir data(dataDir);
    // The manifest already knows the total, so no counting pass here.
    constexpr int kReportEvery = 64;
    int seen = 0;
    QSet<QString> emptied;   // folders a removal may have left empty

    for (const DeployedFile &f : manifest.files) {
        if (progress && (++seen % kReportEvery) == 0)
            progress(seen, int(manifest.files.size()));
        const QString dst = data.filePath(f.rel);
        if (somethingAt(dst)) {
            if (QFile::remove(dst)) {
                ++res.removed;
                emptied.insert(QFileInfo(dst).absolutePath());
            } else {
                res.errors << QStringLiteral("remove failed: %1").arg(f.rel);
            }
        }
        if (f.displacedVanilla) {
            const QString bak = QDir(backupDir).filePath(f.rel);
            if (somethingAt(bak)) {
                if (moveFile(bak, dst)) ++res.restored;
                else res.errors << QStringLiteral("restore failed: %1").arg(f.rel);
            }
        }
    }
    pruneEmptyDirs(dataDir, emptied);
    return res;
}

QString manifestToJson(const Manifest &m)
{
    QJsonArray arr;
    for (const DeployedFile &f : m.files) {
        QJsonObject o;
        o.insert(QStringLiteral("rel"),    f.rel);
        o.insert(QStringLiteral("mod"),    f.sourceMod);
        o.insert(QStringLiteral("method"), methodToStr(f.method));
        if (f.displacedVanilla) o.insert(QStringLiteral("vanilla"), true);
        // Where it came from, so the next deploy can leave it alone. Omitted
        // when unknown rather than written empty, which keeps a manifest this
        // size from carrying 33,000 empty strings.
        if (!f.source.isEmpty()) o.insert(QStringLiteral("src"), f.source);
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"),  QStringLiteral("nerevarine_deploy_manifest"));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("files"),   arr);
    // Additive, so a manifest written before this existed still reads back
    // fine - it just reports no overrides to take away.
    if (!m.dllOverrides.isEmpty())
        root.insert(QStringLiteral("dll_overrides"),
                    QJsonArray::fromStringList(m.dllOverrides));
    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented));
}

QString sourceFingerprint(const QStringList &mods, const QStringList &loadOrder)
{
    // Unit and record separators: neither can occur in a path or a plugin
    // name, so no two different inputs join to the same bytes.
    // The version leads: a deploy that now lays files out differently - one
    // spelling per path since 2 - is stale against every older one, and the
    // next Start or deploy redoes it. 3 is the first that records where each
    // file came from; bumping it buys one full re-deploy, after which every
    // deploy is a diff against a manifest that knows its own sources.
    const QString joined = QStringLiteral("deploy-v3") + QChar(0x1f)
                         + mods.join(QChar(0x1e)) + QChar(0x1f)
                         + loadOrder.join(QChar(0x1e));
    return QString::fromLatin1(
        QCryptographicHash::hash(joined.toUtf8(), QCryptographicHash::Sha1).toHex());
}

QString existingSpelling(const QString &dir, const QString &name)
{
    if (dir.isEmpty() || name.isEmpty()) return {};
    const QDir      d(dir);
    const QFileInfo exact(d.filePath(name));
    if (exact.isFile()) return exact.filePath();
    if (!d.exists()) return {};
    // The same name in another case: a Linux disk keeps case, and the game
    // asks for its files as Windows does, without it.
    const QStringList names = d.entryList(QDir::Files | QDir::Hidden);
    for (const QString &n : names)
        if (n.compare(name, Qt::CaseInsensitive) == 0) return d.filePath(n);
    return {};
}

QString missingGameExe(const QString &gameRoot, const QStringList &exeNames)
{
    const QDir root(gameRoot);
    QString first;
    for (const QString &rel : exeNames) {
        if (rel.isEmpty()) continue;
        if (first.isEmpty()) first = rel;
        const QFileInfo fi(root.filePath(rel));
        if (!existingSpelling(fi.path(), fi.fileName()).isEmpty()) return {};
    }
    return first;
}

GameLocation followMovedGame(const QString &savedData, const QString &foundData,
                             const QStringList &exeNames, const QString &rootFromData)
{
    const auto root = [&](const QString &data) {
        return QDir::cleanPath(data + QLatin1Char('/') + rootFromData);
    };
    if (savedData.isEmpty()) return {foundData, {}};
    if (missingGameExe(root(savedData), exeNames).isEmpty()) return {savedData, {}};
    if (foundData.isEmpty()
        || QDir::cleanPath(foundData) == QDir::cleanPath(savedData)
        || !missingGameExe(root(foundData), exeNames).isEmpty())
        return {savedData, {}};
    return {foundData, savedData};
}

Manifest manifestFromJson(const QString &json)
{
    Manifest m;
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isObject()) return m;
    const QJsonArray arr = doc.object().value(QStringLiteral("files")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        DeployedFile f;
        f.rel              = o.value(QStringLiteral("rel")).toString();
        f.sourceMod        = o.value(QStringLiteral("mod")).toString();
        f.method           = methodFromStr(o.value(QStringLiteral("method")).toString());
        f.displacedVanilla = o.value(QStringLiteral("vanilla")).toBool(false);
        // Absent in every manifest written before "src" existed. Empty is
        // "unknown", and apply() relinks what it cannot vouch for.
        f.source           = o.value(QStringLiteral("src")).toString();
        if (!f.rel.isEmpty()) m.files.append(f);
    }
    for (const QJsonValue &v : doc.object().value(QStringLiteral("dll_overrides")).toArray())
        if (!v.toString().isEmpty()) m.dllOverrides << v.toString();
    return m;
}

} // namespace bethesda_deploy
