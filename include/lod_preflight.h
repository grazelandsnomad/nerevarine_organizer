#pragma once

// lod_preflight - what has to be true before TexGen and DynDOLOD are worth
// starting, read off the list and the game folder.
//
// The run of 2026-12-16 found each of these the slow way: DynDOLOD stopped
// eleven minutes in on deleted references in four official masters, the
// generation reads the game's Data/ (so a stale deploy means LOD for the
// wrong list), and the DynDOLOD DLL NG scripts have to win over the ones
// DynDOLOD Resources ships, or the game runs the old scripts. Every check
// here is something DynDOLOD or its manual would have said afterwards.
//
// The two DynDOLOD mods are known by CONTENT, not by name: Resources by its
// Meshes/DynDOLOD/lod folder (or its DynDOLOD/*.patch files), DLL NG by
// SKSE/Plugins/DynDOLOD.DLL. Names vary with language, version and the
// installer's folder choice; the files do not.
//
// kid_check's shape: gather() reads the disk, path-explicit, no settings;
// scanMasters() is the slow half (the official masters are 110 MB) and runs
// off the UI thread; evaluate() is pure over the Facts. The wording lives
// with the flow (lod_flow.cpp), so every T("...") stays a literal.

#include "plugin_deleted.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

namespace lod_preflight {

// One installed mod row, in persisted (load) order.
struct RowInput {
    QString label;
    QString modPath;
    bool    enabled = false;
};

// The same row with what its folder holds.
struct ModProbe {
    QString     label;
    QString     modPath;
    bool        enabled   = false;
    bool        dllNg     = false; // SKSE/Plugins/DynDOLOD.DLL
    bool        resources = false; // Meshes/DynDOLOD/lod, or DynDOLOD/*.patch
    QStringList shesonScripts;     // "scripts/sheson_dyndolod_*.pex", lower-cased
};

struct DeletedRefs {
    QString        plugin;    // file name as the game spells it
    int            count = 0; // deleted exterior overrides - what DynDOLOD stops on
    QList<quint32> sample;    // the first few of them, raw FormIDs
    int            totalDeleted = 0; // deleted references of any kind, for the report
};

struct Facts {
    QString toolDir;
    bool    texGenExe   = false;
    bool    dyndolodExe = false;
    // The folder found rather than set (tool_locate.h): the report's
    // evidence sentence, worded by the flow. Or, when none was set and none
    // was firm: the folders that looked like it, best first, for the finding
    // and as the picker's start.
    bool               toolDirDetected = false;
    QString            toolDirEvidence;
    QStringList        toolDirCandidates;
    QList<ModProbe>    mods;           // persisted order
    QSet<QString>      activePlugins;  // lower-cased file names
    QList<DeletedRefs> deleted;        // only plugins with deleted references
    QStringList        scannedMasters; // what was read
    QStringList        absentMasters;  // what was asked for and is not in Data/
    bool               everDeployed = false;
    bool               deployStale  = false;
    bool               gameRunning  = false;
};

enum class Kind {
    ToolFolderMissing,
    TexGenMissing,
    DynDOLODMissing,
    ResourcesMissing,
    ResourcesDisabled,
    DllNgScriptsLose,
    TreeOverhaulsClash,
    DeletedReferences,
    NeverDeployed,
    DeployStale,
    GameRunning,
};
enum class Severity { Blocker, Warning };
// What the flow can do about it, with the row(s) named by path.
enum class Fix { None, EnableRow, MoveRowBelow, Deploy, QuickAutoClean, PickToolFolder };

struct Finding {
    Kind        kind;
    Severity    severity = Severity::Blocker;
    Fix         fix      = Fix::None;
    QString     subject;     // a mod's label, a plugin, the tool folder
    QString     subjectPath; // the row's modPath, when a row
    QString     target;      // MoveRowBelow / TreeOverhaulsClash: the other side
    QString     targetPath;
    QStringList detail; // lines under the headline
};

struct Findings {
    QList<Finding>     items;
    [[nodiscard]] bool blocked() const;
    [[nodiscard]] bool empty() const { return items.isEmpty(); }
    // The first finding with a fix, blockers before warnings.
    [[nodiscard]] const Finding *firstFixable() const;
};

// The disk half: two listings per mod and two stats in the tool folder.
// Pure over its inputs, so the flow runs it on the worker.
// `modsDir` is for the deploy root of a mod that keeps its files under a
// Data/ wrapper (install_layout::deployRoot).
Facts gather(const QString &toolDir, const QString &modsDir, const QList<RowInput> &rows,
             const QSet<QString> &activePlugins, bool everDeployed, bool deployStale,
             bool gameRunning);

// The slow half: plugin_deleted::scan over each of `names` present in
// `dataDir`, judging against the game's `baseMaster` (tool_presets::baseMaster),
// with `progress(done, total)` for an overlay. Only plugins with
// the deletions DynDOLOD stops on come back (plugin_deleted.h says which);
// `scanned` and `absent` say what was looked at.
struct Scan {
    QList<DeletedRefs> dirty;
    QStringList        scanned;
    QStringList        absent;
};
Scan scanMasters(const QString &dataDir, const QStringList &names,
                 const QString                       &baseMaster,
                 const std::function<void(int, int)> &progress = {});

// The Creation Club plugins the game's .ccc names that are present in Data/.
QStringList creationClubMasters(const QString &gameRoot, const QString &dataDir);

// What an earlier TexGen/DynDOLOD generation leaves in `dataDir`, as
// Data-relative '/'-separated paths in the spelling found on disk.
//
// TexGen stops on its own earlier output ("Found stitched object LOD textures
// from earlier TexGen generation installed in game folder", 2026-12-18), and
// DynDOLOD will not regenerate over its own plugins, so the wizard has to know
// what is still there after it has taken its output rows back out. Only marks
// that a generation writes: `TexGen_<tag>.ini` and `version.ini` in the LOD
// texture folder, the stitched `DynDOLOD_<worldspace>.dds` atlases, and the
// three output plugins. Not the tree billboards (`textures/terrain/lodgen`,
// `textures/DynDOLOD/lod/trees`) - mods ship those and no tool stops on them.
//
// Mods ship stitched atlases too (Beyond Skyrim: Bruma ships one for its
// worldspace), so a hit is not by itself a leftover: the caller tells the two
// apart by asking the deploy manifest who owns the path.
QStringList generatedLodFiles(const QString &dataDir, const QString &gameTag);

// Pure. Findings in the order the report shows them: tool, the two DynDOLOD
// mods, tree overhauls, deleted references, deploy state, the game.
Findings evaluate(const Facts &facts);

// Full tree overhauls that cannot both be active, lower-cased plugin names.
const QList<QPair<QString, QString>> &exclusiveTreePairs();

} // namespace lod_preflight
