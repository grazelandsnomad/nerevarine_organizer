#include "root_routes.h"

#include "bethesda_deploy.h"
#include "caseless_fs.h"
#include "game_adapter.h"
#include "pe_info.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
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
            adapter->gameFolders(),        adapter->looseArchiveExts(),
            adapter->looseContentSubdir(), adapter->rootMarkerFiles(),
            adapter->folderPrefixRoutes(),  adapter->extensionRoutes(),
            adapter->ue4ssModsSubdir()};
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
            // A whole-folder route (a script extender's plugins folder, the
            // remainder of a content route): every file under it goes, keeping
            // the path below the folder, less what the source skips because
            // another source places it.
            QSet<QString> skip;
            for (const QString &r : src.skipRels) skip.insert(QDir::cleanPath(r));
            QDirIterator it(src.dir, QDir::Files | QDir::NoDotAndDotDot,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString rel = QDir(src.dir).relativeFilePath(it.next());
                if (!skip.contains(rel)) names << rel;
            }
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
    // What the routes below place, kept whether or not the caller asked: the
    // content route at the end has to skip it.
    QStringList claimed;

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
            claimed << base.relativeFilePath(fi.absoluteFilePath());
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

    // Filed by suffix: Neverwinter Nights keeps one folder per kind of thing
    // and a mod ships the files bare, so the suffix is the whole of what says
    // where a file goes. Each rule is a looseRoute of its own over one
    // extension, which brings with it the two things that matter: a file the
    // mod already shipped under its destination stays put, and one under
    // another of the game's own folders is left alone.
    //
    // The suffixes have to be DISJOINT. looseRoute records what it took but
    // does not read what an earlier call took, so two rules matching one file
    // would both place it; there is no "first wins" here and no catch-all
    // rule is possible. A suffix no rule names is left where the mod has it,
    // which is the safe direction - it overlays at its own path rather than
    // being swept somewhere nothing reads.
    for (const auto &rule : routes.extensionRoutes) {
        if (rule.first.isEmpty() || rule.second.isEmpty()) continue;
        looseRoute(label, modPath, {rule.first}, rule.second, routes.gameFolders,
                   /*keepFolders=*/false, out, &claimed);
    }

    looseRoute(label, modPath, routes.looseArchiveExts, routes.looseArchiveSubdir,
               routes.gameFolders, /*keepFolders=*/false, out, &claimed);
    // redscript compiles everything under r6/scripts, folders and all.
    looseRoute(label, modPath, {QStringLiteral(".reds")}, routes.looseScriptSubdir,
               routes.gameFolders, /*keepFolders=*/true, out, &claimed);

    // Folders the engine reads from a place of their own, known by what they
    // start with (The Witcher 3's mods/mod<Name>/ and dlc/dlc<Name>/). The
    // folder keeps its own name: for that engine the name IS the load order,
    // and the loader ignores one that does not start with "mod".
    //
    // Runs before the content route below, so what it places is already in
    // `claimed` and the remainder source skips it.
    for (const auto &rule : routes.folderPrefixRoutes) {
        if (rule.first.isEmpty() || rule.second.isEmpty()) continue;
        const QDir base(modPath);
        for (const QFileInfo &top :
             base.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const QString name = top.fileName();
            if (!name.startsWith(rule.first, Qt::CaseInsensitive)) continue;
            // "mods" starts with "mod": that is the author having shipped the
            // whole path, and mods/modFoo overlays exactly where it belongs.
            if (name.compare(rule.second, Qt::CaseInsensitive) == 0) continue;
            out.append({label, top.filePath(), {}, {},
                        rule.second + QLatin1Char('/') + name});
            QDirIterator it(top.filePath(),
                            QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) claimed << base.relativeFilePath(it.next());
        }
    }

    // UE4SS script mods: a top-level folder holding Scripts/main.lua or
    // dlls/main.dll, which goes under ue4ss/Mods keeping its own name -
    // because that name is what mods.txt has to say, and ue4ss_mods writes
    // the file from these destinations.
    //
    // Known by what is INSIDE the folder rather than by what it is called: a
    // script mod's folder name is the mod's own and follows no pattern, so
    // there is nothing to match on. A mod that already ships the whole
    // ue4ss/Mods/<Name> path has that folder under one of gameFolders and is
    // left alone by the overlay, as it should be.
    if (!routes.ue4ssModsSubdir.isEmpty()) {
        const QDir base(modPath);
        for (const QFileInfo &top :
             base.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            bool isMod = false;
            for (const QString &marker : routes.ue4ssMarkers)
                if (!caseless::resolve(top.filePath(), marker).isEmpty()) {
                    isMod = true;
                    break;
                }
            if (!isMod) continue;
            out.append({label, top.filePath(), {}, {},
                        routes.ue4ssModsSubdir + QLatin1Char('/') + top.fileName()});
            QDirIterator it(top.filePath(),
                            QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) claimed << base.relativeFilePath(it.next());
        }
    }

    // The content route (Half-Life's valve_addon/, Half-Life 2's
    // hl2/custom/nerevarine/): the mod goes whole under that folder at its own
    // paths, except a top-level folder that is one of the game's own or a game
    // of its own (holds a root marker), which overlays the root as it stands.
    // So a mod shipping valve/... or hl2/custom/Mine/... lands where its author
    // put it, and a bare models/ or materials/ tree lands where the engine
    // reads it. What the routes above placed is skipped, and the whole mod is
    // claimed: the caller has nothing left to overlay.
    if (!routes.looseContentSubdir.isEmpty()) {
        const QDir  base(modPath);
        QStringList skip = claimed;
        for (const QFileInfo &top :
             base.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const QString name  = top.fileName();
            bool          stays = routes.gameFolders.contains(name, Qt::CaseInsensitive);
            if (!stays && !routes.rootMarkerFiles.isEmpty()) {
                const QStringList files = QDir(top.filePath()).entryList(QDir::Files);
                for (const QString &marker : routes.rootMarkerFiles)
                    if (files.contains(marker, Qt::CaseInsensitive)) {
                        stays = true;
                        break;
                    }
            }
            if (!stays) continue;
            // Its own source, less what a route above took out of it.
            QStringList topSkip;
            for (const QString &c : std::as_const(claimed))
                if (c.startsWith(name + QLatin1Char('/'))) topSkip << c.mid(name.size() + 1);
            out.append({label, top.filePath(), {}, topSkip, name});
            QDirIterator it(top.filePath(), QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) skip << base.relativeFilePath(it.next());
        }
        out.append({label, modPath, {}, skip, routes.looseContentSubdir});
        QDirIterator it(modPath, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString rel = base.relativeFilePath(it.next());
            if (!claimed.contains(rel)) claimed << rel;
        }
    }
    if (claimedRels) *claimedRels += claimed;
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

namespace {

bool relInListCaseless(const QStringList &list, const QString &rel)
{
    for (const QString &entry : list)
        if (entry.compare(rel, Qt::CaseInsensitive) == 0) return true;
    return false;
}

// Locate `rel` (e.g. "SKSE/Plugins/po3_BaseObjectSwapper.dll") inside a single
// DeploySource, honoring destSubdir, onlyFiles, and skipRels. Returns the
// resolved on-disk path or empty if this source does not provide it.
QString resolveInSource(const bethesda_deploy::DeploySource &src, const QString &rel)
{
    if (src.dir.isEmpty()) return {};
    QString inner = rel;
    if (!src.destSubdir.isEmpty()) {
        const QString prefix = src.destSubdir + QLatin1Char('/');
        if (!rel.startsWith(prefix, Qt::CaseInsensitive)) return {};
        inner = rel.mid(prefix.size());
    }
    if (!src.onlyFiles.isEmpty() && !relInListCaseless(src.onlyFiles, inner))
        return {};
    if (relInListCaseless(src.skipRels, inner))
        return {};
    return caseless::resolve(src.dir, inner);
}

// Highest major version reported by a PE image's VS_FIXEDFILEINFO or
// SKSEPlugin_Version record, or -1 if unreadable / neither is valid.
int pluginMajorVersion(const QString &dllPath)
{
    QFile f(dllPath);
    if (!f.open(QIODevice::ReadOnly)) return -1;
    const pe_info::Info info = pe_info::read(f.readAll());
    int best = -1;
    if (info.fileVersion.valid)
        best = qMax(best, info.fileVersion.major);
    if (info.skse.valid) {
        const pe_info::Version sv = pe_info::decodeSkseVersion(info.skse.pluginVersion);
        if (sv.valid) best = qMax(best, sv.major);
    }
    return best;
}

// Effective DLL major version that will be active after deploying `sources`
// onto `dataDir`: last source in load order wins, falling back to `dataDir`.
int effectivePluginMajor(const QList<bethesda_deploy::DeploySource> &sources,
                         const QString &dataDir, const QString &dllRel)
{
    for (int i = sources.size() - 1; i >= 0; --i) {
        const QString p = resolveInSource(sources[i], dllRel);
        if (!p.isEmpty()) return pluginMajorVersion(p);
    }
    if (!dataDir.isEmpty()) {
        const QString p = caseless::resolve(dataDir, dllRel);
        if (!p.isEmpty()) return pluginMajorVersion(p);
    }
    return -1;
}

} // namespace

QList<PluginConfigRule> defaultPluginConfigRules()
{
    return {
        {QStringLiteral("SKSE/Plugins/po3_BaseObjectSwapper.dll"),
         4,
         QStringLiteral("_SWAP.ini"),
         QStringLiteral("BaseObjectSwapper")},
        {QStringLiteral("SKSE/Plugins/po3_KeywordItemDistributor.dll"),
         5,
         QStringLiteral("_KID.ini"),
         QStringLiteral("KeywordItemDistributor")},
    };
}

QList<bethesda_deploy::DeploySource>
routePluginConfigs(const QList<bethesda_deploy::DeploySource> &sources,
                   const QString &dataDir,
                   const QList<PluginConfigRule> &rules,
                   QStringList *routedLog)
{
    if (rules.isEmpty() || sources.isEmpty()) return sources;

    // Filter down to rules whose framework DLL is actually installed at or
    // above minMajor. On games without BOS/KID (or on BOS 3 / KID 4), this
    // returns immediately without touching any mod folders.
    QList<PluginConfigRule> active;
    for (const PluginConfigRule &rule : rules) {
        if (rule.pluginDllRel.isEmpty() || rule.suffix.isEmpty() ||
            rule.targetSubdir.isEmpty())
            continue;
        if (effectivePluginMajor(sources, dataDir, rule.pluginDllRel) >= rule.minMajor)
            active.append(rule);
    }
    if (active.isEmpty()) return sources;

    QList<bethesda_deploy::DeploySource> out;
    out.reserve(sources.size());

    for (bethesda_deploy::DeploySource src : sources) {
        if (!src.onlyFiles.isEmpty() || !src.destSubdir.isEmpty()) {
            out.append(src);
            continue;
        }
        const QDir base(src.dir);
        const QStringList topFiles = base.entryList(QDir::Files, QDir::Name);
        if (topFiles.isEmpty()) {
            out.append(src);
            continue;
        }

        // Companion sources per targetSubdir, preserving rule order.
        QList<bethesda_deploy::DeploySource> extras;
        for (const PluginConfigRule &rule : active) {
            QStringList matched;
            for (const QString &name : topFiles) {
                if (!name.endsWith(rule.suffix, Qt::CaseInsensitive)) continue;
                if (relInListCaseless(src.skipRels, name)) continue;
                matched << name;
            }
            if (matched.isEmpty()) continue;

            // If this mod already ships a file with the same name inside
            // `<targetSubdir>/`, skip the root copy rather than clobbering the
            // author's subfolder copy.
            QSet<QString> alreadyInSubdir;
            const QString subPath = caseless::resolve(src.dir, rule.targetSubdir);
            if (!subPath.isEmpty()) {
                for (const QString &f : QDir(subPath).entryList(QDir::Files))
                    alreadyInSubdir.insert(f.toLower());
            }

            QStringList toRoute;
            for (const QString &name : std::as_const(matched)) {
                src.skipRels << name;
                if (alreadyInSubdir.contains(name.toLower())) continue;
                toRoute << name;
                if (routedLog) {
                    *routedLog << src.label + QStringLiteral(": ") + name
                                      + QStringLiteral(" -> ") + rule.targetSubdir
                                      + QLatin1Char('/') + name;
                }
            }
            if (!toRoute.isEmpty())
                extras.append({src.label, src.dir, toRoute, {}, rule.targetSubdir});
        }

        out.append(src);
        for (const auto &extra : std::as_const(extras))
            out.append(extra);
    }
    return out;
}

} // namespace root_routes
