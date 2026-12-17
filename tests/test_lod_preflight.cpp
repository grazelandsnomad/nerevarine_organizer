// What has to be true before TexGen and DynDOLOD run, over folders shaped
// like the real ones: DynDOLOD Resources SE 3 (Meshes/DynDOLOD/lod), DynDOLOD
// DLL NG and Scripts 3 (SKSE/Plugins/DynDOLOD.DLL + Scripts/SHESON_DynDOLOD_*.pex),
// the four official masters, and the list of 2026-12-16.

#include "lod_preflight.h"
#include "plugin_bytes.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

namespace {

using namespace lod_preflight;

void writeFile(const QString &path, const QByteArray &bytes = "x")
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(bytes);
}

void put32(QByteArray &b, quint32 v)
{
    b.append(char(v & 0xff));
    b.append(char((v >> 8) & 0xff));
    b.append(char((v >> 16) & 0xff));
    b.append(char((v >> 24) & 0xff));
}

// A plugin with master Skyrim.esm, `dirty` deleted REFRs (ids 0x1000+,
// index 00: overrides of the master) and one clean one, in an exterior cell
// (WRLD > world children > block > sub-block > CELL > children > temporary)
// or, with `interior`, in a plain cell group.
QByteArray plugin(int dirty, bool interior = false)
{
    auto group = [](const char *label, quint32 type, const QByteArray &children) {
        QByteArray g;
        g.append("GRUP", 4);
        put32(g, quint32(24 + children.size()));
        g.append(label, 4);
        put32(g, type);
        g.append(QByteArray(8, '\0'));
        g.append(children);
        return g;
    };
    QByteArray body;
    for (int i = 0; i <= dirty; ++i) {
        body.append("REFR", 4);
        put32(body, 0);
        put32(body, i < dirty ? plugin_bytes::kFlagDeleted : 0);
        put32(body, 0x1000 + quint32(i));
        body.append(QByteArray(8, '\0'));
    }
    QByteArray cellRec;
    cellRec.append("CELL", 4);
    put32(cellRec, 0);
    put32(cellRec, 0);
    put32(cellRec, 0x8F29);
    cellRec.append(QByteArray(8, '\0'));
    const QByteArray cell = cellRec + group("\0\0\0\0", 6, group("\0\0\0\0", 9, body));
    QByteArray       top;
    if (interior) {
        top = group("CELL", 0, group("\0\0\0\0", 2, group("\0\0\0\0", 3, cell)));
    } else {
        QByteArray wrec;
        wrec.append("WRLD", 4);
        put32(wrec, 0);
        put32(wrec, 0);
        put32(wrec, 0x3C);
        wrec.append(QByteArray(8, '\0'));
        top = group("WRLD", 0,
                    wrec + group("\0\0\0\0", 1,
                                 group("\0\0\0\0", 4, group("\0\0\0\0", 5, cell))));
    }
    QByteArray       fields;
    const QByteArray name = QByteArray("Skyrim.esm") + '\0';
    fields.append("MAST", 4);
    fields.append(char(name.size() & 0xff));
    fields.append(char((name.size() >> 8) & 0xff));
    fields.append(name);
    fields.append("DATA", 4);
    fields.append(char(8));
    fields.append(char(0));
    fields.append(QByteArray(8, '\0'));
    QByteArray out;
    out.append("TES4", 4);
    put32(out, quint32(fields.size()));
    put32(out, 0);
    put32(out, 0);
    out.append(QByteArray(8, '\0'));
    out.append(fields);
    out.append(top);
    return out;
}

RowInput row(const QString &path, bool enabled)
{
    return RowInput{QFileInfo(path).fileName(), path, enabled};
}

const Finding *find(const Findings &f, Kind k)
{
    for (const Finding &fi : f.items)
        if (fi.kind == k) return &fi;
    return nullptr;
}

QString kinds(const Findings &f)
{
    QStringList out;
    for (const Finding &fi : f.items) out << QString::number(int(fi.kind));
    return out.join(QLatin1Char(','));
}

// The library of that day: Resources, DLL NG (below it), a third mod that also
// ships one of the scripts, and a translation under a Data/ wrapper.
struct Library {
    QTemporaryDir tmp;
    QString       mods, resources, dllNg, other, wrapped, tools;
    Library()
    {
        mods      = tmp.filePath(QStringLiteral("mods"));
        resources = mods + QStringLiteral("/DynDOLOD Resources SE 3");
        dllNg     = mods + QStringLiteral("/DynDOLOD DLL NG and Scripts 3");
        other     = mods + QStringLiteral("/Some Patch");
        wrapped   = mods + QStringLiteral("/Wrapped");
        tools     = tmp.filePath(QStringLiteral("DynDOLOD"));
        writeFile(resources + QStringLiteral("/Meshes/DynDOLOD/lod/version.ini"));
        writeFile(resources + QStringLiteral("/Scripts/SHESON_DynDOLOD_Firstborn.pex"));
        writeFile(dllNg + QStringLiteral("/SKSE/Plugins/DynDOLOD.DLL"));
        writeFile(dllNg + QStringLiteral("/Scripts/SHESON_DynDOLOD_Master.pex"));
        writeFile(dllNg + QStringLiteral("/Scripts/SHESON_DynDOLOD_Quest.pex"));
        writeFile(other + QStringLiteral("/scripts/sheson_dyndolod_quest.pex"));
        writeFile(wrapped + QStringLiteral("/Data/skse/plugins/dyndolod.dll"));
        writeFile(tools + QStringLiteral("/TexGenx64.exe"), "MZ");
        writeFile(tools + QStringLiteral("/DynDOLODx64.exe"), "MZ");
    }
};

void testGather()
{
    std::cout << "\n[lod_preflight: what the folders hold]\n";
    Library     lib;
    const Facts f = gather(lib.tools, lib.mods,
                           {row(lib.resources, true), row(lib.dllNg, true),
                            row(lib.other, true), row(lib.wrapped, false),
                            row(lib.mods + QStringLiteral("/Missing"), true)},
                           {}, true, false, false);
    check("both exes found", f.texGenExe && f.dyndolodExe);
    check("Resources known by Meshes/DynDOLOD/lod",
          f.mods.at(0).resources && !f.mods.at(0).dllNg);
    check("its own script listed, lower-cased",
          f.mods.at(0).shesonScripts ==
              QStringList{QStringLiteral("scripts/sheson_dyndolod_firstborn.pex")});
    check("DLL NG known by its DLL", f.mods.at(1).dllNg && !f.mods.at(1).resources);
    check("its scripts listed in order",
          f.mods.at(1).shesonScripts ==
              QStringList{QStringLiteral("scripts/sheson_dyndolod_master.pex"),
                          QStringLiteral("scripts/sheson_dyndolod_quest.pex")});
    check("a lower-case scripts folder is read too",
          f.mods.at(2).shesonScripts ==
              QStringList{QStringLiteral("scripts/sheson_dyndolod_quest.pex")});
    check("a Data/ wrapper is looked through", f.mods.at(3).dllNg);
    check("a missing folder is a plain row", !f.mods.at(4).dllNg &&
                                                 !f.mods.at(4).resources &&
                                                 f.mods.at(4).shesonScripts.isEmpty());

    const Facts bare = gather(lib.tmp.filePath(QStringLiteral("empty")), lib.mods, {}, {},
                              false, false, false);
    check("no exes in a folder that is not there", !bare.texGenExe && !bare.dyndolodExe);
    const Facts none = gather(QString(), lib.mods, {}, {}, false, false, false);
    check("no tool folder at all", none.toolDir.isEmpty() && !none.texGenExe);

    // Resources known by its patches when the lod folder is absent.
    writeFile(lib.mods +
              QStringLiteral("/Res2/DynDOLOD/SolitudeOcclusionPlanes_Tamriel.patch"));
    const Facts alt =
        gather(lib.tools, lib.mods, {row(lib.mods + QStringLiteral("/Res2"), true)}, {},
               true, false, false);
    check("Resources also known by DynDOLOD/*.patch", alt.mods.at(0).resources);
}

void testScan()
{
    std::cout
        << "\n[lod_preflight: the masters read for the deletions DynDOLOD stops on]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath(QStringLiteral("Data"));
    writeFile(data + QStringLiteral("/Update.esm"), plugin(2)); // two exterior overrides
    writeFile(data + QStringLiteral("/Dawnguard.esm"),
              plugin(1, /*interior=*/true)); // one interior deletion
    writeFile(data + QStringLiteral("/hearthfires.esm"),
              plugin(1)); // one exterior, lower-case file
    writeFile(data + QStringLiteral("/Dragonborn.esm"), plugin(0)); // clean
    int        calls = 0;
    const Scan s =
        scanMasters(data,
                    {QStringLiteral("Update.esm"), QStringLiteral("Dawnguard.esm"),
                     QStringLiteral("HearthFires.esm"), QStringLiteral("Dragonborn.esm"),
                     QStringLiteral("ccvsvsse004-beafarmer.esl")},
                    QStringLiteral("Skyrim.esm"), [&calls](int, int) { ++calls; });
    check("the plugins with exterior overrides come back, with their totals",
          s.dirty.size() == 2 && s.dirty.at(0).plugin == QStringLiteral("Update.esm") &&
              s.dirty.at(0).count == 2 && s.dirty.at(0).totalDeleted == 2 &&
              s.dirty.at(1).plugin == QStringLiteral("hearthfires.esm") &&
              s.dirty.at(1).count == 1,
          QString::number(s.dirty.size()));
    check("the first FormIDs are kept",
          s.dirty.at(0).sample == (QList<quint32>{0x1000, 0x1001}));
    check("an interior deletion is scanned and silent",
          s.scanned.contains(QStringLiteral("Dawnguard.esm")));
    check("what was read and what was absent",
          s.scanned.size() == 4 &&
              s.absent == QStringList{QStringLiteral("ccvsvsse004-beafarmer.esl")});
    check("progress was reported per plugin", calls == 5, QString::number(calls));

    writeFile(tmp.filePath(QStringLiteral("Skyrim.ccc")),
              "ccbgssse001-fish.esm\r\nccqdrsse001-survivalmode.esl\r\n");
    writeFile(data + QStringLiteral("/ccBGSSSE001-Fish.esm"), plugin(0));
    const QStringList cc = creationClubMasters(tmp.path(), data);
    check("Creation Club plugins: the ones the .ccc names and Data/ has",
          cc == QStringList{QStringLiteral("ccbgssse001-fish.esm")}, cc.join(','));
}

Facts goodFacts(const Library &lib)
{
    return gather(lib.tools, lib.mods,
                  {row(lib.resources, true), row(lib.dllNg, true), row(lib.other, false)},
                  {QStringLiteral("ulvenwald.esp")}, true, false, false);
}

void testEvaluate()
{
    std::cout << "\n[lod_preflight: the verdicts]\n";
    Library lib;

    const Findings clean = evaluate(goodFacts(lib));
    check("a good setup has no findings", clean.empty() && !clean.blocked(),
          kinds(clean));

    {
        Facts f = goodFacts(lib);
        f.toolDir.clear();
        f.texGenExe = f.dyndolodExe = false;
        const Findings r            = evaluate(f);
        check("no tool folder: one blocker, pick the folder",
              r.items.size() == 1 && r.items.first().kind == Kind::ToolFolderMissing &&
                  r.items.first().fix == Fix::PickToolFolder && r.blocked());
    }
    {
        Facts f          = goodFacts(lib);
        f.texGenExe      = false;
        const Findings r = evaluate(f);
        check("TexGen missing names the folder",
              find(r, Kind::TexGenMissing) &&
                  find(r, Kind::TexGenMissing)->subject == lib.tools &&
                  !find(r, Kind::DynDOLODMissing));
    }
    {
        const Facts f =
            gather(lib.tools, lib.mods, {row(lib.dllNg, true)}, {}, true, false, false);
        const Findings r = evaluate(f);
        check("no Resources at all is a blocker without a fix",
              find(r, Kind::ResourcesMissing) &&
                  find(r, Kind::ResourcesMissing)->fix == Fix::None);
    }
    {
        const Facts f =
            gather(lib.tools, lib.mods, {row(lib.resources, false), row(lib.dllNg, true)},
                   {}, true, false, false);
        const Findings r = evaluate(f);
        const Finding *d = find(r, Kind::ResourcesDisabled);
        check("Resources disabled: enable it",
              d && d->fix == Fix::EnableRow && d->subjectPath == lib.resources);
    }
    {
        // DLL NG ABOVE Resources: Resources ships no script of DLL NG's here,
        // so that order alone is fine - it is the scripts that matter.
        const Facts f =
            gather(lib.tools, lib.mods, {row(lib.dllNg, true), row(lib.resources, true)},
                   {}, true, false, false);
        check("DLL NG above a Resources that ships none of its scripts: nothing",
              evaluate(f).empty(), kinds(evaluate(f)));
    }
    {
        // DLL NG above a mod that ships one of its scripts.
        const Facts f =
            gather(lib.tools, lib.mods,
                   {row(lib.resources, true), row(lib.dllNg, true), row(lib.other, true)},
                   {}, true, false, false);
        const Findings r = evaluate(f);
        const Finding *d = find(r, Kind::DllNgScriptsLose);
        check("a later mod shipping its script: move DLL NG below it",
              d && d->fix == Fix::MoveRowBelow && d->subjectPath == lib.dllNg &&
                  d->targetPath == lib.other &&
                  d->detail ==
                      QStringList{QStringLiteral("scripts/sheson_dyndolod_quest.pex")},
              kinds(r));
        check("that finding is the first fixable one", r.firstFixable() == d);
    }
    {
        const Facts f =
            gather(lib.tools, lib.mods,
                   {row(lib.resources, true), row(lib.other, true), row(lib.dllNg, true)},
                   {}, true, false, false);
        check("DLL NG below that mod: nothing", evaluate(f).empty());
        const Facts g = gather(
            lib.tools, lib.mods,
            {row(lib.resources, true), row(lib.dllNg, true), row(lib.other, false)}, {},
            true, false, false);
        check("the later mod disabled: nothing", evaluate(g).empty());
        const Facts h = gather(
            lib.tools, lib.mods,
            {row(lib.resources, true), row(lib.dllNg, false), row(lib.other, true)}, {},
            true, false, false);
        check("DLL NG disabled: its order is nobody's business", evaluate(h).empty());
    }
    {
        Facts f          = goodFacts(lib);
        f.activePlugins  = {QStringLiteral("ulvenwald.esp"),
                            QStringLiteral("nature of the wild lands.esp")};
        const Findings r = evaluate(f);
        const Finding *t = find(r, Kind::TreeOverhaulsClash);
        check("two tree overhauls active: a warning, not a blocker",
              t && t->severity == Severity::Warning && t->fix == Fix::None &&
                  !r.blocked());
        f.activePlugins = {QStringLiteral("Ulvenwald.esp")};
        check("one of them: nothing", evaluate(f).empty());
    }
    {
        Facts f          = goodFacts(lib);
        f.deleted        = {DeletedRefs{QStringLiteral("Update.esm"), 1, {0xc8701}, 93}};
        const Findings r = evaluate(f);
        const Finding *d = find(r, Kind::DeletedReferences);
        check("deleted exterior overrides: a blocker to clean",
              d && d->severity == Severity::Blocker && d->fix == Fix::QuickAutoClean &&
                  d->detail == QStringList{QStringLiteral("Update.esm\t1\t93\t000C8701")},
              d ? d->detail.join('|') : QString());
    }
    {
        Facts f          = goodFacts(lib);
        f.everDeployed   = false;
        const Findings r = evaluate(f);
        check("never deployed: a blocker to deploy",
              find(r, Kind::NeverDeployed) &&
                  find(r, Kind::NeverDeployed)->fix == Fix::Deploy &&
                  !find(r, Kind::DeployStale));
        f.everDeployed   = true;
        f.deployStale    = true;
        const Findings s = evaluate(f);
        check("stale: a warning to deploy",
              find(s, Kind::DeployStale) &&
                  find(s, Kind::DeployStale)->severity == Severity::Warning &&
                  find(s, Kind::DeployStale)->fix == Fix::Deploy && !s.blocked());
        check("a warning with a fix is still fixable",
              s.firstFixable() && s.firstFixable()->kind == Kind::DeployStale);
    }
    {
        Facts f          = goodFacts(lib);
        f.gameRunning    = true;
        const Findings r = evaluate(f);
        check("the game running blocks with no fix",
              r.blocked() && find(r, Kind::GameRunning)->fix == Fix::None &&
                  r.firstFixable() == nullptr);
    }
    {
        // Order: tool before mods before plugins before deploy before the game.
        Facts f          = goodFacts(lib);
        f.texGenExe      = false;
        f.gameRunning    = true;
        f.everDeployed   = false;
        f.deleted        = {DeletedRefs{QStringLiteral("Update.esm"), 1, {}, 1}};
        const Findings r = evaluate(f);
        check("findings keep the report's order",
              r.items.size() == 4 && r.items.at(0).kind == Kind::TexGenMissing &&
                  r.items.at(1).kind == Kind::DeletedReferences &&
                  r.items.at(2).kind == Kind::NeverDeployed &&
                  r.items.at(3).kind == Kind::GameRunning,
              kinds(r));
    }
}

// What an earlier TexGen/DynDOLOD run leaves in the game folder, told from
// what mods ship there - the two live in the same folder, and the tools stop
// on the first kind.
void testGeneratedLodFiles()
{
    std::cout << "\n[lod_preflight: an earlier generation's files in Data/]\n";
    QTemporaryDir tmp;
    const QString data = tmp.path() + QStringLiteral("/Data");
    // A generation's own marks, in the spellings a Windows tool writes.
    writeFile(data + QStringLiteral("/Textures/DynDOLOD/LOD/DynDOLOD_Tamriel.dds"));
    writeFile(data + QStringLiteral("/Textures/DynDOLOD/LOD/TexGen_SSE.ini"));
    writeFile(data + QStringLiteral("/Textures/DynDOLOD/LOD/version.ini"));
    writeFile(data + QStringLiteral("/Occlusion.esp"));
    // What DynDOLOD Resources and the game ship in the same places. One
    // spelling of "Textures" throughout, as a deployed folder has.
    writeFile(data + QStringLiteral("/Textures/DynDOLOD/LOD/dyndolodtreelod.dds"));
    writeFile(data + QStringLiteral("/Textures/DynDOLOD/LOD/holycow.dds"));
    writeFile(data + QStringLiteral("/Textures/DynDOLOD/LOD/trees/pine_01.dds"));
    writeFile(data + QStringLiteral("/Textures/terrain/lodgen/tree_0004b016.dds"));
    writeFile(data + QStringLiteral("/Skyrim.esm"));

    const QStringList found = generatedLodFiles(data, QStringLiteral("SSE"));
    check("the atlases, TexGen's two marker files and the output plugin, "
          "whatever the case",
          found == QStringList{QStringLiteral("Occlusion.esp"),
                               QStringLiteral("Textures/DynDOLOD/LOD/DynDOLOD_Tamriel.dds"),
                               QStringLiteral("Textures/DynDOLOD/LOD/TexGen_SSE.ini"),
                               QStringLiteral("Textures/DynDOLOD/LOD/version.ini")},
          found.join(','));
    check("and nothing a mod ships: no billboards, no Resources textures",
          !found.join(',').contains(QStringLiteral("holycow")) &&
              !found.join(',').contains(QStringLiteral("treelod")) &&
              !found.join(',').contains(QStringLiteral("lodgen")) &&
              !found.join(',').contains(QStringLiteral("trees/")),
          found.join(','));
    check("another game's tag leaves its TexGen ini alone",
          !generatedLodFiles(data, QStringLiteral("TES5"))
               .contains(QStringLiteral("Textures/DynDOLOD/LOD/TexGen_SSE.ini")));
    check("a game folder with none of it: nothing",
          generatedLodFiles(tmp.path() + QStringLiteral("/nowhere"),
                            QStringLiteral("SSE"))
              .isEmpty());
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testGather();
    testScan();
    testEvaluate();
    testGeneratedLodFiles();
    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
