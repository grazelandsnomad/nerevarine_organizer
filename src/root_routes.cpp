#include "root_routes.h"

#include "game_adapter.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <QSet>

#include <algorithm>
#include <utility>

namespace root_routes {
namespace {

bool isPakPart(const QString &name)
{
    return name.endsWith(QLatin1String(".pak"),  Qt::CaseInsensitive)
        || name.endsWith(QLatin1String(".ucas"), Qt::CaseInsensitive)
        || name.endsWith(QLatin1String(".utoc"), Qt::CaseInsensitive);
}

// The shallowest folder named OBSE inside the mod, or empty.
QString extenderFolder(const QString &modPath)
{
    QString best;
    QDirIterator it(modPath, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString d = it.next();
        if (QFileInfo(d).fileName().compare(QLatin1String("OBSE"), Qt::CaseInsensitive) != 0)
            continue;
        if (best.isEmpty() || d.count(QLatin1Char('/')) < best.count(QLatin1Char('/')))
            best = d;
    }
    return best;
}

bool hasAnyExt(const QString &name, const QStringList &exts)
{
    for (const QString &e : exts)
        if (name.endsWith(e, Qt::CaseInsensitive)) return true;
    return false;
}

// Where the folder path `parts` holds `want` as a run of whole segments,
// compared without case; -1 when it does not.
int runAt(const QStringList &parts, const QStringList &want)
{
    for (int i = 0; i + want.size() <= parts.size(); ++i) {
        bool same = true;
        for (int k = 0; same && k < want.size(); ++k)
            same = parts[i + k].compare(want[k], Qt::CaseInsensitive) == 0;
        if (same) return i;
    }
    return -1;
}

// Files of one kind that have no place in the game's tree, sent to `dest`.
// By the folder a file sits in:
//
//   - under `dest` from the mod's top, at any depth: left alone. The overlay
//     places it at its own path, and a script in r6/scripts/<Mod>/ has to stay
//     in that folder - gathered by name, two mods' Main.reds were one file.
//   - under `dest` inside a wrapper folder: sent to `dest`, keeping the path
//     below it. The overlay would put it at <install>/<wrapper>/..., which
//     the game never reads.
//   - under another of the game's own folders: left alone. A plugin's bundled
//     scripts and a REDmod's archives are where their loader looks for them.
//   - anywhere else: sent to `dest`. With `keepFolders` its folders below the
//     mod's top come along, for an engine that reads `dest` recursively;
//     without, it goes into `dest` itself, for one that does not.
void looseRoute(const QString &label, const QString &modPath, const QStringList &exts,
                const QString &dest, const QStringList &gameFolders, bool keepFolders,
                QList<bethesda_deploy::DeploySource> &out, QStringList *claimedRels)
{
    if (dest.isEmpty()) return;
    const QDir base(modPath);
    const QStringList destParts = dest.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QHash<QString, QStringList> byDir;
    QHash<QString, QString>     targetOf; // source folder -> where its files go
    QStringList dirs;   // first-seen order, sorted below for a stable result
    QDirIterator it(modPath, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo fi(it.next());
        if (!hasAnyExt(fi.fileName(), exts)) continue;
        const QString dir = fi.absolutePath();
        if (!byDir.contains(dir)) {
            QString relDir = base.relativeFilePath(dir);
            if (relDir == QLatin1String(".")) relDir.clear();
            const QStringList parts = relDir.split(QLatin1Char('/'), Qt::SkipEmptyParts);
            const int         at    = runAt(parts, destParts);
            QString           target;
            if (at == 0) {
                target = QString(); // already there
            } else if (at > 0) {
                target =
                    (destParts + parts.mid(at + destParts.size())).join(QLatin1Char('/'));
            } else {
                bool inGameTree = false;
                for (const QString &part : parts)
                    if (gameFolders.contains(part, Qt::CaseInsensitive))
                        inGameTree = true;
                if (!inGameTree)
                    target = (keepFolders && !relDir.isEmpty())
                                 ? dest + QLatin1Char('/') + relDir
                                 : dest;
            }
            targetOf.insert(dir, target);
            byDir.insert(dir, {});
            if (!target.isEmpty()) dirs << dir;
        }
        if (targetOf.value(dir).isEmpty()) continue;
        byDir[dir] << fi.fileName();
        if (claimedRels) *claimedRels << base.relativeFilePath(fi.absoluteFilePath());
    }
    std::sort(dirs.begin(), dirs.end());
    for (const QString &dir : dirs) {
        QStringList names = byDir.value(dir);
        names.sort();
        out.append({label, dir, names, {}, targetOf.value(dir)});
    }
}

} // namespace

Routes forAdapter(const ::GameAdapter *adapter)
{
    if (!adapter) return {};
    return {adapter->pakModsSubdir(),      adapter->extenderPluginsSubdir(),
            adapter->looseArchiveSubdir(), adapter->looseScriptSubdir(),
            adapter->gameFolders(),        adapter->looseArchiveExts()};
}

QHash<QString, QString> destinations(const QString &modPath, const Routes &routes)
{
    QHash<QString, QString> out;
    if (modPath.isEmpty() || !QDir(modPath).exists()) return out;
    const QDir base(modPath);
    // sourcesFor gives, per routed group, the source folder, the file names in
    // it (empty = the whole folder) and the destination relative to the game
    // root. That is every routed shape, not just the loose archives.
    for (const auto &src : sourcesFor(QString(), modPath, routes)) {
        if (src.destSubdir.isEmpty()) continue;
        QStringList names = src.onlyFiles;
        if (names.isEmpty()) {
            // A whole-folder route (a script extender's plugins folder): every
            // file under it goes, keeping the path below the folder.
            QDirIterator it(src.dir, QDir::Files | QDir::NoDotAndDotDot,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) names << QDir(src.dir).relativeFilePath(it.next());
        }
        for (const QString &name : std::as_const(names)) {
            const QString rel = base.relativeFilePath(src.dir + QLatin1Char('/') + name);
            out.insert(rel.toLower(),
                       (src.destSubdir + QLatin1Char('/') + name).toLower());
        }
    }
    return out;
}

QList<bethesda_deploy::DeploySource> sourcesFor(const QString &label,
                                                const QString &modPath,
                                                const Routes &routes,
                                                QStringList *claimedRels)
{
    QList<bethesda_deploy::DeploySource> out;
    if (modPath.isEmpty() || !QDir(modPath).exists()) return out;

    if (!routes.pakModsSubdir.isEmpty()) {
        // Grouped by the folder they sit in, since a DeploySource names files
        // relative to one folder. Flattened into ~mods: where the mod kept
        // them says nothing the engine reads.
        // Every part is claimed, even one already in ~mods: this source places
        // it, so an overlay of the same mod must not place it a second time.
        const QDir base(modPath);

        QHash<QString, QStringList> byDir;
        QStringList dirs;   // first-seen order, so the result is stable
        QDirIterator it(modPath, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo fi(it.next());
            if (!isPakPart(fi.fileName())) continue;
            const QString dir = fi.absolutePath();
            if (!byDir.contains(dir)) dirs << dir;
            byDir[dir] << fi.fileName();
            if (claimedRels) *claimedRels << base.relativeFilePath(fi.absoluteFilePath());
        }
        std::sort(dirs.begin(), dirs.end());
        const QString paksParent = QFileInfo(routes.pakModsSubdir).path();
        for (const QString &dir : dirs) {
            QStringList names = byDir.value(dir);
            names.sort();
            const bool logic = QFileInfo(dir).fileName()
                .compare(QLatin1String("LogicMods"), Qt::CaseInsensitive) == 0;
            out.append({label, dir, names, {},
                        logic ? paksParent + QStringLiteral("/LogicMods")
                              : routes.pakModsSubdir});
        }
    }

    if (!routes.extenderPluginsSubdir.isEmpty()) {
        const QString obse = extenderFolder(modPath);
        if (!obse.isEmpty())
            out.append({label, obse, {}, {}, routes.extenderPluginsSubdir});
    }

    looseRoute(label, modPath, routes.looseArchiveExts, routes.looseArchiveSubdir,
               routes.gameFolders, /*keepFolders=*/false, out, claimedRels);
    // redscript compiles everything under r6/scripts, folders and all.
    looseRoute(label, modPath, {QStringLiteral(".reds")}, routes.looseScriptSubdir,
               routes.gameFolders, /*keepFolders=*/true, out, claimedRels);
    return out;
}

bool onlyRoutedContent(const QString &modPath, const Routes &routes)
{
    if (routes.pakModsSubdir.isEmpty() && routes.extenderPluginsSubdir.isEmpty())
        return false;
    const QString obse = routes.extenderPluginsSubdir.isEmpty()
        ? QString() : extenderFolder(modPath);
    bool routed = false;
    QDirIterator it(modPath, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString f = it.next();
        const QString name = QFileInfo(f).fileName();
        if (!routes.pakModsSubdir.isEmpty() && isPakPart(name)) { routed = true; continue; }
        if (!obse.isEmpty() && f.startsWith(obse + QLatin1Char('/'))) { routed = true; continue; }
        // Paperwork rides along with every kind of mod and decides nothing.
        const QString low = name.toLower();
        if (low.endsWith(QLatin1String(".txt")) || low.endsWith(QLatin1String(".md"))
            || low.endsWith(QLatin1String(".pdf")) || low.endsWith(QLatin1String(".png"))
            || low.endsWith(QLatin1String(".jpg")) || low.endsWith(QLatin1String(".url")))
            continue;
        return false;
    }
    return routed;
}

QHash<QString, QString> homesByName(const QString &deployRoot, const QString &underDir,
                                    const QString &suffix)
{
    QHash<QString, QString> homes;
    if (deployRoot.isEmpty() || underDir.isEmpty() || suffix.isEmpty()) return homes;
    // The folder as the disk spells it: Linux keeps case, and a Windows game's
    // own files say "sds_retail" in whatever case the publisher shipped.
    const QDir root(deployRoot);
    QString    under;
    for (const QString &d : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (d.compare(underDir, Qt::CaseInsensitive) == 0) {
            under = d;
            break;
        }
    if (under.isEmpty()) return homes;

    QSet<QString> twice;
    QDirIterator  it(root.filePath(under), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo fi(it.next());
        if (!fi.fileName().endsWith(suffix, Qt::CaseInsensitive)) continue;
        const QString name = fi.fileName().toLower();
        const QString dir  = root.relativeFilePath(fi.absolutePath());
        const auto    seen = homes.constFind(name);
        if (seen != homes.constEnd() && *seen != dir)
            twice.insert(name);
        else
            homes.insert(name, dir);
    }
    for (const QString &n : std::as_const(twice)) homes.remove(n);
    return homes;
}

QList<bethesda_deploy::DeploySource>
routeByHome(const QList<bethesda_deploy::DeploySource> &sources,
            const QHash<QString, QString> &homes, const QString &suffix,
            const QString &underDir, QStringList *unrouted)
{
    if (suffix.isEmpty() || underDir.isEmpty()) return sources;
    QList<bethesda_deploy::DeploySource> out;
    out.reserve(sources.size());
    for (bethesda_deploy::DeploySource src : sources) {
        // Only a whole-folder overlay places files at their own path; a source
        // that names its files, or is aimed at a folder, already says where
        // they go.
        if (!src.onlyFiles.isEmpty() || !src.destSubdir.isEmpty()) {
            out.append(src);
            continue;
        }
        const QDir base(src.dir);
        // The loose ones, by lowercased name. "Loose" is outside any folder
        // named like underDir, at any depth: a tree the mod already shaped -
        // sds_retail/ itself, or one a DLC keeps further down - lands where
        // the mod put it, and a DLC's file must not be sent to the base
        // game's folder of the same name.
        QHash<QString, QList<QFileInfo>> loose;
        QDirIterator it(src.dir, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo fi(it.next());
            if (!fi.fileName().endsWith(suffix, Qt::CaseInsensitive)) continue;
            const QString rel = base.relativeFilePath(fi.absoluteFilePath());
            if (src.skipRels.contains(rel)) continue; // placed by another source
            bool inTree = false;
            for (const QString &part : QFileInfo(rel).path().split(QLatin1Char('/')))
                if (part.compare(underDir, Qt::CaseInsensitive) == 0) inTree = true;
            if (inTree) continue;
            loose[fi.fileName().toLower()].append(fi);
        }

        QStringList names = loose.keys();
        names.sort();
        // Grouped by the folder a file sits in and where it goes, since one
        // source names files relative to one folder. QMap for a stable order.
        QMap<std::pair<QString, QString>, QStringList> routed;
        for (const QString &name : std::as_const(names)) {
            const QList<QFileInfo> files = loose.value(name);
            const auto             home  = homes.constFind(name);
            // Two of one name in one mod are options to choose between, not
            // two copies to place; sending both to one folder would let
            // whichever sorts last win.
            if (home == homes.constEnd() || files.size() > 1) {
                if (unrouted)
                    for (const QFileInfo &fi : files)
                        *unrouted << src.label + QStringLiteral(": ") +
                                         base.relativeFilePath(fi.absoluteFilePath());
                continue;
            }
            const QFileInfo &fi = files.first();
            routed[{fi.absolutePath(), *home}] << fi.fileName();
            src.skipRels << base.relativeFilePath(fi.absoluteFilePath());
        }

        out.append(src);
        // Right after the mod's own source, so the load order still decides
        // between this file and another mod's copy of it.
        for (auto r = routed.cbegin(); r != routed.cend(); ++r)
            out.append({src.label, r.key().first, r.value(), {}, r.key().second});
    }
    return out;
}

} // namespace root_routes
