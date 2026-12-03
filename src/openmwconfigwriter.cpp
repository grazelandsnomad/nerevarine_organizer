#include "openmwconfigwriter.h"

#include "master_satisfaction.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QStringView>

#include <algorithm>
#include <utility>

namespace openmw {

// Markers wrapping our own data=/content= lines. renderOpenMWConfig,
// prepareForSync and externalDataPaths all key off these.
namespace {
const QString kManagedBegin = QStringLiteral("# --- Nerevarine Organizer BEGIN ---");
const QString kManagedEnd   = QStringLiteral("# --- Nerevarine Organizer END ---");
} // namespace

SyncPrepareResult prepareForSync(const SyncPrepareInputs &in)
{
    const QString &kBegin = kManagedBegin;
    const QString &kEnd   = kManagedEnd;
    static const QStringList contentExts{".esp", ".esm", ".omwaddon", ".omwscripts"};

    SyncPrepareResult out;
    out.mods = in.mods;     // copy; we mutate suppressedPlugins/groundcoverFiles

    QString existing = in.existingCfg;
    const QString modsRootForRescue = in.modsRoot.isEmpty()
        ? QString() : QDir::cleanPath(in.modsRoot);

    // Orphan-managed rescue: on Import or remove-keep-on-disk, the managed
    // section can hold data= lines no current mod claims. The scrub below would
    // drop them (and their content= plugins), wiping the Launcher Content List
    // for mods still on disk. So an orphan path whose folder still has plugins
    // gets re-emitted OUTSIDE the managed section.
    // Does this directory still hold a plugin? Asked of both the rescue below
    // and the orphan test further down, so the two agree about what a live mod
    // folder is. Memoised: a config can name hundreds of these.
    QHash<QString, bool> liveFolderMemo;
    const auto folderStillHoldsPlugins = [&](const QString &rawPath) -> bool {
        const auto memo = liveFolderMemo.constFind(rawPath);
        if (memo != liveFolderMemo.constEnd()) return *memo;
        QStringList filters;
        for (const QString &ext : contentExts) filters << "*" + ext;
        QDir d(rawPath);
        const bool live = d.exists()
                       && !d.entryList(filters, QDir::Files).isEmpty();
        liveFolderMemo.insert(rawPath, live);
        return live;
    };

    QSet<QString> rescuedManagedPaths;
    // Set when the managed section still describes a real, populated mod that
    // nothing in this pass claims. Read by the bail below.
    bool managedSectionDescribesLiveMods = false;
    {
        QStringList rescuedDataLines;
        if (!modsRootForRescue.isEmpty()) {
            bool inManaged = false;
            QStringList filters;
            for (const QString &ext : contentExts) filters << "*" + ext;
            for (const QString &raw : existing.split('\n')) {
                QString line = raw;
                if (line.endsWith('\r')) line.chop(1);
                if (line == kBegin) { inManaged = true;  continue; }
                if (line == kEnd)   { inManaged = false; continue; }
                if (!inManaged) continue;
                if (!line.startsWith(QStringLiteral("data="))) continue;
                QString path = line.mid(5);
                if (path.size() >= 2 && path.startsWith('"') && path.endsWith('"'))
                    path = path.mid(1, path.size() - 2);
                const QString clean = QDir::cleanPath(path);
                if (clean != modsRootForRescue
                    && !clean.startsWith(modsRootForRescue + "/")) continue;
                bool claimed = false;
                for (const QString &mp : in.managedModPaths) {
                    if (clean == mp || clean.startsWith(mp + "/")) {
                        claimed = true;
                        break;
                    }
                }
                if (claimed) continue;
                if (!folderStillHoldsPlugins(path)) continue;
                rescuedDataLines << QStringLiteral("data=\"") + path
                                  + QStringLiteral("\"");
                rescuedManagedPaths.insert(clean);
            }
        }
        managedSectionDescribesLiveMods = !rescuedDataLines.isEmpty();
        if (!rescuedDataLines.isEmpty())
            existing = rescuedDataLines.join('\n') + '\n' + existing;
    }

    // A list with mods in it that claims not one of them is on disk, while the
    // config still names a folder full of plugins. Those two things cannot
    // both be true, and it is what a bad install-status probe looks like from
    // here: acting on it rewrites the file the game loads from with nothing in
    // it. Refuse the pass and hand the file back as it stands.
    //
    // Not the same as an empty list, which is how a user who removed their
    // last mod but kept the folder arrives - that one is legitimate and the
    // rescue above handles it. The difference is mods present and all of them
    // disowned. Nor does an unmounted library trip this: the rescue only
    // counts folders that exist and still hold plugins, so a drive that is not
    // there leaves managedSectionDescribesLiveMods false.
    //
    // This guard earns its place because the rescue is a one-shot net: it
    // moves those lines into the preamble, so the NEXT pass finds nothing left
    // inside the managed section to rescue and scrubs them for real. One
    // session is enough to lose the lot.
    if (in.managedModPaths.isEmpty() && !in.mods.isEmpty()
        && managedSectionDescribesLiveMods) {
        out.scrubbedExisting  = in.existingCfg;
        out.effectiveLoadOrder = in.loadOrder;
        out.persistLoadOrder   = in.loadOrder;
        out.refusedEmptyClaim  = true;
        return out;
    }

    // Launcher-only externals: the Launcher only writes selected data=/content=
    // into openmw.cfg on Save/Play. Someone who set up via openmw-launcher and
    // never reopened it can have vanilla data=/content= in launcher.cfg but not
    // openmw.cfg. Treat as real external state, synthesised outside BEGIN/END.
    if (!in.launcherCfgText.isEmpty()) {
        const QStringList lcDataPaths   = readLauncherCfgDataPaths(in.launcherCfgText);
        const QStringList lcContentFiles = readLauncherCfgContentOrder(in.launcherCfgText);

        QSet<QString> existingDataPaths;
        QSet<QString> existingContent;
        for (const QString &raw : existing.split('\n')) {
            QString l = raw;
            if (l.endsWith('\r')) l.chop(1);
            if (l.startsWith(QStringLiteral("data="))) {
                QString p = l.mid(5);
                if (p.size() >= 2 && p.startsWith('"') && p.endsWith('"'))
                    p = p.mid(1, p.size() - 2);
                existingDataPaths.insert(QDir::cleanPath(p));
            } else if (l.startsWith(QStringLiteral("content="))) {
                existingContent.insert(l.mid(8));
            }
        }

        // Filenames any managed mod knows, enabled or not. Disabled-mod plugins
        // are still ours; carrying them back as fake externals would leave their
        // content= in the launcher's Selected list when disabled.
        QSet<QString> allManagedFilenames;
        for (const auto &cm : out.mods)
            for (const auto &p : cm.pluginDirs)
                for (const QString &cf : p.second)
                    allManagedFilenames.insert(cf);

        const QString cleanModsRoot = modsRootForRescue;

        QStringList synth;
        for (const QString &p : lcDataPaths) {
            const QString clean = QDir::cleanPath(p);
            if (existingDataPaths.contains(clean)) continue;
            if (!cleanModsRoot.isEmpty() &&
                (clean == cleanModsRoot ||
                 clean.startsWith(cleanModsRoot + "/")))
                continue;
            synth << QStringLiteral("data=\"") + p + QStringLiteral("\"");
        }
        for (const QString &cf : lcContentFiles) {
            if (existingContent.contains(cf)) continue;
            if (allManagedFilenames.contains(cf)) continue;
            synth << QStringLiteral("content=") + cf;
        }

        if (!synth.isEmpty())
            existing = synth.join('\n') + '\n' + existing;
    }

    // Build providedPlugins, then drop content= lines no data= dir provides,
    // else OpenMW aborts: "Failed loading X.esp: the content file does not exist".
    // providedPlugins: any installed mod we manage, ticked or not, so an
    // unticked mod keeps its plugins' places in the load order and gets them
    // back when it is ticked again. enabledProvided is the subset the game is
    // actually allowed to load; a content= line only the unticked half
    // provides is dropped below, quietly - it is not an orphan, it is off.
    QSet<QString> providedPlugins;
    QSet<QString> enabledProvided;
    for (const auto &cm : out.mods) {
        for (const auto &p : cm.pluginDirs)
            for (const QString &cf : p.second) {
                providedPlugins.insert(cf);
                if (cm.enabled) enabledProvided.insert(cf);
            }
    }
    auto isOrphanedManagedPath = [&](const QString &rawPath) -> bool {
        if (modsRootForRescue.isEmpty()) return false;
        const QString p = QDir::cleanPath(rawPath);
        if (p != modsRootForRescue
            && !p.startsWith(modsRootForRescue + "/")) return false;
        if (rescuedManagedPaths.contains(p)) return false;
        // Ours and unticked: an external data= line for it is stale by the
        // user's own decision, so it goes with the rest of the mod.
        for (const QString &mp : in.disabledModPaths)
            if (p == mp || p.startsWith(mp + "/")) return true;
        for (const QString &mp : in.managedModPaths)
            if (p == mp || p.startsWith(mp + "/")) return false;
        // Nothing in this list claims it, but the folder is still there with
        // plugins in it, so it is a mod the user kept on disk rather than a
        // stale line. The rescue above says the same thing about lines inside
        // BEGIN/END; saying it here too is what makes a sync idempotent.
        //
        // Without this the rescue is a one-shot net: pass one moves the line
        // out to the preamble, pass two no longer sees it inside the managed
        // section, calls it an orphan and scrubs it for real, taking its
        // content= line with it. Two saves in one session were enough to
        // empty a 409-mod openmw.cfg.
        if (folderStillHoldsPlugins(rawPath)) return false;
        return true;
    };
    {
        bool inManaged = false;
        for (QString line : existing.split('\n')) {
            if (line.endsWith('\r')) line.chop(1);
            if (line == kBegin) { inManaged = true;  continue; }
            if (line == kEnd)   { inManaged = false; continue; }
            if (inManaged)        continue;
            if (!line.startsWith(QStringLiteral("data="))) continue;
            QString path = line.mid(5);
            if (path.size() >= 2 && path.startsWith('"') && path.endsWith('"'))
                path = path.mid(1, path.size() - 2);
            if (isOrphanedManagedPath(path)) continue;
            QDir d(path);
            if (!d.exists()) continue;
            QStringList filters;
            for (const QString &ext : contentExts) filters << "*" + ext;
            for (const QString &f : d.entryList(filters, QDir::Files)) {
                providedPlugins.insert(f);
                // This data= line survives the scrub, so whatever it holds is
                // loadable: a rescued folder whose row is gone, the game's own
                // Data Files, anything the user added by hand.
                enabledProvided.insert(f);
            }
        }
    }

    // Master satisfaction. A plugin missing a master crashes OpenMW with
    // "File X asks for parent file Y, but it is not available or has been
    // loaded in the wrong order" - same for content= and groundcover=.
    // Detected by openmw::findUnsatisfiedMasters.
    {
        static const QSet<QString> baseMasters = {
            "morrowind.esm", "tribunal.esm", "bloodmoon.esm"
        };
        QList<openmw::PluginRef> candidates;
        QSet<QString>            availableLower;
        for (const QString &cf : providedPlugins) availableLower.insert(cf.toLower());
        for (const QString &bm : baseMasters)     availableLower.insert(bm);

        for (const auto &cm : out.mods) {
            if (!cm.enabled || !cm.installed) continue;
            for (const auto &p : cm.pluginDirs)
                for (const QString &cf : p.second) {
                    if (cm.suppressedPlugins.contains(cf)) continue;
                    candidates.append({cf, QDir(p.first).filePath(cf)});
                }
        }

        const QSet<QString> unsatisfied =
            openmw::findUnsatisfiedMasters(candidates, availableLower, in.mastersOf);

        if (!unsatisfied.isEmpty()) {
            for (auto &cm : out.mods) {
                QSet<QString> hits;
                for (const auto &p : cm.pluginDirs)
                    for (const QString &cf : p.second)
                        if (unsatisfied.contains(cf)) hits.insert(cf);
                if (hits.isEmpty()) continue;
                cm.groundcoverFiles  -= hits;
                cm.suppressedPlugins += hits;
            }
        }
    }

    // Scrub: build scrubbedExisting + droppedOrphans count. groundcover= lines
    // for unprovided plugins drop too; groundcover stays out of the load order.
    QSet<QString> groundcoverPlugins;
    QSet<QString> suppressedFromLoadOrder;
    for (const auto &cm : out.mods) {
        for (const QString &gf : cm.groundcoverFiles)
            groundcoverPlugins.insert(gf);
        for (const QString &sp : cm.suppressedPlugins)
            suppressedFromLoadOrder.insert(sp);
    }

    // A content= line names a provided plugin in any case: a launcher may
    // write a name back in its own. Matched case-sensitively, a recased line
    // was counted as an orphan and the status bar said so.
    QSet<QString> providedFolded;
    for (const QString &cf : std::as_const(providedPlugins))
        providedFolded.insert(cf.toLower());
    QSet<QString> enabledFolded;
    for (const QString &cf : std::as_const(enabledProvided))
        enabledFolded.insert(cf.toLower());

    QStringList scrubbedLines;
    for (QString line : existing.split('\n')) {
        QString probe = line;
        if (probe.endsWith('\r')) probe.chop(1);
        if (probe.startsWith(QStringLiteral("data="))) {
            QString path = probe.mid(5);
            if (path.size() >= 2 && path.startsWith('"') && path.endsWith('"'))
                path = path.mid(1, path.size() - 2);
            if (isOrphanedManagedPath(path)) continue;
        }
        if (probe.startsWith(QStringLiteral("content="))) {
            const QString cf = probe.mid(8).toLower();
            if (!providedFolded.contains(cf)) {
                ++out.droppedOrphans;
                continue;
            }
            // Ours, but its mod is unticked: the data= line is going too, and
            // a content= without one makes OpenMW refuse to start.
            if (!enabledFolded.contains(cf)) continue;
        }
        if (probe.startsWith(QStringLiteral("groundcover="))) {
            if (!providedFolded.contains(probe.mid(12).toLower())) continue;
        }
        scrubbedLines << line;
    }
    out.scrubbedExisting = scrubbedLines.join('\n');

    // Effective load order: drop unprovided plugins, groundcover (loaded
    // separately) and suppressed (missing masters). The order kept keeps the
    // suppressed ones where they were: renderOpenMWConfig only emits plugins it
    // finds available, and a suppressed plugin never is, so keeping its place
    // cannot put it back in the game - it only lets it return to that place
    // once its master does.
    out.effectiveLoadOrder.reserve(in.loadOrder.size());
    out.persistLoadOrder.reserve(in.loadOrder.size());
    for (const QString &cf : in.loadOrder) {
        if (!providedPlugins.contains(cf) || groundcoverPlugins.contains(cf))
            continue;
        out.persistLoadOrder << cf;
        if (!suppressedFromLoadOrder.contains(cf))
            out.effectiveLoadOrder << cf;
    }
    out.suppressedPlugins = suppressedFromLoadOrder;

    return out;
}

namespace {

// .esm first, then the rest, each group case-insensitive alphabetical.
// Deterministic so reruns produce identical cfg bytes.
QStringList pluginOrderWithinMod(QStringList files)
{
    std::sort(files.begin(), files.end(),
              [](const QString &a, const QString &b) {
        bool ae = a.endsWith(".esm", Qt::CaseInsensitive);
        bool be = b.endsWith(".esm", Qt::CaseInsensitive);
        if (ae != be) return ae;
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    return files;
}

} // namespace

QString renderOpenMWConfig(const QList<ConfigMod> &mods,
                           const QStringList   &loadOrder,
                           const QString       &existingCfg)
{
    const QString &BEGIN = kManagedBegin;
    const QString &END   = kManagedEnd;

    // Pass 1: build lists from the mod list. Each mod emits every plugin-bearing
    // subdir as a data= path; filenames collected in modlist order since OpenMW
    // loads content= in file order, so reordering mods reorders content=.
    //   availableContentOrdered  content from enabled+installed mods, modlist
    //                            order, deduped.
    //   allManagedContent        every content file in ANY installed mod (enabled
    //                            or not); Pass 3 uses it to tell ours from
    //                            base-game/external.
    //
    // Every set below holds names folded to lower case: OpenMW matches content
    // files without regard to case, so "logs on Fire.esp" and "Logs on
    // Fire.esp" in two data dirs are one plugin to it, the later dir's copy -
    // and listed twice, it loads twice (Logs on Fire's Apel's patch folder
    // ships exactly that pair). Output keeps the first spelling met: the load
    // order's, else the folder's.
    QStringList   dataLines;
    QStringList   availableContentOrdered;
    QSet<QString> availableSeen;
    QSet<QString> allManagedContent;
    QStringList   groundcoverOrdered;
    QSet<QString> groundcoverSeen;
    QSet<QString> allManagedGroundcover;
    QSet<QString> allSuppressed;
    auto folded = [](const QString &name) { return name.toLower(); };
    // Mod BSAs in modlist order, deduped. Emitted in the managed section as
    // fallback-archive=<basename> so OpenMW resolves meshes/textures the mod's
    // plugins reference. allManagedArchives = every BSA we'll emit, so Pass 2 can
    // drop duplicate pre-existing fallback-archive= lines.
    QStringList   archiveOrdered;
    QSet<QString> archiveSeen;
    QSet<QString> allManagedArchives;

    for (const ConfigMod &m : mods) {
        if (!m.installed) continue;

        for (const auto &p : m.pluginDirs)
            for (const QString &cf : p.second) {
                if (m.suppressedPlugins.contains(cf)) {
                    allSuppressed.insert(folded(cf));
                    continue;
                }
                if (m.groundcoverFiles.contains(cf))
                    allManagedGroundcover.insert(folded(cf));
                else
                    allManagedContent.insert(folded(cf));
            }

        // Record BSAs for every installed mod, enabled or not, so Pass 2 drops
        // a stale preamble fallback-archive= when a mod is unticked. This used
        // to sit below the gate, where a disabled mod never reached it, and its
        // packed textures kept loading (GitHub issue #2).
        for (const QString &b : m.bsaFiles) allManagedArchives.insert(b);

        if (!m.enabled) continue;

        if (!m.pluginDirs.isEmpty()) {
            for (const auto &p : m.pluginDirs) {
                dataLines << "data=\"" + p.first + "\"";
                for (const QString &cf : pluginOrderWithinMod(p.second)) {
                    if (m.suppressedPlugins.contains(cf))
                        continue;    // excluded from everything
                    if (m.groundcoverFiles.contains(cf)) {
                        if (!groundcoverSeen.contains(folded(cf))) {
                            groundcoverSeen.insert(folded(cf));
                            groundcoverOrdered << cf;
                        }
                    } else {
                        if (!availableSeen.contains(folded(cf))) {
                            availableSeen.insert(folded(cf));
                            availableContentOrdered << cf;
                        }
                    }
                }
            }
        } else {
            // Pure resource mod (menu replacer, retexture, sound pack): no
            // plugins, but still needs a data= entry for its assets.
            for (const QString &r : m.resourceRoots)
                dataLines << "data=\"" + r + "\"";
        }

        // Emitted for enabled mods only, like content=; recorded above.
        for (const QString &b : m.bsaFiles) {
            if (archiveSeen.contains(b)) continue;
            archiveSeen.insert(b);
            archiveOrdered << b;
        }
    }

    // Pass 2: parse existing cfg.
    //   preamble          non-data=/content= lines outside managed section
    //                     (settings, fallback=, etc.)
    //   allPrevContent    all content= filenames from the whole file in
    //                     encounter order (managed + launcher writes like
    //                     Morrowind.esm, Tribunal.esm)
    //   externalDataLines data= lines outside the managed section (base-game etc.)
    // Managed-section data= lines are dropped and rebuilt from the modlist above.
    QStringList   preamble;
    QStringList   allPrevContent;
    QSet<QString> prevContentSeen;
    QStringList   externalDataLines;

    if (!existingCfg.isEmpty()) {
        const QStringList lines = existingCfg.split('\n');
        bool inManaged = false;
        for (int i = 0; i < lines.size(); ++i) {
            QString line = lines.at(i);
            if (line.endsWith('\r')) line.chop(1);   // tolerate CRLF

            // split() on the trailing "\n" leaves an empty tail; skip it so the
            // preamble gets no phantom blank line at the end.
            if (i == lines.size() - 1 && line.isEmpty()) continue;

            if (line == BEGIN) { inManaged = true;  continue; }
            if (line == END)   { inManaged = false; continue; }

            if (line.startsWith(QStringLiteral("content="))) {
                QString fname = line.mid(8);
                if (!prevContentSeen.contains(folded(fname))) {
                    allPrevContent << fname;
                    prevContentSeen.insert(folded(fname));
                }
            } else if (line.startsWith(QStringLiteral("groundcover="))) {
                // Managed groundcover= is rebuilt; keep external ones in the
                // preamble, but only if not also a managed entry. The Launcher
                // sometimes promotes managed groundcover= into the preamble;
                // emitting twice loads the plugin twice and shifts content-file
                // indices under the savegame (grass renders as marker_error).
                if (!inManaged) {
                    const QString cf = folded(line.mid(12));
                    if (!allManagedGroundcover.contains(cf)
                     && !allManagedContent.contains(cf))
                        preamble << line;
                }
            } else if (!inManaged && line.startsWith(QStringLiteral("data="))) {
                externalDataLines << line;
            } else if (!inManaged
                    && line.startsWith(QStringLiteral("fallback-archive="))) {
                // Drop preamble fallback-archive= whose basename Pass 4 re-emits,
                // else an installed mod's BSA that used to sit in the preamble
                // (user-added before we managed it, or migrated) duplicates.
                // Vanilla BSAs are never in allManagedArchives so they survive.
                const QString name = line.mid(QStringLiteral("fallback-archive=").size());
                if (!allManagedArchives.contains(name))
                    preamble << line;
            } else if (!inManaged) {
                preamble << line;
            }
            // Inside managed section: data= and fallback-archive= discarded,
            // rebuilt above.
        }
    }

    // Pass 3: merge content order.
    //   A. Prior content not in allManagedContent = base-game/external; keep at
    //      its prior position.
    //   B. Managed content from an enabled+installed mod: loadOrder order, then
    //      modlist order for anything loadOrder hasn't seen.
    //   C. Managed content from a now-disabled mod: dropped.
    QStringList   contentOrder;
    QSet<QString> seen;

    // Phase A: external plugins in prior encounter order.
    for (const QString &cf : allPrevContent) {
        const QString key = folded(cf);
        if (allManagedContent.contains(key))     continue;
        if (allManagedGroundcover.contains(key))  continue;
        if (allSuppressed.contains(key))          continue;
        if (seen.contains(key))                   continue;
        contentOrder << cf;
        seen.insert(key);
    }

    // Phase B: managed plugins in loadOrder order.
    for (const QString &cf : loadOrder) {
        if (!availableSeen.contains(folded(cf))) continue;
        if (seen.contains(folded(cf)))            continue;
        contentOrder << cf;
        seen.insert(folded(cf));
    }
    // Phase B fallback: anything loadOrder missed (shouldn't happen once
    // reconcileLoadOrder ran) in modlist order. A case variant of a plugin
    // already listed is that plugin, not one loadOrder missed.
    for (const QString &cf : availableContentOrdered) {
        if (seen.contains(folded(cf))) continue;
        contentOrder << cf;
        seen.insert(folded(cf));
    }

    // Pass 4: assemble output.
    //   preamble           settings, fallbacks
    //   externalDataLines  base-game data= paths (outside managed section so the
    //                      launcher still sees them where expected)
    //   BEGIN
    //   dataLines          managed mod data= paths
    //   content=           base-game + managed, Pass 3 order
    //   END
    QString out;
    for (const QString &line : preamble)          out += line + "\n";
    for (const QString &line : externalDataLines) out += line + "\n";
    out += BEGIN + "\n";
    for (const QString &dl  : dataLines)          out += dl   + "\n";
    // fallback-archive= before content= so the archive is registered before
    // OpenMW resolves plugin references. Mod BSAs come after vanilla ones in the
    // preamble, so loose mod files in data= dirs still win over BSA-packed copies
    // (OpenMW loose-file priority).
    for (const QString &b   : archiveOrdered)     out += "fallback-archive=" + b + "\n";
    for (const QString &cf  : contentOrder)       out += "content=" + cf + "\n";
    for (const QString &cf  : groundcoverOrdered) out += "groundcover=" + cf + "\n";
    out += END + "\n";
    return out;
}

namespace {

// The [Profiles] section of launcher.cfg: the CR-stripped lines, the
// section's range, and the active profile's timestamp key, which prefixes
// that profile's data=/content= lines. One walk for the renderer and the two
// readers below, which used to carry a copy each.
struct LauncherProfiles {
    QStringList lines;
    int         start = -1;   // index of "[Profiles]"; -1 when absent
    int         end   = 0;    // index of the next section header, or lines.size()
    QString     ts;           // currentprofile= value; empty when absent
};

LauncherProfiles launcherProfiles(const QString &in)
{
    LauncherProfiles lp;
    lp.lines = in.split('\n');
    for (QString &l : lp.lines) if (l.endsWith('\r')) l.chop(1);
    lp.end = lp.lines.size();
    for (int i = 0; i < lp.lines.size(); ++i) {
        const QString &l = lp.lines.at(i);
        if (!l.startsWith('[') || !l.endsWith(']')) continue;
        if (l == QStringLiteral("[Profiles]")) {
            lp.start = i;
        } else if (lp.start >= 0) {
            lp.end = i;
            break;
        }
    }
    if (lp.start < 0) return lp;
    static const QString kKey = QStringLiteral("currentprofile=");
    for (int i = lp.start + 1; i < lp.end; ++i) {
        if (lp.lines.at(i).startsWith(kKey)) {
            lp.ts = lp.lines.at(i).mid(kKey.size());
            break;
        }
    }
    return lp;
}

} // namespace

QString renderLauncherCfg(const QString     &in,
                          const QStringList &dataPaths,
                          const QStringList &contentFiles)
{
    // Fresh install / launcher never run - leave it; the openmw.cfg path handles it.
    if (in.isEmpty()) return {};

    // launcher.cfg is QSettings INI, but QSettings drops comments, reorders keys
    // and mangles quoting (corrupted real 9k-line files). So rewrite line-based,
    // touching only the current profile's data=/content= block.
    const bool crlf = in.contains(QStringLiteral("\r\n"));
    const QString nl = crlf ? QStringLiteral("\r\n") : QStringLiteral("\n");

    // CR is normalised in the walk; the final-"\n" blank is not re-emitted.
    const LauncherProfiles lp = launcherProfiles(in);
    if (lp.start < 0)    return {};     // no [Profiles], nothing to do
    if (lp.ts.isEmpty()) return {};     // no active profile - no-op
    const QStringList &lines = lp.lines;
    const int profStart = lp.start;
    const int profEnd   = lp.end;
    const QString &ts   = lp.ts;

    const QString prefix    = ts + QStringLiteral("/");
    const QString dataKey   = prefix + QStringLiteral("data=");
    const QString contentKey = prefix + QStringLiteral("content=");

    // Walk [Profiles], drop existing data=/content= for the current profile and
    // record where the rebuilt block lands. Insertion point = right after the
    // last surviving <ts>/... line, so the block stays contiguous with the
    // profile's other keys and doesn't slice into a neighbouring profile.
    QStringList kept;
    int insertAfter          = -1;
    int currentProfileLineIx = -1;
    for (int i = profStart + 1; i < profEnd; ++i) {
        const QString &l = lines.at(i);
        if (l.startsWith(dataKey) || l.startsWith(contentKey)) continue;
        kept << l;
        const int ix = kept.size() - 1;
        if (l.startsWith(QStringLiteral("currentprofile=")))
            currentProfileLineIx = ix;
        if (l.startsWith(prefix)) insertAfter = ix;
    }
    // No other <ts>/ line survived: park the block right after currentprofile=.
    // (If currentprofile= isn't there we already returned above.)
    if (insertAfter < 0) insertAfter = currentProfileLineIx;

    QStringList block;
    block.reserve(dataPaths.size() + contentFiles.size());
    // launcher.cfg stores paths UNQUOTED even with spaces (verified against a
    // live file). Quoting makes the launcher treat the quotes as literal path
    // characters.
    for (const QString &p : dataPaths)    block << prefix + QStringLiteral("data=")    + p;
    for (const QString &c : contentFiles) block << prefix + QStringLiteral("content=") + c;

    QStringList newProfiles;
    newProfiles.reserve(kept.size() + block.size());
    for (int i = 0; i < kept.size(); ++i) {
        newProfiles << kept.at(i);
        if (i == insertAfter)
            for (const QString &b : block) newProfiles << b;
    }

    QStringList outLines;
    outLines.reserve(lines.size() + block.size());
    for (int i = 0; i <= profStart; ++i) outLines << lines.at(i);
    outLines += newProfiles;
    for (int i = profEnd; i < lines.size(); ++i) outLines << lines.at(i);

    return outLines.join(nl);
}

QStringList readLauncherCfgContentOrder(const QString &in)
{
    if (in.isEmpty()) return {};

    // The active profile's <ts>/content= lines in encounter order; data= and
    // fallback-archive= ignored here.
    const LauncherProfiles lp = launcherProfiles(in);
    if (lp.start < 0 || lp.ts.isEmpty()) return {};
    const QStringList &lines = lp.lines;
    const int profStart = lp.start;
    const int profEnd   = lp.end;
    const QString &ts   = lp.ts;

    const QString contentKey = ts + QStringLiteral("/content=");
    QStringList out;
    for (int i = profStart + 1; i < profEnd; ++i) {
        const QString &l = lines.at(i);
        if (l.startsWith(contentKey))
            out << l.mid(contentKey.size());
    }
    return out;
}

QStringList readLauncherCfgDataPaths(const QString &in)
{
    if (in.isEmpty()) return {};

    // The active profile's <ts>/data= lines in encounter order. Returned
    // unquoted (the launcher writes them unquoted; quoting mangles paths with
    // spaces).
    const LauncherProfiles lp = launcherProfiles(in);
    if (lp.start < 0 || lp.ts.isEmpty()) return {};
    const QStringList &lines = lp.lines;
    const int profStart = lp.start;
    const int profEnd   = lp.end;
    const QString &ts   = lp.ts;

    const QString dataKey = ts + QStringLiteral("/data=");
    QStringList out;
    for (int i = profStart + 1; i < profEnd; ++i) {
        const QString &l = lines.at(i);
        if (!l.startsWith(dataKey)) continue;
        QString p = l.mid(dataKey.size());
        // Tolerate quotes in case a future Launcher starts wrapping paths.
        if (p.size() >= 2 && p.startsWith('"') && p.endsWith('"'))
            p = p.mid(1, p.size() - 2);
        out << p;
    }
    return out;
}

// -- Importer parser ----------------------------------------------------
//
// openmw.cfg is one entry per line, key=value, with `# ` comments and the
// launcher's habit of quoting data= paths with spaces. Import keeps only three
// keys; everything else (fallback=, script-blacklist=, replace=, ...) dropped.

ImportEntries parseConfigEntries(const QString &cfgText)
{
    ImportEntries out;
    if (cfgText.isEmpty()) return out;

    auto stripQuotes = [](QString v) {
        v = v.trimmed();
        if (v.size() >= 2 && v.startsWith('"') && v.endsWith('"'))
            v = v.mid(1, v.size() - 2);
        return v;
    };

    const QStringList lines = cfgText.split('\n');
    for (const QString &raw : lines) {
        QString line = raw;
        // Tolerate Windows endings + trailing whitespace from hand-edits.
        if (line.endsWith('\r')) line.chop(1);
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith('#')) continue;

        // Match on the trimmed form but keep the value verbatim (only stripping
        // quotes) so trailing whitespace inside a path survives.
        if (trimmed.startsWith(QStringLiteral("data="))) {
            out.dataPaths << stripQuotes(trimmed.mid(5));
        } else if (trimmed.startsWith(QStringLiteral("content="))) {
            out.contentFiles << stripQuotes(trimmed.mid(8));
        } else if (trimmed.startsWith(QStringLiteral("groundcover="))) {
            out.groundcoverFiles << stripQuotes(trimmed.mid(12));
        }
    }
    return out;
}

QStringList externalDataPaths(const QString &cfgText)
{
    QStringList out;
    bool inManaged = false;
    for (QString line : cfgText.split(QLatin1Char('\n'))) {
        if (line.endsWith(QLatin1Char('\r'))) line.chop(1);
        if (line == kManagedBegin)        { inManaged = true;  continue; }
        if (line.startsWith(kManagedEnd)) { inManaged = false; continue; }
        if (inManaged) continue;
        if (!line.startsWith(QStringLiteral("data="))) continue;
        QString path = line.mid(5);
        if (path.size() >= 2 && path.startsWith(QLatin1Char('"'))
                             && path.endsWith(QLatin1Char('"')))
            path = path.mid(1, path.size() - 2);
        out.append(path);
    }
    return out;
}

bool looksLikeVanillaDataFolder(const QString &dirPath)
{
    if (dirPath.isEmpty()) return false;
    QDir d(dirPath);
    if (!d.exists()) return false;
    // Conservative: require Morrowind.esm AND at least one official expansion.
    // A modlist might carry Morrowind.esm in some standalone folder (ESM
    // replacer) but won't ship Tribunal/Bloodmoon masters alongside it; without
    // the AND we'd risk skipping a mod the user actually wants.
    const bool hasMorrowind = QFileInfo(d.filePath("Morrowind.esm")).exists();
    if (!hasMorrowind) return false;
    const bool hasExpansion = QFileInfo(d.filePath("Tribunal.esm")).exists()
                           || QFileInfo(d.filePath("Bloodmoon.esm")).exists();
    return hasExpansion;
}

namespace {

const QLatin1String kGroundcoverHeader("[Groundcover]");
const QLatin1String kEnabledLine("enabled = true");

bool isSectionHeader(const QString &trimmed)
{
    return trimmed.startsWith(QLatin1Char('[')) && trimmed.endsWith(QLatin1Char(']'));
}

// The key of a `key = value` line, or empty for a comment, a header or
// anything without an '='. `trimmed` has no surrounding blanks.
QString settingKey(const QString &trimmed)
{
    if (trimmed.startsWith(QLatin1Char('#'))) return {};
    const qsizetype eq = trimmed.indexOf(QLatin1Char('='));
    return eq < 0 ? QString() : trimmed.left(eq).trimmed();
}

} // namespace

bool groundcoverEnabled(const QString &settingsText)
{
    bool inSection = false;
    bool enabled   = false;
    for (const QString &raw : settingsText.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed(); // the '\r' of a CRLF file too
        if (isSectionHeader(line)) {
            inSection = line == kGroundcoverHeader;
            continue;
        }
        if (!inSection || settingKey(line) != QLatin1String("enabled")) continue;
        enabled = line.mid(line.indexOf(QLatin1Char('=')) + 1)
                      .trimmed()
                      .compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
    }
    return enabled;
}

QString withGroundcoverEnabled(const QString &settingsText)
{
    const bool    crlf = settingsText.contains(QLatin1String("\r\n"));
    const QString eol  = crlf ? QStringLiteral("\r\n") : QStringLiteral("\n");
    // Split on '\n' only, so each line keeps its own '\r'.
    QStringList lines     = settingsText.split(QLatin1Char('\n'));
    qsizetype   header    = -1;
    bool        inSection = false;
    bool        rewritten = false;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (isSectionHeader(line)) {
            inSection = line == kGroundcoverHeader;
            if (inSection && header < 0) header = i;
            continue;
        }
        if (!inSection || settingKey(line) != QLatin1String("enabled")) continue;
        const bool cr = lines.at(i).endsWith(QLatin1Char('\r'));
        lines[i]      = kEnabledLine + (cr ? QStringLiteral("\r") : QString());
        rewritten     = true;
    }
    if (rewritten) return lines.join(QLatin1Char('\n'));
    if (header >= 0) {
        lines.insert(header + 1,
                     kEnabledLine + (crlf ? QStringLiteral("\r") : QString()));
        return lines.join(QLatin1Char('\n'));
    }

    // No section yet: a new one at the end, after a blank line as OpenMW
    // separates its own.
    QString out = settingsText;
    if (!out.isEmpty()) {
        if (!out.endsWith(QLatin1Char('\n'))) out += eol;
        out += eol;
    }
    return out + kGroundcoverHeader + eol + kEnabledLine + eol;
}

} // namespace openmw
