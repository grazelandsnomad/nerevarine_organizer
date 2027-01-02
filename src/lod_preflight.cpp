#include "lod_preflight.h"

#include "caseless_fs.h"
#include "install_layout.h"
#include "plugin_deleted.h"
#include "save_check.h"
#include "tool_presets.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <functional>

namespace lod_preflight {

namespace {

ModProbe probe(const RowInput &row, const QString &modsDir)
{
    ModProbe m;
    m.label            = row.label;
    m.modPath          = row.modPath;
    m.enabled          = row.enabled;
    const QString root = install_layout::deployRoot(row.modPath, modsDir);
    if (root.isEmpty() || !QFileInfo(root).isDir()) return m;

    // A mod that keeps its files under a Data/ (or "Data Files") wrapper is
    // deployed from inside it, so it is read from inside it too.
    QStringList roots{root};
    for (const char *wrapper : {"Data", "Data Files"}) {
        const QString inner = caseless::resolve(root, QLatin1String(wrapper));
        if (!inner.isEmpty() && QFileInfo(inner).isDir()) roots << inner;
    }
    for (const QString &r : roots) {
        m.dllNg =
            m.dllNg || caseless::exists(r, QStringLiteral("SKSE/Plugins/DynDOLOD.DLL"));
        m.resources =
            m.resources || caseless::exists(r, QStringLiteral("Meshes/DynDOLOD/lod")) ||
            !caseless::files(r, QStringLiteral("DynDOLOD"), QStringLiteral("*.patch"))
                 .isEmpty();
        for (const QString &f : caseless::files(
                 r, QStringLiteral("Scripts"), QStringLiteral("SHESON_DynDOLOD_*.pex"))) {
            const QString rel = QStringLiteral("scripts/") + f.toLower();
            if (!m.shesonScripts.contains(rel)) m.shesonScripts << rel;
        }
    }
    m.shesonScripts.sort();
    return m;
}

} // namespace

bool Findings::blocked() const
{
    for (const Finding &f : items)
        if (f.severity == Severity::Blocker) return true;
    return false;
}

const Finding *Findings::firstFixable() const
{
    for (const Finding &f : items)
        if (f.severity == Severity::Blocker && f.fix != Fix::None) return &f;
    for (const Finding &f : items)
        if (f.fix != Fix::None) return &f;
    return nullptr;
}

Facts gather(const QString &toolDir, const QString &modsDir, const QList<RowInput> &rows,
             const QSet<QString> &activePlugins, bool everDeployed, bool deployStale,
             bool gameRunning)
{
    Facts f;
    f.toolDir = toolDir;
    if (!toolDir.isEmpty()) {
        const tool_presets::Preset *texgen =
            tool_presets::find(tool_presets::Kind::TexGen);
        const tool_presets::Preset *dyn =
            tool_presets::find(tool_presets::Kind::DynDOLOD);
        const auto has = [&](const tool_presets::Preset *p) {
            if (!p) return false;
            for (const QString &exe : p->exeCandidates)
                if (caseless::exists(toolDir, exe)) return true;
            return false;
        };
        f.texGenExe   = has(texgen);
        f.dyndolodExe = has(dyn);
    }
    for (const RowInput &row : rows) f.mods << probe(row, modsDir);
    f.activePlugins = activePlugins;
    f.everDeployed  = everDeployed;
    f.deployStale   = deployStale;
    f.gameRunning   = gameRunning;
    return f;
}

Scan scanMasters(const QString &dataDir, const QStringList &names,
                 const QString &baseMaster, const std::function<void(int, int)> &progress)
{
    Scan      s;
    const int total = int(names.size());
    int       done  = 0;
    for (const QString &name : names) {
        const QString path = caseless::resolve(dataDir, name);
        if (path.isEmpty()) {
            s.absent << name;
        } else {
            const plugin_deleted::Report r    = plugin_deleted::scan(path, baseMaster);
            const QString                file = QFileInfo(path).fileName();
            s.scanned << file;
            if (r.valid && r.dirty())
                s.dirty << DeletedRefs{file, r.halting, r.sample, r.deletedRefs};
        }
        ++done;
        if (progress) progress(done, total);
    }
    return s;
}

QStringList creationClubMasters(const QString &gameRoot, const QString &dataDir)
{
    QStringList out;
    for (const QString &p : save_check::creationClubPlugins(gameRoot))
        if (caseless::exists(dataDir, p)) out << p;
    return out;
}

QStringList generatedLodFiles(const QString &dataDir, const QString &gameTag)
{
    if (dataDir.isEmpty()) return {};
    QStringList out;
    // The LOD texture folder: TexGen's two marker files and the stitched
    // atlases. The underscore in the wildcard is what keeps DynDOLOD
    // Resources' own dyndolodtreelod.dds and holycow.dds out of it.
    const QString lodDir = QStringLiteral("textures/DynDOLOD/lod");
    const QString onDisk = caseless::resolve(dataDir, lodDir);
    if (!onDisk.isEmpty()) {
        // The folder as this disk spells it, so the paths read back the way
        // they can be removed and looked up.
        const QString spelled = QDir(dataDir).relativeFilePath(onDisk);
        QStringList   wildcards{QStringLiteral("DynDOLOD_*.dds"),
                              QStringLiteral("version.ini")};
        if (!gameTag.isEmpty())
            wildcards << QStringLiteral("TexGen_") + gameTag + QStringLiteral(".ini");
        for (const QString &w : wildcards)
            for (const QString &name : caseless::files(dataDir, lodDir, w))
                out << spelled + QLatin1Char('/') + name;
    }
    // TexGen writes its settings file into the root of its output too, so a
    // deployed generation leaves one at the root of Data/.
    if (!gameTag.isEmpty())
        for (const QString &name :
             caseless::files(dataDir, QString(),
                             QStringLiteral("TexGen_") + gameTag + QStringLiteral(".ini")))
            out << name;
    // DynDOLOD's own plugins, which it refuses to generate over.
    for (const char *p : {"DynDOLOD.esm", "DynDOLOD.esp", "Occlusion.esp"}) {
        const QString found = caseless::resolve(dataDir, QLatin1String(p));
        if (!found.isEmpty()) out << QFileInfo(found).fileName();
    }
    out.sort(Qt::CaseInsensitive);
    return out;
}

const QList<QPair<QString, QString>> &exclusiveTreePairs()
{
    static const QList<QPair<QString, QString>> pairs = {
        {QStringLiteral("ulvenwald.esp"), QStringLiteral("nature of the wild lands.esp")},
    };
    return pairs;
}

Findings evaluate(const Facts &f)
{
    Findings   out;
    const auto add = [&out](Kind kind, Severity sev, Fix fix, const QString &subject = {},
                            const QString &subjectPath = {}, const QString &target = {},
                            const QString     &targetPath = {},
                            const QStringList &detail     = {}) {
        Finding fi;
        fi.kind        = kind;
        fi.severity    = sev;
        fi.fix         = fix;
        fi.subject     = subject;
        fi.subjectPath = subjectPath;
        fi.target      = target;
        fi.targetPath  = targetPath;
        fi.detail      = detail;
        out.items << fi;
    };

    // 1. The tool itself.
    if (f.toolDir.isEmpty()) {
        // The best-looking candidate is the subject (the picker starts there),
        // all of them the detail.
        add(Kind::ToolFolderMissing, Severity::Blocker, Fix::PickToolFolder,
            f.toolDirCandidates.value(0), {}, {}, {}, f.toolDirCandidates);
    } else {
        if (!f.texGenExe)
            add(Kind::TexGenMissing, Severity::Blocker, Fix::PickToolFolder, f.toolDir);
        if (!f.dyndolodExe)
            add(Kind::DynDOLODMissing, Severity::Blocker, Fix::PickToolFolder, f.toolDir);
    }

    // 2. Resources and DLL NG. The LAST row with the marker is the one that
    // wins the files, so it is the one judged.
    const ModProbe *resources = nullptr;
    const ModProbe *dllNg     = nullptr;
    for (const ModProbe &m : f.mods) {
        if (m.resources) resources = &m;
        if (m.dllNg) dllNg = &m;
    }
    if (!resources) {
        add(Kind::ResourcesMissing, Severity::Blocker, Fix::None);
    } else if (!resources->enabled) {
        add(Kind::ResourcesDisabled, Severity::Blocker, Fix::EnableRow, resources->label,
            resources->modPath);
    }
    if (dllNg && dllNg->enabled) {
        // Any of its scripts shipped by an enabled row further down loses.
        const ModProbe *winner = nullptr;
        QStringList     lost;
        bool            past = false;
        for (const ModProbe &m : f.mods) {
            if (&m == dllNg) {
                past = true;
                continue;
            }
            if (!past || !m.enabled) continue;
            for (const QString &s : m.shesonScripts)
                if (dllNg->shesonScripts.contains(s)) {
                    winner = &m;
                    if (!lost.contains(s)) lost << s;
                }
        }
        if (winner)
            add(Kind::DllNgScriptsLose, Severity::Blocker, Fix::MoveRowBelow,
                dllNg->label, dllNg->modPath, winner->label, winner->modPath, lost);
    }

    // 3. Tree overhauls that exclude each other.
    for (const auto &pair : exclusiveTreePairs())
        if (f.activePlugins.contains(pair.first) && f.activePlugins.contains(pair.second))
            add(Kind::TreeOverhaulsClash, Severity::Warning, Fix::None, pair.first, {},
                pair.second);

    // 4. Deleted references in the game's own plugins.
    if (!f.deleted.isEmpty()) {
        QStringList detail;
        for (const DeletedRefs &d : f.deleted) {
            QStringList ids;
            for (quint32 id : d.sample)
                ids << QString::number(id, 16)
                           .rightJustified(8, QLatin1Char('0'))
                           .toUpper();
            detail << d.plugin + QLatin1Char('\t') + QString::number(d.count) +
                          QLatin1Char('\t') + QString::number(d.totalDeleted) +
                          QLatin1Char('\t') + ids.join(QStringLiteral(", "));
        }
        add(Kind::DeletedReferences, Severity::Blocker, Fix::QuickAutoClean, {}, {}, {},
            {}, detail);
    }

    // 5. What Data/ holds.
    if (!f.everDeployed)
        add(Kind::NeverDeployed, Severity::Blocker, Fix::Deploy);
    else if (f.deployStale)
        add(Kind::DeployStale, Severity::Warning, Fix::Deploy);

    // 6. The game.
    if (f.gameRunning) add(Kind::GameRunning, Severity::Blocker, Fix::None);

    return out;
}

} // namespace lod_preflight
