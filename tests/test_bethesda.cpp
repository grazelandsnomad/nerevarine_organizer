#include "bethesda_deploy.h"
#include "bethesda_loadorder.h"
#include "bethesda_archives.h"
#include "bethesda_custom_ini.h"
#include "fear_archcfg.h"
#include "deployment_report.h"
#include "proton_paths.h"
#include "dll_overrides.h"
#include "game_adapter.h"
#include "game_detect.h"
#include "game_runtime.h"
#include "game_visibility.h"
#include "root_routes.h"
#include "steam_client.h"
#include "store_scan.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <algorithm>
#include <iostream>

using bethesda_archives::configureArchives;

#include "test_harness.h"

namespace deploy_section {
using namespace bethesda_deploy;

static void touch(const QString &p, const QByteArray &b)
{
    QDir().mkpath(QFileInfo(p).absolutePath());
    QFile f(p);
    if (f.open(QIODevice::WriteOnly)) { f.write(b); f.close(); }
}
static QByteArray readAll(const QString &p)
{
    QFile f(p);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
static bool exists(const QString &p)
{
    return QFileInfo::exists(p) || QFileInfo(p).isSymLink();
}

static void testDestSubdirRoutesBareFiles()
{
    std::cout << "\n[deploy: a source can land in a subfolder]\n";
    QTemporaryDir tmp;
    const QString root = tmp.filePath("game");
    QDir().mkpath(root);

    // The Gothic case: a mod that is one bare archive plus its ini, which the
    // engine only finds in Data/ and system/ respectively.
    touch(tmp.filePath("Bare/Karibik.mod"), "archive");
    touch(tmp.filePath("Bare/Karibik.ini"), "ini");

    const DeployResult r = deploy(root, tmp.filePath("backup"), {
        {"Karibik", tmp.filePath("Bare"), {"Karibik.mod"}, {}, "Data"},
        {"Karibik", tmp.filePath("Bare"), {"Karibik.ini"}, {}, "system"},
    });

    check("no errors", r.errors.isEmpty(), r.errors.join(';'));
    check("the archive landed in Data/", exists(root + "/Data/Karibik.mod"));
    check("the ini landed in system/", exists(root + "/system/Karibik.ini"));
    check("and neither is left at the root",
          !exists(root + "/Karibik.mod") && !exists(root + "/Karibik.ini"));
    // The manifest is what undeploy reads, so it has to record the routed path
    // and not the one inside the mod folder.
    QStringList rels;
    for (const auto &f : r.manifest.files) rels << f.rel;
    rels.sort();
    check("the manifest records where they went",
          rels == QStringList({"Data/Karibik.mod", "system/Karibik.ini"}),
          rels.join('|'));

    const UndeployResult u = undeploy(root, tmp.filePath("backup"), r.manifest);
    check("and undeploy takes them back out",
          u.removed == 2 && !exists(root + "/Data/Karibik.mod"),
          QString::number(u.removed));
}

static void testLastWriterWins()
{
    std::cout << "\n[deploy: later mod overrides earlier]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath("Data");
    const QString bak  = tmp.filePath("backup");
    QDir().mkpath(data);

    touch(tmp.filePath("A/meshes/x.nif"), "A");
    touch(tmp.filePath("A/meshes/keep.nif"), "A");
    touch(tmp.filePath("B/meshes/x.nif"), "B");

    const DeployResult r = deploy(data, bak,
        {{"A", tmp.filePath("A")}, {"B", tmp.filePath("B")}});

    check("no errors", r.errors.isEmpty(), r.errors.join(';'));
    check("two distinct files deployed", r.filesDeployed == 2,
          QString::number(r.filesDeployed));
    check("no vanilla displaced", r.vanillaBackedUp == 0);
    check("later mod won x.nif", readAll(data + "/meshes/x.nif") == "B",
          readAll(data + "/meshes/x.nif"));
    check("earlier-only file kept", readAll(data + "/meshes/keep.nif") == "A");

    QString winner;
    for (const auto &f : r.manifest.files)
        if (f.rel.endsWith("x.nif")) winner = f.sourceMod;
    check("manifest credits B as x.nif's source", winner == "B", winner);
}

static void testVanillaBackupRestore()
{
    std::cout << "\n[deploy: vanilla backed up; undeploy restores it exactly]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath("Data");
    const QString bak  = tmp.filePath("backup");

    touch(data + "/meshes/x.nif", "VANILLA");     // pre-existing game file
    touch(data + "/Oblivion.esm", "BASE");        // bystander
    touch(tmp.filePath("A/meshes/x.nif"), "MOD"); // mod overrides it

    const DeployResult r = deploy(data, bak, {{"A", tmp.filePath("A")}});

    check("one vanilla displaced", r.vanillaBackedUp == 1,
          QString::number(r.vanillaBackedUp));
    check("mod file now in Data/", readAll(data + "/meshes/x.nif") == "MOD");
    check("vanilla preserved in backup", readAll(bak + "/meshes/x.nif") == "VANILLA");
    check("bystander untouched", readAll(data + "/Oblivion.esm") == "BASE");
    bool flagged = false;
    for (const auto &f : r.manifest.files)
        if (f.rel.endsWith("x.nif")) flagged = f.displacedVanilla;
    check("manifest flags x.nif as displacing vanilla", flagged);

    const UndeployResult u = undeploy(data, bak, r.manifest);
    check("undeploy removed our file", u.removed == 1, QString::number(u.removed));
    check("undeploy restored vanilla", u.restored == 1, QString::number(u.restored));
    check("Data/ x.nif back to vanilla", readAll(data + "/meshes/x.nif") == "VANILLA");
    check("bystander still untouched after undeploy",
          readAll(data + "/Oblivion.esm") == "BASE");
}

static void testUndeployNoVanilla()
{
    std::cout << "\n[undeploy: a purely-added file is removed cleanly]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath("Data");
    const QString bak  = tmp.filePath("backup");
    QDir().mkpath(data);
    touch(tmp.filePath("A/plugin.esp"), "P");

    const DeployResult r = deploy(data, bak, {{"A", tmp.filePath("A")}});
    check("deployed into empty Data/", exists(data + "/plugin.esp"));

    const UndeployResult u = undeploy(data, bak, r.manifest);
    check("removed the added file", u.removed == 1);
    check("nothing restored (no vanilla)", u.restored == 0);
    check("Data/ no longer has the file", !exists(data + "/plugin.esp"));
}

static void testNestedAndCopyMethod()
{
    std::cout << "\n[deploy: deep paths, explicit Copy method]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath("Data");
    const QString bak  = tmp.filePath("backup");
    QDir().mkpath(data);
    touch(tmp.filePath("A/textures/armor/iron/boots.dds"), "DDS");

    const DeployResult r = deploy(data, bak, {{"A", tmp.filePath("A")}},
                                  LinkMethod::Copy);
    check("deep nested file deployed",
          readAll(data + "/textures/armor/iron/boots.dds") == "DDS");
    check("method recorded as Copy",
          !r.manifest.files.isEmpty()
              && r.manifest.files.first().method == LinkMethod::Copy);
}

static void testManifestRoundTrip()
{
    std::cout << "\n[manifest: JSON load/save preserves every field]\n";
    Manifest m;
    m.files.append({"meshes/x.nif", "Better Meshes", LinkMethod::Hardlink, true,
                    "/mods/Better Meshes/meshes/x.nif"});
    m.files.append({"plugin.esp",   "Cool Mod",      LinkMethod::Copy,     false, {}});

    const Manifest back = manifestFromJson(manifestToJson(m));
    check("file count round-trips", back.files.size() == 2,
          QString::number(back.files.size()));
    if (back.files.size() == 2) {
        check("rel + mod + method + vanilla flag round-trip",
              back.files[0].rel == "meshes/x.nif"
              && back.files[0].sourceMod == "Better Meshes"
              && back.files[0].method == LinkMethod::Hardlink
              && back.files[0].displacedVanilla == true
              && back.files[1].method == LinkMethod::Copy
              && back.files[1].displacedVanilla == false);
    }
    check("garbage JSON parses to empty manifest",
          manifestFromJson("not json").files.isEmpty());
}
// The record that replaced "modlist newer than manifest" as the staleness
// test. It has to move with everything a deploy uses, and with nothing else.
static void testSourceFingerprint()
{
    std::cout << "\n[sourceFingerprint: what a deploy was made from]\n";
    const QStringList mods{"/m/A\t2026-01-01T00:00:00", "/m/B\t2026-01-02T00:00:00"};
    const QStringList order{"A.esp", "B.esp"};
    const QString fp = sourceFingerprint(mods, order);

    check("same inputs, same answer - a save that changes nothing changes nothing",
          fp == sourceFingerprint(mods, order));
    check("short and fixed-length, fit for a sidecar file", fp.size() == 40, fp);
    check("reordering the mods changes it (conflict winners move)",
          fp != sourceFingerprint({mods[1], mods[0]}, order));
    check("disabling one changes it", fp != sourceFingerprint({mods[0]}, order));
    check("an update's new install date changes it",
          fp != sourceFingerprint({mods[0], "/m/B\t2026-02-02T00:00:00"}, order));
    check("the plugin load order changes it",
          fp != sourceFingerprint(mods, {"B.esp", "A.esp"}));
    check("no two lists join into the same bytes",
          sourceFingerprint({"ab"}, {}) != sourceFingerprint({"a", "b"}, {})
              && sourceFingerprint({"a"}, {"b"}) != sourceFingerprint({"a", "b"}, {}));
}

// Every name in a folder, sorted, for checking which spellings exist.
static QStringList namesIn(const QString &dir)
{
    QStringList n = QDir(dir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
    n.sort();
    return n;
}

// Fallout 4's Data/ of 2026-10-26 held F4SE and f4se, Meshes and meshes and
// three more pairs, and Skyrim's two spellings of one plugin: on a disk that
// keeps case, Proton walks one of each pair and never sees the other.
static void testOneSpellingPerPath()
{
    std::cout << "\n[deploy: one spelling per path, as the game reads it]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath("Data");
    const QString bak  = tmp.filePath("backup");
    touch(data + "/Textures/vanilla.dds", "vanilla");          // the game's own folder
    touch(data + "/Meshes/x.nif", "vanilla x");                // and an original file

    touch(tmp.filePath("A/textures/a.dds"), "a");
    touch(tmp.filePath("A/F4SE/Plugins/one.dll"), "one");
    touch(tmp.filePath("A/alternate start - live another life.esp"), "original");
    touch(tmp.filePath("B/TEXTURES/b.dds"), "b");
    touch(tmp.filePath("B/f4se/plugins/two.dll"), "two");
    touch(tmp.filePath("B/Alternate Start - Live Another Life.esp"), "translation");
    touch(tmp.filePath("B/meshes/X.NIF"), "mod x");

    const DeployResult r = deploy(data, bak, {
        {"Original", tmp.filePath("A")}, {"Translation", tmp.filePath("B")}});
    check("no errors", r.errors.isEmpty(), r.errors.join(';'));
    check("the mods' folders join the game's, in its spelling",
          namesIn(data) == QStringList({"F4SE", "Meshes", "Textures",
                                        "alternate start - live another life.esp"}),
          namesIn(data).join('|'));
    check("both mods' textures in the one folder",
          namesIn(data + "/Textures") == QStringList({"a.dds", "b.dds", "vanilla.dds"}),
          namesIn(data + "/Textures").join('|'));
    check("one F4SE/Plugins with both plugins in it",
          namesIn(data + "/F4SE") == QStringList({"Plugins"})
              && namesIn(data + "/F4SE/Plugins") == QStringList({"one.dll", "two.dll"}),
          namesIn(data + "/F4SE").join('|') + " / " + namesIn(data + "/F4SE/Plugins").join('|'));
    check("the respelt plugin replaced the original, as on Windows",
          readAll(data + "/alternate start - live another life.esp") == "translation");
    check("and the manifest holds it once, won by the later mod",
          std::count_if(r.manifest.files.cbegin(), r.manifest.files.cend(),
                        [](const DeployedFile &f) {
                            return f.rel.compare("Alternate Start - Live Another Life.esp",
                                                 Qt::CaseInsensitive) == 0
                                && f.sourceMod == "Translation";
                        }) == 1
              && r.filesDeployed == 6,
          QString::number(r.filesDeployed));
    check("an original in another case is that file: backed up, then overridden",
          namesIn(data + "/Meshes") == QStringList({"x.nif"})
              && readAll(data + "/Meshes/x.nif") == "mod x"
              && readAll(bak + "/Meshes/x.nif") == "vanilla x");

    const UndeployResult u = undeploy(data, bak, r.manifest);
    check("undeploy restores the original where it was", u.errors.isEmpty()
              && readAll(data + "/Meshes/x.nif") == "vanilla x", u.errors.join(';'));
    check("and takes away the folders it emptied, not the game's",
          namesIn(data) == QStringList({"Meshes", "Textures"})
              && namesIn(data + "/Textures") == QStringList({"vanilla.dds"}),
          namesIn(data).join('|'));
}

// A deployment made before this one spelled paths as each mod did: taking it
// out leaves both spellings empty, and the next deploy settles on one.
static void testRedeployMergesOldTwins()
{
    std::cout << "\n[redeploy: an older deployment's twins become one folder]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath("Data");
    const QString bak  = tmp.filePath("backup");
    touch(data + "/Scripts/old1.pex", "1");
    touch(data + "/scripts/old2.pex", "2");
    QDir().mkpath(data + "/Interface");
    touch(data + "/Interface/keep.swf", "the user's own");
    Manifest old;
    old.files = {{"Scripts/old1.pex", "A", LinkMethod::Copy, false, {}},
                 {"scripts/old2.pex", "B", LinkMethod::Copy, false, {}}};

    const UndeployResult u = undeploy(data, bak, old);
    check("the old deployment comes out, both twins with it",
          u.removed == 2 && namesIn(data) == QStringList({"Interface"}),
          namesIn(data).join('|'));

    touch(tmp.filePath("A/Scripts/new1.pex"), "1");
    touch(tmp.filePath("B/scripts/new2.pex"), "2");
    touch(tmp.filePath("B/interface/new.swf"), "swf");
    const DeployResult r = deploy(data, bak, {{"A", tmp.filePath("A")}, {"B", tmp.filePath("B")}});
    check("and the new one has a single spelling of each",
          r.errors.isEmpty()
              && namesIn(data) == QStringList({"Interface", "Scripts"})
              && namesIn(data + "/Scripts") == QStringList({"new1.pex", "new2.pex"})
              && namesIn(data + "/Interface") == QStringList({"keep.swf", "new.swf"}),
          namesIn(data).join('|'));
}

// The user's Skyrim, 2026-10-26: uninstalled from one drive, reinstalled on
// another, the old folder left standing with the mods in it.
static void testFollowMovedGame()
{
    std::cout << "\n[followMovedGame: a game reinstalled somewhere else]\n";
    QTemporaryDir tmp;
    const QString oldGame = tmp.filePath("2TB/Skyrim Special Edition");
    const QString newGame = tmp.filePath("4TB/Skyrim Special Edition");
    QDir().mkpath(oldGame + "/Data");
    QDir().mkpath(newGame + "/Data");
    const QStringList exes{"SkyrimSE.exe"};
    touch(oldGame + "/SkyrimSE.exe", "exe");

    auto at = [&](const QString &saved, const QString &found) {
        return followMovedGame(saved, found, exes, "..");
    };
    GameLocation l = at(oldGame + "/Data", newGame + "/Data");
    check("the saved folder wins while its game is in it",
          l.dataDir == oldGame + "/Data" && l.movedFrom.isEmpty());

    QFile::remove(oldGame + "/SkyrimSE.exe");
    l = at(oldGame + "/Data", newGame + "/Data");
    check("the new install has no exe yet (still downloading): stay",
          l.dataDir == oldGame + "/Data" && l.movedFrom.isEmpty());

    touch(newGame + "/SkyrimSE.exe", "exe");
    l = at(oldGame + "/Data", newGame + "/Data");
    check("the game is in the new folder only: follow it, naming the old one",
          l.dataDir == newGame + "/Data" && l.movedFrom == oldGame + "/Data");
    check("the stores reporting the same folder is no move",
          at(oldGame + "/Data", oldGame + "/Data/").movedFrom.isEmpty());
    check("nothing found: stay", at(oldGame + "/Data", {}).dataDir == oldGame + "/Data");
    check("nothing saved: the found folder", at({}, newGame + "/Data").dataDir == newGame + "/Data");
    check("no exe names cannot tell: stay",
          followMovedGame(oldGame + "/Data", newGame + "/Data", {}, "..").movedFrom.isEmpty());

    // The deployment comes out of the old folder, the new one stays clean.
    touch(tmp.filePath("Mod/textures/a.dds"), "a");
    const DeployResult r = deploy(oldGame + "/Data", tmp.filePath("bak"), {{"Mod", tmp.filePath("Mod")}});
    const UndeployResult u = undeploy(oldGame + "/Data", tmp.filePath("bak"), r.manifest);
    const DeployResult r2 = deploy(newGame + "/Data", tmp.filePath("bak"), {{"Mod", tmp.filePath("Mod")}});
    check("mods leave the old folder and land in the new",
          u.removed == 1 && !exists(oldGame + "/Data/textures")
              && exists(newGame + "/Data/textures/a.dds") && r2.errors.isEmpty());
}

// An uninstall leaves the Data folder standing; the deploy must be able to
// say the game is gone rather than list every plugin that needs it.
static void testMissingGameExe()
{
    std::cout << "\n[missingGameExe: is the game itself in its folder]\n";
    QTemporaryDir tmp;
    const QString root = tmp.path();
    QDir().mkpath(root + "/Data");
    check("an empty folder misses the first name",
          missingGameExe(root, {"SkyrimSE.exe", "Other.exe"}) == "SkyrimSE.exe");
    QFile f(root + "/skyrimse.EXE");
    if (f.open(QIODevice::WriteOnly)) f.close();
    check("the exe in another case is the exe", missingGameExe(root, {"SkyrimSE.exe"}).isEmpty());
    check("any of the names will do", missingGameExe(root, {"TESV.exe", "SkyrimSE.exe"}).isEmpty());
    QDir().mkpath(root + "/bin/x64");
    QFile g(root + "/bin/x64/Game.exe");
    if (g.open(QIODevice::WriteOnly)) g.close();
    check("a path under the folder", missingGameExe(root, {"bin/x64/Game.exe"}).isEmpty());
    check("a folder named like the exe is not the exe",
          missingGameExe(root, {"Data"}) == "Data");
    check("no names cannot tell", missingGameExe(root, {}).isEmpty()
                                  && missingGameExe(root, {""}).isEmpty());
}

static void testExistingSpelling()
{
    std::cout << "\n[existingSpelling: the file as the game spelled it]\n";
    QTemporaryDir tmp;
    const QString dir  = tmp.path();
    const auto    make = [&](const QString &rel) {
        QDir().mkpath(QFileInfo(dir + "/" + rel).absolutePath());
        QFile f(dir + "/" + rel);
        if (f.open(QIODevice::WriteOnly)) f.close();
    };
    check("nothing there is empty", existingSpelling(dir, "Plugins.txt").isEmpty());
    check("a missing folder is empty",
          existingSpelling(dir + "/none", "Plugins.txt").isEmpty());
    make("plugins.txt");
    check("the game's lower-case file is found under the capitalised name",
          existingSpelling(dir, "Plugins.txt") == dir + "/plugins.txt",
          existingSpelling(dir, "Plugins.txt"));
    make("Plugins.txt");
    check("with both spellings the exact one wins",
          existingSpelling(dir, "Plugins.txt") == dir + "/Plugins.txt");
    check("and the other exact one wins the other way",
          existingSpelling(dir, "plugins.txt") == dir + "/plugins.txt");
    make("Other/x");
    check("a folder of that name is not the file",
          existingSpelling(dir, "other").isEmpty());
    check("empty arguments are empty", existingSpelling("", "Plugins.txt").isEmpty() &&
                                           existingSpelling(dir, "").isEmpty());
}

// A re-deploy is a diff, and these four say so. The witness throughout is
// LinkMethod::Copy plus a scribble: with a copy, re-placing a file would
// restore the source's bytes, so a scribble that survives is proof the file
// was not touched - which a counter alone could claim without it being true.
static void testRedeployKeepsWhatDidNotChange()
{
    std::cout << "\n[deploy: a re-deploy leaves unchanged files alone]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath("Data");
    const QString bak  = tmp.filePath("backup");
    QDir().mkpath(data);

    touch(tmp.filePath("A/meshes/a.nif"), "A");
    touch(tmp.filePath("A/meshes/keep.nif"), "A");
    const QList<DeploySource> one{{"A", tmp.filePath("A")}};

    const DeployResult first = deploy(data, bak, one, LinkMethod::Copy);
    check("first deploy adds both", first.added == 2 && first.kept == 0,
          QStringLiteral("added=%1 kept=%2").arg(first.added).arg(first.kept));

    // Scribbled through the deployed path. A re-place would overwrite it.
    touch(data + "/meshes/keep.nif", "SCRIBBLE");

    touch(tmp.filePath("B/meshes/b.nif"), "B");
    const QList<DeploySource> two{{"A", tmp.filePath("A")},
                                 {"B", tmp.filePath("B")}};
    const DeployResult second = apply(data, bak, plan(data, two),
                                      first.manifest, LinkMethod::Copy);

    check("no errors", second.errors.isEmpty(), second.errors.join(';'));
    check("the two old files are kept, only the new one is added",
          second.kept == 2 && second.added == 1 && second.relinked == 0
              && second.removed == 0,
          QStringLiteral("kept=%1 added=%2 relinked=%3 removed=%4")
              .arg(second.kept).arg(second.added)
              .arg(second.relinked).arg(second.removed));
    check("and the untouched file really was untouched",
          readAll(data + "/meshes/keep.nif") == "SCRIBBLE",
          readAll(data + "/meshes/keep.nif"));
    check("the new mod's file is there", readAll(data + "/meshes/b.nif") == "B");
    check("the manifest still covers all three",
          second.manifest.files.size() == 3,
          QString::number(second.manifest.files.size()));
}

static void testRedeployRemovesDroppedMod()
{
    std::cout << "\n[deploy: a mod dropped from the list comes back out]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath("Data");
    const QString bak  = tmp.filePath("backup");
    QDir().mkpath(data);

    touch(data + "/meshes/x.nif", "VANILLA");
    touch(tmp.filePath("A/meshes/x.nif"), "A");
    touch(tmp.filePath("A/extra/only.nif"), "A");
    touch(tmp.filePath("B/plugin.esp"), "B");

    const DeployResult first = deploy(data, bak,
        {{"A", tmp.filePath("A")}, {"B", tmp.filePath("B")}}, LinkMethod::Copy);
    check("vanilla was displaced once", first.vanillaBackedUp == 1,
          QString::number(first.vanillaBackedUp));

    // A gone, B still there.
    const DeployResult second = apply(data, bak,
        plan(data, {{"B", tmp.filePath("B")}}), first.manifest, LinkMethod::Copy);

    check("no errors", second.errors.isEmpty(), second.errors.join(';'));
    check("A's two files were removed, B's one kept",
          second.removed == 2 && second.kept == 1 && second.added == 0,
          QStringLiteral("removed=%1 kept=%2 added=%3")
              .arg(second.removed).arg(second.kept).arg(second.added));
    check("the game's own file is back",
          readAll(data + "/meshes/x.nif") == "VANILLA",
          readAll(data + "/meshes/x.nif"));
    check("A's own-only file is gone", !exists(data + "/extra/only.nif"));
    check("and the folder it was alone in went with it",
          !exists(data + "/extra"));
    check("B is still deployed", readAll(data + "/plugin.esp") == "B");
}

// Repair, as DeployFlow asks for it: the previous manifest with every
// recorded source blanked. The diff cannot see a file something ELSE
// replaced - the manifest still matches and the path still exists, so it is
// kept - and a game update replacing a file is exactly that. Blanking the
// source makes every entry unknown, and unknown is relinked.
//
// Same witness as the tests above, used the other way round: with Copy, a
// scribble that SURVIVES proves a file was left alone, so a scribble that is
// gone proves it was placed again.
static void testRepairRelinksEverything()
{
    std::cout << "\n[deploy: a repair re-places every file, trusting nothing]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath("Data");
    const QString bak  = tmp.filePath("backup");
    QDir().mkpath(data);

    touch(data + "/meshes/x.nif", "VANILLA");
    touch(tmp.filePath("A/meshes/x.nif"), "A");
    touch(tmp.filePath("A/meshes/keep.nif"), "A");

    const QList<DeploySource> one{{"A", tmp.filePath("A")}};
    const DeployResult first = deploy(data, bak, one, LinkMethod::Copy);
    check("first deploy placed both and displaced the game's own",
          first.added == 2 && first.vanillaBackedUp == 1,
          QStringLiteral("added=%1 vanilla=%2")
              .arg(first.added).arg(first.vanillaBackedUp));

    // Something outside the manager rewrites both deployed paths. The
    // manifest still says they are ours, placed from those sources, and
    // both are still on disk, so an ordinary re-deploy keeps them.
    touch(data + "/meshes/x.nif", "CLOBBERED");
    touch(data + "/meshes/keep.nif", "CLOBBERED");

    const DeployResult plain =
        apply(data, bak, plan(data, one), first.manifest, LinkMethod::Copy);
    check("an ordinary re-deploy cannot see it and keeps both",
          plain.kept == 2 && plain.relinked == 0,
          QStringLiteral("kept=%1 relinked=%2").arg(plain.kept).arg(plain.relinked));
    check("so the clobbered bytes are still there",
          readAll(data + "/meshes/x.nif") == "CLOBBERED");

    // What onRepairDeployment does to the manifest before handing it over.
    Manifest repaired = plain.manifest;
    for (DeployedFile &f : repaired.files) f.source.clear();

    const DeployResult fixed =
        apply(data, bak, plan(data, one), repaired, LinkMethod::Copy);

    check("no errors", fixed.errors.isEmpty(), fixed.errors.join(';'));
    check("a repair relinks both and keeps nothing",
          fixed.relinked == 2 && fixed.kept == 0 && fixed.added == 0
              && fixed.removed == 0,
          QStringLiteral("relinked=%1 kept=%2 added=%3 removed=%4")
              .arg(fixed.relinked).arg(fixed.kept)
              .arg(fixed.added).arg(fixed.removed));
    check("both files are the mod's again", readAll(data + "/meshes/x.nif") == "A"
                                                && readAll(data + "/meshes/keep.nif") == "A");
    // The one that would quietly ruin an undeploy: displacedVanilla has to
    // survive the relink, or the repair backs up its own link as though it
    // were the game's file and the original is lost for good.
    check("the game's own file was NOT backed up a second time",
          fixed.vanillaBackedUp == 0, QString::number(fixed.vanillaBackedUp));
    check("and the real original is still in the backup, intact",
          readAll(bak + "/meshes/x.nif") == "VANILLA",
          readAll(bak + "/meshes/x.nif"));
    check("the manifest still remembers the path was displaced",
          !fixed.manifest.files.isEmpty() &&
              std::any_of(fixed.manifest.files.cbegin(), fixed.manifest.files.cend(),
                          [](const DeployedFile &f) {
                              return f.rel.endsWith(QStringLiteral("x.nif"))
                                     && f.displacedVanilla;
                          }));
    check("and it records where each file came from again, so the next "
          "deploy is a diff once more",
          std::none_of(fixed.manifest.files.cbegin(), fixed.manifest.files.cend(),
                       [](const DeployedFile &f) { return f.source.isEmpty(); }));
}

static void testRedeployRelinksANewWinner()
{
    std::cout << "\n[deploy: a path whose winner changed is re-placed]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath("Data");
    const QString bak  = tmp.filePath("backup");
    QDir().mkpath(data);

    touch(data + "/meshes/x.nif", "VANILLA");
    touch(tmp.filePath("A/meshes/x.nif"), "A");
    touch(tmp.filePath("B/meshes/x.nif"), "B");

    const DeployResult first = deploy(data, bak, {{"A", tmp.filePath("A")}},
                                      LinkMethod::Copy);
    check("A won it and displaced the game's own",
          readAll(data + "/meshes/x.nif") == "A" && first.vanillaBackedUp == 1);

    // B joins after A, so B now wins the same path.
    const DeployResult second = apply(data, bak,
        plan(data, {{"A", tmp.filePath("A")}, {"B", tmp.filePath("B")}}),
        first.manifest, LinkMethod::Copy);

    check("no errors", second.errors.isEmpty(), second.errors.join(';'));
    check("it counts as a relink, not an add",
          second.relinked == 1 && second.added == 0 && second.kept == 0,
          QStringLiteral("relinked=%1 added=%2 kept=%3")
              .arg(second.relinked).arg(second.added).arg(second.kept));
    check("B's bytes are in Data/ now", readAll(data + "/meshes/x.nif") == "B",
          readAll(data + "/meshes/x.nif"));
    check("the game's own file was NOT backed up a second time",
          second.vanillaBackedUp == 0, QString::number(second.vanillaBackedUp));
    bool flagged = false;
    for (const auto &f : second.manifest.files)
        if (f.rel.endsWith("x.nif")) flagged = f.displacedVanilla;
    check("and it still remembers that it is standing on a vanilla file",
          flagged);

    // Which the undeploy then has to act on, or the original is lost.
    undeploy(data, bak, second.manifest);
    check("so undeploy puts the original back",
          readAll(data + "/meshes/x.nif") == "VANILLA",
          readAll(data + "/meshes/x.nif"));
}

static void testManifestWithNoSourceRelinks()
{
    std::cout << "\n[deploy: a manifest from before 'src' is not trusted]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath("Data");
    const QString bak  = tmp.filePath("backup");
    QDir().mkpath(data);

    touch(tmp.filePath("A/meshes/x.nif"), "A");
    DeployResult first = deploy(data, bak, {{"A", tmp.filePath("A")}},
                                LinkMethod::Copy);
    touch(data + "/meshes/x.nif", "SCRIBBLE");

    // What manifestFromJson hands back for a manifest written before the
    // field existed: everything else intact, the source unknown. Taking that
    // for "still right" is how Data/ would keep a link into a mod that is
    // gone, so it has to mean the opposite.
    for (auto &f : first.manifest.files) f.source.clear();

    const DeployResult second = apply(data, bak,
        plan(data, {{"A", tmp.filePath("A")}}), first.manifest,
        LinkMethod::Copy);

    check("nothing is kept on an unknown source",
          second.kept == 0 && second.relinked == 1,
          QStringLiteral("kept=%1 relinked=%2")
              .arg(second.kept).arg(second.relinked));
    check("so the file is laid down again",
          readAll(data + "/meshes/x.nif") == "A",
          readAll(data + "/meshes/x.nif"));
    check("and the fresh manifest does record where it came from",
          !second.manifest.files.isEmpty()
              && second.manifest.files.first().source
                     == tmp.filePath("A/meshes/x.nif"),
          second.manifest.files.isEmpty()
              ? QStringLiteral("(empty)") : second.manifest.files.first().source);
}

} // namespace deploy_section

static void run_bethesda_deploy()
{
    std::cout << "=== bethesda_deploy tests ===\n";
    deploy_section::testLastWriterWins();
    deploy_section::testDestSubdirRoutesBareFiles();
    deploy_section::testVanillaBackupRestore();
    deploy_section::testUndeployNoVanilla();
    deploy_section::testNestedAndCopyMethod();
    deploy_section::testManifestRoundTrip();
    deploy_section::testSourceFingerprint();
    deploy_section::testMissingGameExe();
    deploy_section::testExistingSpelling();
    deploy_section::testOneSpellingPerPath();
    deploy_section::testRedeployMergesOldTwins();
    deploy_section::testRedeployKeepsWhatDidNotChange();
    deploy_section::testRedeployRemovesDroppedMod();
    deploy_section::testRepairRelinksEverything();
    deploy_section::testRedeployRelinksANewWinner();
    deploy_section::testManifestWithNoSourceRelinks();
    deploy_section::testFollowMovedGame();
}

namespace loadorder_section {
using namespace bethesda_loadorder;

static void touch(const QString &p, const QByteArray &b = "x")
{
    QDir().mkpath(QFileInfo(p).absolutePath());
    QFile f(p);
    if (f.open(QIODevice::WriteOnly)) { f.write(b); f.close(); }
}

static void testMastersFirst()
{
    std::cout << "\n[mastersFirst: .esm/.esl before .esp, order stable]\n";
    const QStringList in{"B.esp", "Core.esm", "A.esp", "Light.esl", "Base.esm"};
    const QStringList out = mastersFirst(in);
    check("masters/esl float to the front in original relative order",
          out == QStringList({"Core.esm", "Light.esl", "Base.esm", "B.esp", "A.esp"}),
          out.join(','));
    check("case-insensitive master detection",
          mastersFirst({"a.ESP", "b.EsM"}) == QStringList({"b.EsM", "a.ESP"}));
}

// The Fallout 4 list of 2026-10-19, cut down: Vehicle Overhaul Continued's
// Boston PD add-on needs a police mod nobody installed, and three plugins sat
// ahead of their own masters.
static void testSettle()
{
    std::cout << "\n[settle: missing masters held back, masters before their plugins]\n";
    const QStringList active = {
        "VehicleOverhaulContinued.esp", "VehicleOverhaulContinued_BostonPoliceDepartment.esp",
        "IAF - Far Harbor & Nuka World.esp", "ImmersiveAnimationFramework.esp",
        "Adaptive Combat Tactics - DLC.esp", "Unrelated.esp", "Adaptive Combat Tactics.esp"};
    const QHash<QString, QStringList> masters = {
        {"vehicleoverhaulcontinued.esp", {"Fallout4.esm"}},
        {"vehicleoverhaulcontinued_bostonpolicedepartment.esp",
         {"Fallout4.esm", "Boston_Police_Department.esp", "VehicleOverhaulContinued.esp"}},
        {"iaf - far harbor & nuka world.esp",
         {"Fallout4.esm", "DLCCoast.esm", "ImmersiveAnimationFramework.esp"}},
        {"immersiveanimationframework.esp", {"Fallout4.esm"}},
        {"adaptive combat tactics - dlc.esp", {"Fallout4.esm", "Adaptive Combat Tactics.esp"}},
        {"adaptive combat tactics.esp", {"Fallout4.esm"}},
    };
    QSet<QString> present = {"fallout4.esm", "dlccoast.esm"};   // the game's own
    for (const QString &p : active) present.insert(p.toLower());

    const Settled s = settle(active, masters, present);
    check("the add-on for a mod that is not there is held back",
          s.held.size() == 1
              && s.held.first().plugin == "VehicleOverhaulContinued_BostonPoliceDepartment.esp"
              && s.held.first().missing == QStringList{"Boston_Police_Department.esp"},
          s.held.isEmpty() ? QString() : s.held.first().missing.join(", "));
    const QStringList want = {
        "VehicleOverhaulContinued.esp", "ImmersiveAnimationFramework.esp",
        "IAF - Far Harbor & Nuka World.esp", "Adaptive Combat Tactics.esp",
        "Adaptive Combat Tactics - DLC.esp", "Unrelated.esp"};
    check("each plugin right after its masters, the rest in the user's order",
          s.order == want, s.order.join(" | "), want.join(" | "));

    // Holding one back strands what needs it.
    const Settled chain = settle({"B.esp", "C.esp", "D.esp"},
                                 {{"b.esp", {"A.esp"}}, {"c.esp", {"B.esp"}}},
                                 {"b.esp", "c.esp", "d.esp"});   // A.esp is in no file
    check("a chain falls with its first link",
          chain.order == QStringList{"D.esp"} && chain.held.size() == 2
              && chain.held[0].missing == QStringList{"A.esp"}
              && chain.held[0].heldMasters.isEmpty()
              && chain.held[1].missing.isEmpty()
              && chain.held[1].heldMasters == QStringList{"B.esp"},
          chain.order.join(" | "));
    // B.esp is a file in Data/: what C lacks is that B was left out, not
    // that B is not installed, and the summary says which.
    const Settled mixed = settle({"U.esp", "G.esp"},
                                 {{"u.esp", {"Skyrim.esm"}},
                                  {"g.esp", {"Skyrim.esm", "U.esp"}}},
                                 {"u.esp", "g.esp"});
    check("missing files and masters left out too are told apart",
          mixed.held.size() == 2
              && mixed.held[1].missing == QStringList{"Skyrim.esm"}
              && mixed.held[1].heldMasters == QStringList{"U.esp"});

    // Present in Data/ but not in this list (put there by hand, or the
    // game's own) satisfies a master: dropping a working mod on a guess is
    // worse than what this prevents.
    const Settled byHand = settle({"Patch.esp"}, {{"patch.esp", {"Manual.esp"}}},
                                  {"patch.esp", "manual.esp"});
    check("a master anywhere in Data/ counts", byHand.held.isEmpty()
                                                   && byHand.order == QStringList{"Patch.esp"});
    check("an unreadable header moves and holds nothing",
          settle({"X.esp", "Y.esp"}, {}, {}).order == QStringList({"X.esp", "Y.esp"}));
    const Settled loop = settle({"A.esp", "B.esp"},
                                {{"a.esp", {"B.esp"}}, {"b.esp", {"A.esp"}}},
                                {"a.esp", "b.esp"});
    check("two files naming each other neither hang nor vanish",
          loop.held.isEmpty() && loop.order.size() == 2, loop.order.join(" | "));
    check("masters match whatever their case",
          settle({"p.esp"}, {{"p.esp", {"FALLOUT4.ESM"}}}, {"fallout4.esm", "p.esp"})
              .held.isEmpty());
}

static void testPluginsTxt()
{
    std::cout << "\n[pluginsTxtContent: CRLF, no '*' prefix, order preserved]\n";
    const QString body = pluginsTxtContent({"Oblivion.esm", "Mod.esp"});
    check("exact CRLF body", body == QStringLiteral("Oblivion.esm\r\nMod.esp\r\n"),
          QString(body).replace("\r", "\\r").replace("\n", "\\n"));
    check("empty list -> empty body", pluginsTxtContent({}).isEmpty());
}

static void testAsteriskPluginsTxt()
{
    std::cout << "\n[asteriskPluginsTxtContent: '*'-prefixed, CRLF, order]\n";
    const QString body = asteriskPluginsTxtContent({"Core.esm", "Mod.esp"});
    check("each line '*'-prefixed, CRLF",
          body == QStringLiteral("*Core.esm\r\n*Mod.esp\r\n"),
          QString(body).replace("\r", "\\r").replace("\n", "\\n"));
    check("empty list -> empty body", asteriskPluginsTxtContent({}).isEmpty());
}

static void testTimestampOrder()
{
    std::cout << "\n[applyTimestampOrder: ascending mtimes, missing -> error]\n";
    QTemporaryDir tmp;
    touch(tmp.filePath("Core.esm"));
    touch(tmp.filePath("First.esp"));
    touch(tmp.filePath("Second.esp"));

    const qint64 base = 1000000000000LL;   // 2001, well in the past
    const QStringList order{"Core.esm", "First.esp", "Second.esp"};
    const StampResult r = applyTimestampOrder(tmp.path(), order, base, 2000);

    check("all three stamped", r.stamped == 3, QString::number(r.stamped));
    check("no errors", r.errors.isEmpty(), r.errors.join(','));

    auto mtime = [&](const QString &n) {
        return QFileInfo(tmp.filePath(n)).lastModified().toMSecsSinceEpoch();
    };
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    check("first plugin stamped into the past (not left at creation time)",
          mtime("Core.esm") < now - 1000000000LL);
    check("load order is strictly ascending in mtime",
          mtime("Core.esm") < mtime("First.esp")
              && mtime("First.esp") < mtime("Second.esp"),
          QString("%1 < %2 < %3").arg(mtime("Core.esm"))
              .arg(mtime("First.esp")).arg(mtime("Second.esp")));

    const StampResult r2 = applyTimestampOrder(tmp.path(), {"Ghost.esp"}, base, 2000);
    check("missing file reported as an error", r2.errors == QStringList{"Ghost.esp"});
    check("missing file not counted as stamped", r2.stamped == 0);
}
// Oblivion Remastered's list, as measured on a Steam install: the base game
// and the remaster's own plugins, CRLF. Written over with only the mods'
// plugins, the game loses these.
static const QString kRemasterPlugins = QStringLiteral(
    "Oblivion.esm\r\nDLCBattlehornCastle.esp\r\nDLCShiveringIsles.esp\r\n"
    "Knights.esp\r\nAltarESPMain.esp\r\nAltarDeluxe.esp\r\nAltarESPLocal.esp\r\n");

static void testMergedPluginsTxtKeepsTheGame()
{
    std::cout << "\n[mergedPluginsTxtContent: mods added after the game's own list]\n";
    const QString body = mergedPluginsTxtContent(kRemasterPlugins, {"Mod.esp", "Base.esm"});
    const QStringList lines = body.split(QStringLiteral("\r\n"), Qt::SkipEmptyParts);
    check("every line the game shipped is still there, first, in its order",
          lines.mid(0, 7) == kRemasterPlugins.split(QStringLiteral("\r\n"), Qt::SkipEmptyParts),
          lines.join(','));
    check("the mods follow, masters first",
          lines.mid(7) == QStringList({"Base.esm", "Mod.esp"}), lines.join(','));
    check("CRLF throughout, like the file the game writes",
          body.endsWith(QStringLiteral("\r\n")) && !body.contains(QStringLiteral("\r\r")));
}

static void testMergedPluginsTxtNoDuplicates()
{
    std::cout << "\n[mergedPluginsTxtContent: a plugin already listed is not repeated]\n";
    const QString body = mergedPluginsTxtContent(kRemasterPlugins,
                                                 {"knights.esp", "New.esp"});
    check("Knights.esp once, where the game had it",
          body.count(QStringLiteral("nights.esp"), Qt::CaseInsensitive) == 1);
    check("the new one appended", body.endsWith(QStringLiteral("New.esp\r\n")));
    check("LF-only input reads the same",
          mergedPluginsTxtContent(QStringLiteral("Oblivion.esm\nKnights.esp\n"), {"A.esp"})
              == QStringLiteral("Oblivion.esm\r\nKnights.esp\r\nA.esp\r\n"));
}

// The Skyrim list of 2026-10-25, cut down: the game was uninstalled, so
// every plugin needs Skyrim.esm, and two needed USSEP, itself left out.
static void testMissingMasters()
{
    std::cout << "\n[missingMasters: each missing file once, with what needs it]\n";
    const QList<Held> held = {
        {"HFs_WhiterunBridges_REDONE.esp", {"Skyrim.esm"}, {}},
        {"unofficial skyrim special edition patch.esp",
         {"Skyrim.esm", "Update.esm", "ccbgssse001-fish.esm"}, {}},
        {"Grand Solitude.esp", {"Skyrim.esm", "Update.esm", "ccBGSSSE001-Fish.esm"},
         {"unofficial skyrim special edition patch.esp"}},
        {"Lively Farms.esp", {}, {"Unofficial Skyrim Special Edition Patch.esp"}},
        {"Quest Shortened V2.esp", {"Skyrim.esm", "Update.esm"}, {}},
    };
    const QList<MissingMaster> files = missingMasters(held);
    QStringList got;
    for (const MissingMaster &m : files) got << m.master + "=" + QString::number(m.neededBy.size());
    check("most-needed first, a held master never listed as missing",
          got == QStringList({"Skyrim.esm=5", "Update.esm=4", "ccbgssse001-fish.esm=3"}),
          got.join(" | "));
    check("a plugin held only through USSEP counts under what USSEP lacks",
          !files.isEmpty() && files[0].neededBy.contains("Lively Farms.esp"));
    check("the plugins in the held list's order",
          !files.isEmpty() && files[0].neededBy.first() == "HFs_WhiterunBridges_REDONE.esp");
    check("one file however it is spelled",
          files.size() == 3 && files[2].neededBy.size() == 3);

    const QList<Held> pair = {{"A.esp", {"X.esm"}, {"B.esp"}}, {"B.esp", {}, {"A.esp"}}};
    const QList<MissingMaster> loop = missingMasters(pair);
    check("two held plugins naming each other end, both under the missing file",
          loop.size() == 1 && loop[0].neededBy == QStringList({"A.esp", "B.esp"}));
    check("nothing held, nothing missing", missingMasters({}).isEmpty());
}

} // namespace loadorder_section

static void run_bethesda_loadorder()
{
    std::cout << "=== bethesda_loadorder tests ===\n";
    loadorder_section::testMastersFirst();
    loadorder_section::testSettle();
    loadorder_section::testMissingMasters();
    loadorder_section::testPluginsTxt();
    loadorder_section::testAsteriskPluginsTxt();
    loadorder_section::testTimestampOrder();
    loadorder_section::testMergedPluginsTxtKeepsTheGame();
    loadorder_section::testMergedPluginsTxtNoDuplicates();
}

// -- root_routes: what goes outside Data/ ---------------------------------------

namespace routes_section {

static void touch(const QString &p)
{
    QDir().mkpath(QFileInfo(p).absolutePath());
    QFile f(p);
    if (f.open(QIODevice::WriteOnly)) { f.write("x"); f.close(); }
}

static const root_routes::Routes kRemaster{
    QStringLiteral("OblivionRemastered/Content/Paks/~mods"),
    QStringLiteral("OblivionRemastered/Binaries/Win64/OBSE"),
    {}, {}};   // no loose-file rule for this game

static void testPaksLandInModsWhereverShipped()
{
    std::cout << "\n[root_routes: pak parts go to ~mods from any depth]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/OblivionRemastered/Content/Paks/~mods/Better_P.pak");
    touch(mod + "/OblivionRemastered/Content/Paks/~mods/Better_P.ucas");
    touch(mod + "/OblivionRemastered/Content/Paks/~mods/Better_P.utoc");
    touch(mod + "/readme.txt");
    const auto src = root_routes::sourcesFor("Better", mod, kRemaster);
    check("one source for the folder they sit in", src.size() == 1);
    check("all three parts, and nothing else",
          !src.isEmpty() && src[0].onlyFiles
              == QStringList({"Better_P.pak", "Better_P.ucas", "Better_P.utoc"}),
          src.isEmpty() ? QString() : src[0].onlyFiles.join(','));
    check("into ~mods", !src.isEmpty() && src[0].destSubdir == kRemaster.pakModsSubdir);
    check("a pak-only mod has nothing for Data/",
          root_routes::onlyRoutedContent(mod, kRemaster));

    QTemporaryDir t2;
    touch(t2.filePath("mod/Loose_P.pak"));
    const auto loose = root_routes::sourcesFor("Loose", t2.filePath("mod"), kRemaster);
    check("a pak at the mod's top level goes to ~mods too",
          loose.size() == 1 && loose[0].destSubdir == kRemaster.pakModsSubdir);
}

// Mafia: The Old Country overlays its install folder and routes paks in the
// same pass, so the overlay has to be told which files the pak sources place.
// Unclaimed, a pak already in ~mods went there twice and a bare one was also
// overlaid at the install root.
static void testPakPartsAreClaimedForTheOverlay()
{
    std::cout << "\n[root_routes: an overlay skips the pak parts it routed]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/Bare_P.pak");
    touch(mod + "/MafiaTheOldCountry/Content/Paks/~mods/Deep_P.utoc");
    touch(mod + "/MafiaTheOldCountry/Binaries/Win64/dwmapi.dll");
    const root_routes::Routes routes{
        QStringLiteral("MafiaTheOldCountry/Content/Paks/~mods"), {}, {}, {}};
    QStringList claimed;
    const auto  src = root_routes::sourcesFor("Mod", mod, routes, &claimed);
    check("both parts routed, the bare one and the one already in place", src.size() == 2,
          QString::number(src.size()));
    claimed.sort();
    check("and both claimed, nothing else",
          claimed == QStringList({"Bare_P.pak",
                                  "MafiaTheOldCountry/Content/Paks/~mods/Deep_P.utoc"}),
          claimed.join(','));
}

static void testLogicModsKeepTheirFolder()
{
    std::cout << "\n[root_routes: UE4SS blueprint paks go to LogicMods]\n";
    QTemporaryDir t;
    touch(t.filePath("mod/LogicMods/Bp.pak"));
    const auto src = root_routes::sourcesFor("Bp", t.filePath("mod"), kRemaster);
    check("LogicMods, beside ~mods",
          src.size() == 1
              && src[0].destSubdir == QStringLiteral("OblivionRemastered/Content/Paks/LogicMods"),
          src.isEmpty() ? QString() : src[0].destSubdir);
}

static void testObsePluginsLeaveData()
{
    std::cout << "\n[root_routes: an OBSE/ folder goes to Binaries/Win64/OBSE]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/OBSE/Plugins/Thing.dll");
    touch(mod + "/Thing.esp");
    const auto src = root_routes::sourcesFor("Thing", mod, kRemaster);
    check("the folder, whole, under the extender's own",
          src.size() == 1 && src[0].dir == QDir(mod).filePath("OBSE")
              && src[0].onlyFiles.isEmpty() && src[0].destSubdir == kRemaster.extenderPluginsSubdir);
    check("a mod with a plugin still has something for Data/",
          !root_routes::onlyRoutedContent(mod, kRemaster));
}

// Oblivion Remastered routed paks, OBSE plugins and LogicMods from the day
// it was added and never declared ue4ssModsSubdir, so its Lua mods were
// deployed into Data/ as loose files and read by nothing.
//
// Built through forAdapter, not through a Routes literal like kRemaster
// above: a literal spells the answer out itself, so it cannot catch an
// adapter that says nothing, which is exactly how the gap survived.
static void testOblivionRemasteredRoutesScriptMods()
{
    std::cout << "\n[root_routes: Oblivion Remastered script mods reach ue4ss/Mods]\n";
    const GameAdapter *a = GameAdapterRegistry::find(QStringLiteral("oblivionremastered"));
    check("the adapter is registered", a != nullptr);
    if (!a) return;
    const root_routes::Routes routes = root_routes::forAdapter(a);

    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/TamrielTweaks/Scripts/main.lua");
    touch(mod + "/BinaryThing/dlls/main.dll");
    touch(mod + "/Docs/readme.txt");      // neither marker: not a script mod

    QHash<QString, QString> dest;
    for (const auto &s : root_routes::sourcesFor("Tweaks", mod, routes))
        dest.insert(QFileInfo(s.dir).fileName(), s.destSubdir);

    const QString base = QStringLiteral("OblivionRemastered/Binaries/Win64/ue4ss/Mods");
    check("a Lua mod keeps its own name under ue4ss/Mods, which is what mods.txt says",
          dest.value(QStringLiteral("TamrielTweaks")) == base + "/TamrielTweaks",
          dest.value(QStringLiteral("TamrielTweaks")));
    check("and a dll one goes the same way",
          dest.value(QStringLiteral("BinaryThing")) == base + "/BinaryThing",
          dest.value(QStringLiteral("BinaryThing")));
    check("a folder with neither marker is left for the Data/ fallback",
          !dest.contains(QStringLiteral("Docs")));
}

// Pak mods and script mods are two folders of ONE Unreal install, so a game
// managing both has to name the same project in each. Getting one wrong is
// invisible: the deploy reports success and the files sit where the engine
// never looks, which is the shape of the bug above.
static void testUe4ssAndPaksShareTheProject()
{
    std::cout << "\n[adapters: pak mods and script mods agree on the project]\n";
    QStringList disagree;
    for (const GameAdapter *g : GameAdapterRegistry::all()) {
        const QString pak = g->pakModsSubdir(), ue4 = g->ue4ssModsSubdir();
        if (pak.isEmpty() || ue4.isEmpty()) continue;
        if (pak.section(QLatin1Char('/'), 0, 0) != ue4.section(QLatin1Char('/'), 0, 0))
            disagree << QStringLiteral("%1 (%2 vs %3)").arg(g->id(), pak, ue4);
    }
    check("every game managing both points them at one project folder",
          disagree.isEmpty(), disagree.join(QStringLiteral("; ")));
}

// mods.txt is written by whichever deploy pass carries the routed sources:
// the game-root pass for a game that deploys into a Data/ of its own, the
// Data/ pass for an overlaid one. The second is only right while an overlaid
// game's Data/ IS its game root, and that is what let a single call serve
// Avowed and both Silent Hills - until Oblivion Remastered, the first UE4SS
// game that is not an overlay, was given the folder and its file was looked
// for five directories below the root, never found, and would have been
// rewritten without UE4SS's own entries. An overlaid game with a Data/ under
// the root would put this back, in silence.
static void testUe4ssOverlayGamesKeepDataAtTheRoot()
{
    std::cout << "\n[adapters: an overlaid UE4SS game deploys at its game root]\n";
    QStringList astray;
    for (const GameAdapter *g : GameAdapterRegistry::all()) {
        if (g->ue4ssModsSubdir().isEmpty() || !g->overlayDeploy()) continue;
        if (g->gameRootFromData() != QStringLiteral("."))
            astray << QStringLiteral("%1 (root is %2 from its data dir)")
                          .arg(g->id(), g->gameRootFromData());
    }
    check("every overlaid one writes mods.txt against the root it deploys into",
          astray.isEmpty(), astray.join(QStringLiteral("; ")));
}

static void testOtherGamesRouteNothing()
{
    std::cout << "\n[root_routes: games without routes are untouched]\n";
    QTemporaryDir t;
    touch(t.filePath("mod/SKSE/Plugins/x.dll"));
    touch(t.filePath("mod/x.pak"));
    check("no routes, no sources", root_routes::sourcesFor("x", t.filePath("mod"), {}).isEmpty());
    check("and the Data/ fallback is not suppressed",
          !root_routes::onlyRoutedContent(t.filePath("mod"), {}));
}

// Half-Life 2 (Source): the engine reads mods from hl2/custom/*, so the mod
// goes whole under one folder of ours there, a bare .vpk into custom/ itself,
// and what the author put under one of the game's own folders stays put.
static const root_routes::Routes kSource{
    {}, {}, QStringLiteral("hl2/custom"), {},
    {"hl2", "episodic", "ep2", "bin", "platform"}, {QStringLiteral(".vpk")},
    QStringLiteral("hl2/custom/nerevarine"), {QStringLiteral("gameinfo.txt")}};

static void testContentRouteSplitsASourceMod()
{
    std::cout << "\n[root_routes: a Source mod goes under custom/nerevarine, its own trees stay]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/materials/models/x.vtf");
    touch(mod + "/Mine.vpk");
    touch(mod + "/hl2/custom/Shipped/models/y.mdl");
    touch(mod + "/MyGame/gameinfo.txt");
    touch(mod + "/readme.txt");
    QStringList claimed;
    const auto  src  = root_routes::sourcesFor("Mod", mod, kSource, &claimed);
    const auto  dest = root_routes::destinations(mod, kSource);
    check("the loose tree lands under the content folder",
          dest.value("materials/models/x.vtf") == "hl2/custom/nerevarine/materials/models/x.vtf",
          dest.value("materials/models/x.vtf"));
    check("the bare .vpk lands in custom/ itself",
          dest.value("mine.vpk") == "hl2/custom/mine.vpk", dest.value("mine.vpk"));
    check("the author's own hl2/custom/ tree stays where it is",
          dest.value("hl2/custom/shipped/models/y.mdl") == "hl2/custom/shipped/models/y.mdl",
          dest.value("hl2/custom/shipped/models/y.mdl"));
    check("a folder with a gameinfo.txt is a game of its own and stays at the root",
          dest.value("mygame/gameinfo.txt") == "mygame/gameinfo.txt",
          dest.value("mygame/gameinfo.txt"));
    check("a top-level file goes with the content",
          dest.value("readme.txt") == "hl2/custom/nerevarine/readme.txt",
          dest.value("readme.txt"));
    check("five files, five destinations, nothing twice", dest.size() == 5,
          QString::number(dest.size()));
    claimed.sort();
    check("everything is claimed, so the overlay has nothing left",
          claimed == QStringList({"Mine.vpk", "MyGame/gameinfo.txt",
                                  "hl2/custom/Shipped/models/y.mdl",
                                  "materials/models/x.vtf", "readme.txt"}),
          claimed.join(','));
    // The sources behind it: the .vpk's, one per tree that stays, and the
    // remainder, which skips exactly what the others place.
    check("four sources", src.size() == 4, QString::number(src.size()));
    const auto rest = std::find_if(src.cbegin(), src.cend(), [&](const auto &s) {
        return s.destSubdir == kSource.looseContentSubdir;
    });
    check("the remainder is the mod folder itself", rest != src.cend() && rest->dir == mod);
    if (rest != src.cend()) {
        QStringList skip = rest->skipRels;
        skip.sort();
        check("skipping the .vpk and the trees that stay",
              skip == QStringList({"Mine.vpk", "MyGame/gameinfo.txt",
                                   "hl2/custom/Shipped/models/y.mdl"}),
              skip.join(','));
    }
}

// Half-Life (GoldSrc): the same rule with valve_addon/ as the folder and a
// liblist.gam as the mark of a mod that is a game of its own.
static const root_routes::Routes kGoldSrc{
    {}, {}, {}, {}, {"valve", "valve_hd", "platform"}, {},
    QStringLiteral("valve_addon"), {QStringLiteral("liblist.gam")}};

static void testContentRouteForGoldSrc()
{
    std::cout << "\n[root_routes: a Half-Life mod goes under valve_addon, valve/ and a mod folder stay]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/models/player.mdl");
    touch(mod + "/valve/sprites/muzzle.spr");
    touch(mod + "/mymod/LIBLIST.GAM");
    touch(mod + "/mymod/maps/m1.bsp");
    touch(mod + "/pak0.pak");
    const auto dest = root_routes::destinations(mod, kGoldSrc);
    check("a bare asset tree goes under valve_addon",
          dest.value("models/player.mdl") == "valve_addon/models/player.mdl",
          dest.value("models/player.mdl"));
    check("the author's valve/ tree stays on valve/",
          dest.value("valve/sprites/muzzle.spr") == "valve/sprites/muzzle.spr",
          dest.value("valve/sprites/muzzle.spr"));
    check("a folder with a liblist.gam, however spelled, stays at the root, whole",
          dest.value("mymod/liblist.gam") == "mymod/liblist.gam"
              && dest.value("mymod/maps/m1.bsp") == "mymod/maps/m1.bsp",
          dest.value("mymod/maps/m1.bsp"));
    check("a GoldSrc pak is content like any other, not an Unreal pak",
          dest.value("pak0.pak") == "valve_addon/pak0.pak", dest.value("pak0.pak"));
    // And a game with no such rule is as it was: the whole mod is the
    // overlay's, nothing routed, nothing claimed.
    QStringList claimed;
    check("without the rule nothing is routed",
          root_routes::sourcesFor("x", mod, {}, &claimed).isEmpty() && claimed.isEmpty());
}

// The Witcher 3: a mod is a folder of its own under mods/, named mod<Name>
// because the loader ignores one that is not, and a DLC-shaped one lives
// under dlc/. Mods ship either the whole path or just their own folder.
static const root_routes::Routes kWitcher3{
    {}, {}, {}, {}, {"mods", "dlc", "bin", "content"}, {}, {}, {},
    {{"mod", "mods"}, {"dlc", "dlc"}}};

static void testFolderPrefixRoutes()
{
    std::cout << "\n[root_routes: a Witcher 3 mod folder goes under mods/, keeping its name]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/modFoo/content/blob0.bundle");
    touch(mod + "/dlcRoach/content/x.bundle");
    touch(mod + "/bin/x64/plugins/thing.dll");
    touch(mod + "/readme.txt");
    QStringList claimed;
    const auto  src  = root_routes::sourcesFor("Foo", mod, kWitcher3, &claimed);
    const auto  dest = root_routes::destinations(mod, kWitcher3);
    check("the mod folder keeps its own name under mods/",
          dest.value("modfoo/content/blob0.bundle") == "mods/modfoo/content/blob0.bundle",
          dest.value("modfoo/content/blob0.bundle"));
    check("and a dlc one under dlc/",
          dest.value("dlcroach/content/x.bundle") == "dlc/dlcroach/content/x.bundle",
          dest.value("dlcroach/content/x.bundle"));
    check("what the game's own folders hold is left where it is",
          !dest.contains("bin/x64/plugins/thing.dll") && !dest.contains("readme.txt"));
    check("two sources, one per routed folder", src.size() == 2,
          QString::number(src.size()));
    claimed.sort();
    check("both routed trees are claimed, so the overlay skips them",
          claimed == QStringList({"dlcRoach/content/x.bundle", "modFoo/content/blob0.bundle"}),
          claimed.join(','));

    // The author shipped the whole path: mods/modBar overlays exactly where
    // it belongs, and "mods" must not be read as a folder starting with "mod".
    QTemporaryDir t2;
    const QString whole = t2.filePath("mod");
    touch(whole + "/mods/modBar/content/blob0.bundle");
    touch(whole + "/dlc/dlcBar/x.bundle");
    QStringList claimed2;
    check("a mod shipping mods/ and dlc/ is routed nowhere",
          root_routes::sourcesFor("Bar", whole, kWitcher3, &claimed2).isEmpty()
              && claimed2.isEmpty());

    // And a game without the rule is untouched by it.
    QTemporaryDir t3;
    touch(t3.filePath("mod/modFoo/content/blob0.bundle"));
    check("no prefix routes, no sources",
          root_routes::sourcesFor("Foo", t3.filePath("mod"), {}).isEmpty());
}

// Cyberpunk: the engine reads .archive only from archive/pc/mod, and the
// commonest mod shape is a bare .archive with no folder at all. Deployed where
// it sits, that lands at the install root, which is not a load path - the
// Blade Runner overhaul that reported a clean deploy and changed nothing.
static const root_routes::Routes kCyberpunk{
    {},
    {},
    QStringLiteral("archive/pc/mod"),
    QStringLiteral("r6/scripts"),
    {"archive", "r6", "red4ext", "mods", "bin", "engine"}};

// Far Cry 4: the Dunia engine reads .fat/.dat archive pairs from data_win32
// only, and a bare patch.fat + patch.dat is the commonest shape a replacement
// mod comes in.
static const root_routes::Routes kFarCry4{
    {},
    {},
    QStringLiteral("data_win32"),
    {},
    {"data_win32", "bin", "support"},
    {QStringLiteral(".fat"), QStringLiteral(".dat")}};

static void testLooseFatDatPairGoesToDataWin32()
{
    std::cout << "\n[root_routes: a bare patch.fat/.dat pair goes to data_win32]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/patch.fat");
    touch(mod + "/patch.dat");
    touch(mod + "/readme.txt");
    QStringList claimed;
    const auto  src = root_routes::sourcesFor("Patch", mod, kFarCry4, &claimed);
    check("one source, since both halves sit in the one folder", src.size() == 1,
          QString::number(src.size()));
    check("both named, and aimed at data_win32",
          !src.isEmpty() && src[0].onlyFiles == QStringList({"patch.dat", "patch.fat"}) &&
              src[0].destSubdir == QStringLiteral("data_win32"),
          src.isEmpty() ? QString() : src[0].destSubdir);
    claimed.sort();
    check("both claimed, so the overlay pass skips them",
          claimed == QStringList({"patch.dat", "patch.fat"}), claimed.join(','));
    // The readme is not routed: the overlay leaves it at the install root,
    // where Mafia III's lands too, and nothing reads it either way.
}

static void testAModShippingDataWin32IsLeftAlone()
{
    std::cout << "\n[root_routes: a mod that already ships data_win32/ is untouched]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/data_win32/patch.fat");
    touch(mod + "/data_win32/patch.dat");
    QStringList claimed;
    const auto  src = root_routes::sourcesFor("Good", mod, kFarCry4, &claimed);
    check("nothing is routed - the overlay already places it right",
          src.isEmpty() && claimed.isEmpty(), QString::number(src.size()));

    // Wrapped one folder too deep, which the overlay alone would place at
    // <install>/Extra/data_win32 - not a load path.
    QTemporaryDir t2;
    const QString wrapped = t2.filePath("mod");
    touch(wrapped + "/Extra/data_win32/patch.fat");
    const auto deep = root_routes::sourcesFor("Deep", wrapped, kFarCry4);
    check("but a wrapped copy is pulled up to data_win32",
          deep.size() == 1 && deep[0].destSubdir == QStringLiteral("data_win32"),
          deep.isEmpty() ? QString() : deep[0].destSubdir);
}

static void testLooseArchiveIsRoutedToTheModFolder()
{
    std::cout << "\n[root_routes: a bare .archive goes to archive/pc/mod]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/Blade_Runner_2077.archive");
    QStringList claimed;
    const auto src = root_routes::sourcesFor("Blade", mod, kCyberpunk, &claimed);
    check("one source for it", src.size() == 1, QString::number(src.size()));
    check("named, and aimed at archive/pc/mod",
          !src.isEmpty() && src[0].onlyFiles == QStringList({"Blade_Runner_2077.archive"})
              && src[0].destSubdir == QStringLiteral("archive/pc/mod"),
          src.isEmpty() ? QString() : src[0].destSubdir);
    check("and claimed, so the overlay pass skips it",
          claimed == QStringList({"Blade_Runner_2077.archive"}), claimed.join(','));
}

static void testAWellPackedArchiveIsLeftAlone()
{
    std::cout << "\n[root_routes: a mod that already ships archive/pc/mod is untouched]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/archive/pc/mod/Good.archive");
    QStringList claimed;
    const auto src = root_routes::sourcesFor("Good", mod, kCyberpunk, &claimed);
    check("nothing is routed", src.isEmpty() && claimed.isEmpty(),
          QString::number(src.size()));

    // Wrapped one folder too deep, which the overlay would place at
    // <install>/Extra/archive/pc/mod - still not a load path.
    QTemporaryDir t2;
    const QString wrapped = t2.filePath("mod");
    touch(wrapped + "/Extra/archive/pc/mod/Deep.archive");
    const auto src2 = root_routes::sourcesFor("Deep", wrapped, kCyberpunk);
    check("but a wrapped one is pulled back out",
          src2.size() == 1 && src2[0].destSubdir == QStringLiteral("archive/pc/mod"),
          QString::number(src2.size()));
}

static void testLooseRedscriptAndMixedMods()
{
    std::cout << "\n[root_routes: a loose .reds goes to r6/scripts, the rest overlays]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/tweak.reds");
    touch(mod + "/Mine.archive");
    touch(mod + "/bin/x64/plugins/thing/init.lua");   // CET, left to the overlay
    touch(mod + "/readme.txt");
    QStringList claimed;
    const auto src = root_routes::sourcesFor("Mix", mod, kCyberpunk, &claimed);
    check("two sources, one per kind", src.size() == 2, QString::number(src.size()));
    QStringList dests;
    for (const auto &d : src) dests << d.destSubdir;
    dests.sort();
    check("aimed at both folders",
          dests == QStringList({"archive/pc/mod", "r6/scripts"}), dests.join(','));
    claimed.sort();
    check("only those two files are claimed",
          claimed == QStringList({"Mine.archive", "tweak.reds"}), claimed.join(','));
}

// What 0.76 got wrong: every .reds, .archive and .xl not sitting exactly in its
// target folder was gathered into it by name. Script mods keep a folder each
// under r6/scripts, and most have a Main.reds; plugins bundle scripts beside
// their dll; a REDmod keeps its archives in its own folder. All of those were
// pulled out, and same-named files replaced one another with no word of it.
static void testFilesInTheGamesTreeStayWhereTheyAre()
{
    std::cout << "\n[root_routes: a file under the game's own folders is never moved]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/r6/scripts/ModA/Main.reds");
    touch(mod + "/r6/scripts/ModA/Sub/Config.reds");
    touch(mod + "/R6/Scripts/ModB/Main.reds");                    // another spelling
    touch(mod + "/red4ext/plugins/ArchiveXL/Bundle/Player.reds"); // a plugin's own
    touch(mod + "/red4ext/plugins/ArchiveXL/Bundle/Base.xl");
    touch(mod + "/mods/MyRedmod/archives/redmod.archive");
    touch(mod + "/archive/pc/patch/patch.archive");
    touch(mod + "/archive/pc/mod/Sub/deeper.archive");
    touch(mod + "/bin/x64/plugins/cyber_engine_tweaks/mods/Foo/data.archive");
    QStringList claimed;
    const auto  src = root_routes::sourcesFor("Tree", mod, kCyberpunk, &claimed);
    check("nothing is routed and nothing claimed", src.isEmpty() && claimed.isEmpty(),
          claimed.join(','));
}

static void testLooseScriptsKeepTheirFolders()
{
    std::cout << "\n[root_routes: loose scripts keep their folders under r6/scripts]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/MyMod/Main.reds");
    touch(mod + "/MyMod/Sub/Config.reds");
    touch(mod + "/Other/Main.reds");
    touch(mod + "/Other/thing.archive");
    QStringList claimed;
    const auto  src = root_routes::sourcesFor("Loose", mod, kCyberpunk, &claimed);
    QStringList got;
    for (const auto &d : src)
        got << QDir(mod).relativeFilePath(d.dir) + " -> " + d.destSubdir + " [" +
                   d.onlyFiles.join(',') + "]";
    check("each script folder goes under r6/scripts as it is, so the two Main.reds "
          "stay two files; the archive goes into archive/pc/mod itself",
          got == QStringList({"Other -> archive/pc/mod [thing.archive]",
                              "MyMod -> r6/scripts/MyMod [Main.reds]",
                              "MyMod/Sub -> r6/scripts/MyMod/Sub [Config.reds]",
                              "Other -> r6/scripts/Other [Main.reds]"}),
          got.join(" | "));
    check("all four are claimed", claimed.size() == 4, claimed.join(','));

    // The right path inside a wrapper: sent to it, with what is below kept.
    QTemporaryDir t2;
    const QString wrapped = t2.filePath("mod");
    touch(wrapped + "/Extra/r6/scripts/ModA/Sub/x.reds");
    const auto src2 = root_routes::sourcesFor("Wrapped", wrapped, kCyberpunk);
    check("a wrapped r6/scripts tree keeps its shape below r6/scripts",
          src2.size() == 1 &&
              src2[0].destSubdir == QStringLiteral("r6/scripts/ModA/Sub") &&
              src2[0].onlyFiles == QStringList({"x.reds"}),
          src2.isEmpty() ? QString() : src2[0].destSubdir);

    // A wrapped plugin is not ours to guess at: its script is not gathered.
    QTemporaryDir t3;
    const QString plugin = t3.filePath("mod");
    touch(plugin + "/Extra/red4ext/plugins/X/Scripts/x.reds");
    check("a script under a wrapped game folder is left where it is",
          root_routes::sourcesFor("Plugin", plugin, kCyberpunk).isEmpty());
}

// Mafia III keeps each .sds in a folder of its own under sds_retail/, and many
// mods ship just the file. Overlaid where it sits, a bare tables.sds lands at
// the install root, which the game never reads, and the deploy reports success.
// The game's own tree says where each name goes.
static void testGameHomesByName()
{
    std::cout << "\n[root_routes: where the game keeps each .sds, by name]\n";
    QTemporaryDir t;
    const QString game = t.filePath("Mafia III");
    touch(game + "/SDS_Retail/tables/tables.sds"); // the disk's own spelling
    touch(game + "/SDS_Retail/city/City_A.sds");
    touch(game + "/SDS_Retail/one/shared.sds");
    touch(game + "/SDS_Retail/two/shared.sds"); // kept twice: ambiguous
    touch(game + "/SDS_Retail/tables/readme.txt");
    touch(game + "/elsewhere.sds"); // not under sds_retail/
    const auto homes = root_routes::homesByName(game, "sds_retail", ".sds");
    check("found under the folder whatever its case, keyed by lowercased name",
          homes.value("tables.sds") == QStringLiteral("SDS_Retail/tables") &&
              homes.value("city_a.sds") == QStringLiteral("SDS_Retail/city"),
          homes.value("tables.sds") + " | " + homes.value("city_a.sds"));
    check("a name kept in two folders is left out", !homes.contains("shared.sds"));
    check("only the suffix, only under the folder", homes.size() == 2,
          QString::number(homes.size()));
    check(
        "no such folder, no homes",
        root_routes::homesByName(t.filePath("nothing"), "sds_retail", ".sds").isEmpty());
}

static const QHash<QString, QString> kSdsHomes{
    {QStringLiteral("tables.sds"), QStringLiteral("sds_retail/tables")},
    {QStringLiteral("city_a.sds"), QStringLiteral("sds_retail/city")},
};

static bethesda_deploy::DeploySource wholeFolder(const QString &label, const QString &dir)
{
    return {label, dir, {}, {}, {}};
}

static void testLooseSdsGoesHome()
{
    std::cout << "\n[root_routes: a loose .sds goes where the game keeps it]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/Tables.SDS"); // as the mod spells it
    touch(mod + "/Extras/city_a.sds");
    touch(mod + "/readme.txt");
    const QString next = t.filePath("next");
    touch(next + "/other.txt");
    QStringList unrouted;
    const auto  out =
        root_routes::routeByHome({wholeFolder("Mod", mod), wholeFolder("Next", next)},
                                 kSdsHomes, ".sds", "sds_retail", &unrouted);
    check("each file gets a source of its own, right after its mod's",
          out.size() == 4 && out[0].label == "Mod" && out[1].label == "Mod" &&
              out[2].label == "Mod" && out[3].label == "Next",
          QString::number(out.size()));
    if (out.size() != 4) return;
    check("the mod's own source skips both, and places the rest",
          out[0].dir == mod && out[0].onlyFiles.isEmpty() &&
              out[0].destSubdir.isEmpty() &&
              QSet<QString>(out[0].skipRels.begin(), out[0].skipRels.end()) ==
                  QSet<QString>({"Tables.SDS", "Extras/city_a.sds"}),
          out[0].skipRels.join(','));
    // QMap order: by the folder a file sits in, then where it goes.
    check("a bare one is aimed at its folder, under the mod's spelling",
          out[1].dir == mod && out[1].onlyFiles == QStringList({"Tables.SDS"}) &&
              out[1].destSubdir == QStringLiteral("sds_retail/tables"),
          out[1].dir + " -> " + out[1].destSubdir);
    check("one in a folder of the mod's own is pulled out of it",
          out[2].dir == QDir(mod).filePath("Extras") &&
              out[2].onlyFiles == QStringList({"city_a.sds"}) &&
              out[2].destSubdir == QStringLiteral("sds_retail/city"),
          out[2].dir + " -> " + out[2].destSubdir);
    check("the next mod is untouched", out[3].skipRels.isEmpty() && out[3].dir == next);
    check("nothing went unrouted", unrouted.isEmpty(), unrouted.join(','));
}

// Mafia II keeps its .sds under pc/ (pc/sds/...), next to its exe. The same
// routing works with "pc" as the folder: a bare file goes to the game's own
// home for that name, and a mod that ships the pc/ tree is left as it is.
static void testMafia2SdsGoHomeUnderPc()
{
    std::cout << "\n[root_routes: Mafia II's .sds homes under pc/]\n";
    QTemporaryDir t;
    const QString game = t.filePath("Mafia II");
    touch(game + "/pc/mafia2.exe");
    touch(game + "/pc/sds/tables/tables.sds");
    touch(game + "/pc/sds/city/city_crash.sds");
    touch(game + "/edit/notes.txt");
    const auto homes = root_routes::homesByName(game, "pc", ".sds");
    check("found under pc/, two levels down",
          homes.value("tables.sds") == QStringLiteral("pc/sds/tables") &&
              homes.value("city_crash.sds") == QStringLiteral("pc/sds/city") &&
              homes.size() == 2,
          homes.value("tables.sds"));

    const QString mod = t.filePath("mod");
    touch(mod + "/tables.sds");
    touch(mod + "/pc/sds/city/city_crash.sds");
    QStringList unrouted;
    const auto  out = root_routes::routeByHome({wholeFolder("Mod", mod)}, homes, ".sds",
                                               "pc", &unrouted);
    check("the bare one is aimed at its home, the shaped one left to the overlay",
          out.size() == 2 && out[0].skipRels == QStringList({"tables.sds"}) &&
              out[1].onlyFiles == QStringList({"tables.sds"}) &&
              out[1].destSubdir == QStringLiteral("pc/sds/tables"),
          QString::number(out.size()));
    check("nothing went unrouted", unrouted.isEmpty(), unrouted.join(','));
}

static void testShapedSdsTreesAreLeftAlone()
{
    std::cout << "\n[root_routes: an .sds already inside an sds_retail tree stays put]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/sds_retail/tables/tables.sds"); // where it goes already
    touch(mod + "/SDS_RETAIL/city_a.sds");        // shaped otherwise: the mod's say
    // A DLC keeps a tree of its own further down, with names the base game
    // also uses; sending it to the base game's folder would replace the wrong file.
    touch(mod + "/dlc/dlc1/sds_retail/tables/tables.sds");
    QStringList unrouted;
    const auto  out = root_routes::routeByHome({wholeFolder("Shaped", mod)}, kSdsHomes,
                                               ".sds", "sds_retail", &unrouted);
    check("one source, unchanged",
          out.size() == 1 && out[0].skipRels.isEmpty() && out[0].onlyFiles.isEmpty() &&
              out[0].destSubdir.isEmpty(),
          QString::number(out.size()));
    check("and nothing to report", unrouted.isEmpty(), unrouted.join(','));
}

static void testUnknownAndAmbiguousSdsStay()
{
    std::cout
        << "\n[root_routes: an .sds that could go anywhere stays where the mod has it]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/newthing.sds");        // the game has no such file
    touch(mod + "/shared.sds");          // the game keeps it twice
    touch(mod + "/Option A/tables.sds"); // two choices in one mod
    touch(mod + "/Option B/tables.sds");
    QStringList unrouted;
    const auto  out = root_routes::routeByHome({wholeFolder("Unsure", mod)}, kSdsHomes,
                                               ".sds", "sds_retail", &unrouted);
    check("nothing is routed", out.size() == 1 && out[0].skipRels.isEmpty(),
          QString::number(out.size()));
    unrouted.sort();
    check("each one is named in the log, with its mod",
          unrouted ==
              QStringList({"Unsure: Option A/tables.sds", "Unsure: Option B/tables.sds",
                           "Unsure: newthing.sds", "Unsure: shared.sds"}),
          unrouted.join(" | "));
}

static void testAimedSourcesPassThrough()
{
    std::cout
        << "\n[root_routes: a source that already says where its files go is kept]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("mod");
    touch(mod + "/tables.sds");
    const bethesda_deploy::DeploySource named{"Named", mod, {"tables.sds"}, {}, {}};
    const bethesda_deploy::DeploySource aimed{"Aimed", mod, {}, {}, "sds_retail/x"};

    const auto out =
        root_routes::routeByHome({named, aimed}, kSdsHomes, ".sds", "sds_retail");
    check("both as they were",
          out.size() == 2 && out[0].onlyFiles == QStringList({"tables.sds"}) &&
              out[0].destSubdir.isEmpty() &&
              out[1].destSubdir == QStringLiteral("sds_retail/x") &&
              out[1].skipRels.isEmpty(),
          QString::number(out.size()));
    check("and a game without the rule changes nothing",
          root_routes::routeByHome({wholeFolder("M", mod)}, {}, {}, {}).size() == 1);
}

// Minimal PE32+ image carrying VS_FIXEDFILEINFO with (major.minor.0.0), so
// routePluginConfigs reads a real DLL version through pe_info::read().
static QByteArray fakePeWithVersion(int major, int minor = 0)
{
    auto put16 = [](QByteArray &b, int at, quint16 v) {
        b[at]     = char(v & 0xff);
        b[at + 1] = char((v >> 8) & 0xff);
    };
    auto put32 = [](QByteArray &b, int at, quint32 v) {
        for (int i = 0; i < 4; ++i) b[at + i] = char((v >> (8 * i)) & 0xff);
    };
    constexpr quint32 kSecRva = 0x1000;
    constexpr quint32 kSecRaw = 0x400;

    QByteArray sec(0x200, '\0');
    auto dir = [&](int at, quint32 id, quint32 target, bool isDir) {
        put16(sec, at + 14, 1);
        put32(sec, at + 16, id);
        put32(sec, at + 20, target | (isDir ? 0x80000000u : 0u));
    };
    dir(0x00, 16,   0x18, true);   // RT_VERSION
    dir(0x18, 1,    0x30, true);   // name 1
    dir(0x30, 1033, 0x48, false);  // language -> data entry
    put32(sec, 0x48, kSecRva + 0x60);
    put32(sec, 0x4c, 0x60);
    const QByteArray key("V\0S\0_\0V\0E\0R\0S\0I\0O\0N\0", 20);
    sec.replace(0x60, key.size(), key);
    put32(sec, 0x78, 0xFEEF04BD);
    put32(sec, 0x7c, 0x00010000);
    put32(sec, 0x80, (quint32(major) << 16) | quint32(minor));
    put32(sec, 0x84, 0);

    QByteArray img(int(kSecRaw), '\0');
    img[0] = 'M'; img[1] = 'Z';
    put32(img, 0x3c, 0x80);
    img[0x80] = 'P'; img[0x81] = 'E';
    put16(img, 0x80 + 6,  1);
    put16(img, 0x80 + 20, 240);
    put16(img, 0x98, 0x20b);
    put32(img, 0x98 + 112 + 16, kSecRva); // resource directory RVA
    const int st = 0x98 + 240;
    img.replace(st, 6, ".rdata");
    put32(img, st + 8,  quint32(sec.size()));
    put32(img, st + 12, kSecRva);
    put32(img, st + 16, quint32(sec.size()));
    put32(img, st + 20, kSecRaw);
    return img + sec;
}

static void writeBytes(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(bytes);
}

static void testPluginConfigRoutingBosAndKid()
{
    std::cout << "\n[root_routes: BOS v4+ and KID v5+ auto-routing]\n";
    QTemporaryDir t;
    const QString dataDir = t.filePath("Data");
    QDir().mkpath(dataDir);

    const QString bos4 = t.filePath("BOS4");
    writeBytes(bos4 + "/SKSE/Plugins/po3_BaseObjectSwapper.dll", fakePeWithVersion(4, 0));
    const QString bos3 = t.filePath("BOS3");
    writeBytes(bos3 + "/SKSE/Plugins/po3_BaseObjectSwapper.dll", fakePeWithVersion(3, 3));
    const QString kid5 = t.filePath("KID5");
    writeBytes(kid5 + "/skse/plugins/po3_KeywordItemDistributor.dll", fakePeWithVersion(5, 0));

    const QString whw = t.filePath("WhiterunHasWalls");
    writeBytes(whw + "/WhiterunHasWalls_SWAP.ini", "from-whw");
    writeBytes(whw + "/WhiterunHasWalls.esp", "esp");
    writeBytes(whw + "/Extra_KID.ini", "kid-from-whw");

    // Mod shipping BOTH root and BaseObjectSwapper/ copy of the same file.
    const QString dual = t.filePath("DualCopy");
    writeBytes(dual + "/Dual_SWAP.ini", "stale-root");
    writeBytes(dual + "/BaseObjectSwapper/Dual_SWAP.ini", "author-subdir");

    // Later mod overriding WhiterunHasWalls_SWAP.ini at root.
    const QString overrideMod = t.filePath("OverrideMod");
    writeBytes(overrideMod + "/WhiterunHasWalls_SWAP.ini", "from-override");

    const auto rules = root_routes::defaultPluginConfigRules();

    // 1. Without BOS 4 / KID 5, nothing is routed.
    {
        QStringList log;
        const auto out = root_routes::routePluginConfigs(
            {wholeFolder("BOS3", bos3), wholeFolder("WhiterunHasWalls", whw)},
            dataDir, rules, &log);
        check("BOS v3 leaves root _SWAP.ini untouched",
              out.size() == 2 && out[1].skipRels.isEmpty() && log.isEmpty(),
              QString::number(out.size()));
    }

    // 2. BOS v4 overrides BOS v3 in load order; KID v5 active; dual-copy mod
    // keeps its own subfolder file; later override wins in bethesda_deploy::plan.
    {
        QStringList log;
        const auto out = root_routes::routePluginConfigs(
            {wholeFolder("BOS3", bos3),
             wholeFolder("BOS4", bos4),
             wholeFolder("KID5", kid5),
             wholeFolder("WhiterunHasWalls", whw),
             wholeFolder("DualCopy", dual),
             wholeFolder("OverrideMod", overrideMod)},
            dataDir, rules, &log);

        const auto planned = bethesda_deploy::plan(dataDir, out);
        QHash<QString, QString> byLowerDest;
        for (const auto &p : planned)
            byLowerDest.insert(p.rel.toLower(), p.source);

        check("root _SWAP.ini is NOT deployed at Data/ root",
              !byLowerDest.contains("whiterunhaswalls_swap.ini") &&
                  !byLowerDest.contains("dual_swap.ini"));
        check("root _KID.ini is NOT deployed at Data/ root",
              !byLowerDest.contains("extra_kid.ini"));
        check("routed _SWAP.ini lands in BaseObjectSwapper/ with later mod winning",
              byLowerDest.value("baseobjectswapper/whiterunhaswalls_swap.ini") ==
                  QDir(overrideMod).filePath("WhiterunHasWalls_SWAP.ini"),
              byLowerDest.value("baseobjectswapper/whiterunhaswalls_swap.ini"));
        check("mod with both root and BaseObjectSwapper/ copy keeps its subfolder copy",
              byLowerDest.value("baseobjectswapper/dual_swap.ini") ==
                  QDir(dual).filePath("BaseObjectSwapper/Dual_SWAP.ini"),
              byLowerDest.value("baseobjectswapper/dual_swap.ini"));
        check("routed _KID.ini lands in KeywordItemDistributor/",
              byLowerDest.value("keyworditemdistributor/extra_kid.ini") ==
                  QDir(whw).filePath("Extra_KID.ini"),
              byLowerDest.value("keyworditemdistributor/extra_kid.ini"));
        check("ESP stays at Data/ root untouched",
              byLowerDest.value("whiterunhaswalls.esp") ==
                  QDir(whw).filePath("WhiterunHasWalls.esp"));
        check("log records the 3 routed files (not the skipped dual root copy)",
              log.size() == 3, log.join(" | "));
    }

    // 3. Fallback: DLL manually installed in Data/ (not in any mod source).
    {
        writeBytes(dataDir + "/SKSE/Plugins/po3_BaseObjectSwapper.dll", fakePeWithVersion(4, 1));
        QStringList log;
        const auto out = root_routes::routePluginConfigs(
            {wholeFolder("WhiterunHasWalls", whw)}, dataDir, rules, &log);
        const auto planned = bethesda_deploy::plan(dataDir, out);
        QHash<QString, QString> byLowerDest;
        for (const auto &p : planned)
            byLowerDest.insert(p.rel.toLower(), p.source);
        check("BOS v4 in Data/ routes _SWAP.ini while leaving _KID.ini at root",
              byLowerDest.contains("baseobjectswapper/whiterunhaswalls_swap.ini") &&
                  byLowerDest.contains("extra_kid.ini") &&
                  !byLowerDest.contains("keyworditemdistributor/extra_kid.ini"));
    }
}

} // namespace routes_section

static void run_root_routes()
{
    std::cout << "=== root_routes tests ===\n";
    routes_section::testPaksLandInModsWhereverShipped();
    routes_section::testPakPartsAreClaimedForTheOverlay();
    routes_section::testMafia2SdsGoHomeUnderPc();
    routes_section::testLogicModsKeepTheirFolder();
    routes_section::testObsePluginsLeaveData();
    routes_section::testOblivionRemasteredRoutesScriptMods();
    routes_section::testUe4ssAndPaksShareTheProject();
    routes_section::testUe4ssOverlayGamesKeepDataAtTheRoot();
    routes_section::testOtherGamesRouteNothing();
    routes_section::testContentRouteSplitsASourceMod();
    routes_section::testContentRouteForGoldSrc();
    routes_section::testFolderPrefixRoutes();
    routes_section::testLooseFatDatPairGoesToDataWin32();
    routes_section::testAModShippingDataWin32IsLeftAlone();
    routes_section::testLooseArchiveIsRoutedToTheModFolder();
    routes_section::testAWellPackedArchiveIsLeftAlone();
    routes_section::testLooseRedscriptAndMixedMods();
    routes_section::testFilesInTheGamesTreeStayWhereTheyAre();
    routes_section::testLooseScriptsKeepTheirFolders();
    routes_section::testGameHomesByName();
    routes_section::testLooseSdsGoesHome();
    routes_section::testShapedSdsTreesAreLeftAlone();
    routes_section::testUnknownAndAmbiguousSdsStay();
    routes_section::testAimedSourcesPassThrough();
    routes_section::testPluginConfigRoutingBosAndKid();
}

namespace archives_section {

// value after '=' on the SArchiveList line
static QString archiveListValue(const QString &ini)
{
    for (const QString &raw : ini.split('\n')) {
        QString l = raw; if (l.endsWith('\r')) l.chop(1);
        if (l.trimmed().startsWith("SArchiveList=", Qt::CaseInsensitive))
            return l.mid(l.indexOf('=') + 1);
    }
    return {};
}

static int count(const QString &hay, const QString &needle, Qt::CaseSensitivity cs)
{
    int c = 0, from = 0;
    while ((from = hay.indexOf(needle, from, cs)) != -1) { ++c; from += needle.size(); }
    return c;
}

static void testAppendToExisting()
{
    std::cout << "\n[existing [Archive]: append BSA, keep vanilla, fix invalidation]\n";
    const QString ini =
        "[General]\r\nSLanguage=ENGLISH\r\n"
        "[Archive]\r\n"
        "SArchiveList=Oblivion - Meshes.bsa, Oblivion - Textures - Compressed.bsa\r\n"
        "bInvalidateOlderFiles=0\r\n";
    const QString out = configureArchives(ini, {"CoolMod.bsa"});

    check("invalidation turned on", out.contains("bInvalidateOlderFiles=1"));
    check("old bInvalidateOlderFiles=0 replaced", !out.contains("bInvalidateOlderFiles=0"));
    check("SInvalidationFile emptied (added)", out.contains("SInvalidationFile="));
    const QString list = archiveListValue(out);
    check("vanilla BSA kept", list.contains("Oblivion - Meshes.bsa"), list);
    check("mod BSA appended", list.contains("CoolMod.bsa"), list);
    check("unrelated section preserved",
          out.contains("[General]") && out.contains("SLanguage=ENGLISH"));
    check("output is CRLF", out.contains("\r\n"));
}

static const QStringList kOblivionSeed = {
    "Oblivion - Meshes.bsa", "Oblivion - Textures - Compressed.bsa",
    "Oblivion - Sounds.bsa", "Oblivion - Voices1.bsa",
    "Oblivion - Voices2.bsa", "Oblivion - Misc.bsa",
};

static void testNoArchiveSection()
{
    std::cout << "\n[no [Archive] section: append one seeded with vanilla]\n";
    const QString ini = "[General]\r\nSLanguage=ENGLISH\r\n";
    const QString out = configureArchives(ini, {"CoolMod.bsa"}, kOblivionSeed);
    check("[Archive] section appended", out.contains("[Archive]"));
    check("invalidation keys present",
          out.contains("bInvalidateOlderFiles=1") && out.contains("SInvalidationFile="));
    const QString list = archiveListValue(out);
    check("seeded with vanilla", list.contains("Oblivion - Meshes.bsa"), list);
    check("mod BSA present", list.contains("CoolMod.bsa"), list);
    check("[General] preserved", out.contains("SLanguage=ENGLISH"));
}

// An unknown vanilla list must never be guessed at. Writing SArchiveList with
// only the mod's BSAs would leave the base game's own archives unloaded, which
// is far worse than leaving the key alone and letting the engine default.
static void testNoSeedNeverInventsArchiveList()
{
    std::cout << "\n[unknown vanilla list: SArchiveList is left absent, not invented]\n";
    const QString out = configureArchives("[General]\r\nX=1\r\n", {"CoolMod.bsa"}, {});
    check("invalidation still applied", out.contains("bInvalidateOlderFiles=1"));
    check("SArchiveList NOT invented",
          !out.contains("SArchiveList", Qt::CaseInsensitive), out);

    // With the key already present it is safe to append, seed or no seed.
    const QString existing =
        configureArchives("[Archive]\r\nSArchiveList=Base.bsa\r\n", {"CoolMod.bsa"}, {});
    const QString list = archiveListValue(existing);
    check("existing list still gets the mod BSA appended",
          list.contains("Base.bsa") && list.contains("CoolMod.bsa"), list);
}

static void testDedup()
{
    std::cout << "\n[case-insensitive de-dup: don't double-list a BSA]\n";
    const QString ini = "[Archive]\r\nSArchiveList=CoolMod.bsa\r\n";
    const QString out = configureArchives(ini, {"coolmod.bsa", "Other.bsa"});
    const QString list = archiveListValue(out);
    check("existing entry kept as-authored", list.contains("CoolMod.bsa"));
    check("case-variant duplicate not added", !list.contains("coolmod.bsa"));
    check("only one CoolMod entry", count(list, "coolmod.bsa", Qt::CaseInsensitive) == 1,
          list);
    check("the genuinely new BSA is added", list.contains("Other.bsa"), list);
}

static void testAddsMissingInvalidationKeys()
{
    std::cout << "\n[section present but missing invalidation keys -> added]\n";
    const QString ini = "[Archive]\r\nSArchiveList=Oblivion - Meshes.bsa\r\n";
    const QString out = configureArchives(ini, {});
    check("bInvalidateOlderFiles added", out.contains("bInvalidateOlderFiles=1"));
    check("SInvalidationFile added", out.contains("SInvalidationFile="));
    check("no spurious second SArchiveList",
          count(out, "SArchiveList=", Qt::CaseInsensitive) == 1);
}

static void testIdempotent()
{
    std::cout << "\n[re-running is a no-op: the ini must not grow per deploy]\n";
    const QString once  = configureArchives("[Archive]\r\nSArchiveList=A.bsa\r\n", {"Mod.bsa"});
    const QString twice = configureArchives(once, {"Mod.bsa"});
    check("second run changes nothing", once == twice, twice, once);
    check("no blank line accumulated",
          count(twice, "\r\n\r\n", Qt::CaseSensitive) == 0, twice);
}
} // namespace archives_section

// === fear_archcfg::configure ===
//
// Every fixture below is the shape of a file read off an installed game on
// 2026-12-24, trimmed only in length. Four files, four shapes, which is the
// whole reason this is tested per shape rather than once.
namespace fear_archcfg_section {

using fear_archcfg::configure;
using fear_archcfg::entries;

// FEAR2/default.archcfg: Game FIRST, trailing newline, patches after bases.
const QString kFear2 = QStringLiteral(
    "Game\r\nLayer17.Arch01\r\nLayer01.Arch01\r\nLayerA.Arch01\r\n"
    "Layer01_v101.Arch01\r\nDLC01.Arch01\r\nLayerA_DLC03.Arch01\r\n");

// FEAR/Default.archcfg: no Game line, no comments, and NO trailing newline.
const QString kFearRoot = QStringLiteral(
    "FEAR.Arch00\r\nFEARA.Arch00\r\nFEAR_8.Arch00\r\nFEARE_8.Arch00");

// FEARXP/Default.archcfg: comments, a blank line, ../ into the parent, and
// Game LAST so loose files beat every archive.
const QString kFearXP = QStringLiteral(
    "; ORIGINAL FEAR ARCHIVES\r\n../FEAR.Arch00\r\n../FEARA.Arch00\r\n\r\n"
    "; FEAR XP ARCHIVES\r\nFEAR_XP.Arch00\r\nFEARA_XP.Arch00\r\nGame\r\n");

static QStringList linesOf(const QString &t)
{
    QStringList out = t.split(QStringLiteral("\r\n"));
    if (!out.isEmpty() && out.last().isEmpty()) out.removeLast();
    return out;
}

static void testFear2GameFirstAppendsAtEnd()
{
    std::cout << "\n[archcfg: F.E.A.R. 2 - Game first, mod goes last]\n";
    const QString out = configure(kFear2, {"MyMod.Arch01"});
    const QStringList ls = linesOf(out);
    check("Game is still the first line", ls.first() == "Game", ls.first());
    check("the mod is the last line", ls.last() == "MyMod.Arch01", ls.last());
    check("every vanilla line kept, in order, and nothing else added",
          ls.size() == 8 && ls[1] == "Layer17.Arch01" && ls[6] == "LayerA_DLC03.Arch01",
          QString::number(ls.size()));
    check("CRLF throughout", out.count("\r\n") == 8 && !out.contains(QRegularExpression("[^\r]\n")));
    check("ends with a newline", out.endsWith("\r\n"));
}

static void testFearRootNoTrailingNewline()
{
    std::cout << "\n[archcfg: F.E.A.R. root - no Game, no final newline]\n";
    const QString out = configure(kFearRoot, {"hard.Arch00"});
    const QStringList ls = linesOf(out);
    check("the last vanilla line is not glued to the mod",
          ls.contains("FEARE_8.Arch00") && ls.contains("hard.Arch00")
              && !out.contains("FEARE_8.Arch00hard"), out);
    check("the mod is last", ls.last() == "hard.Arch00", ls.last());
    check("the file now ends with a newline", out.endsWith("\r\n"));
    check("no stray blank line was introduced", !out.contains("\r\n\r\n"));
}

static void testFearXPGameLastIsKeptLast()
{
    std::cout << "\n[archcfg: expansions - Game stays LAST, mod goes before it]\n";
    const QString out = configure(kFearXP, {"Coop.Arch00"});
    const QStringList ls = linesOf(out);
    check("Game is still the last line", ls.last() == "Game", ls.last());
    check("the mod sits right before Game",
          ls.size() >= 2 && ls[ls.size() - 2] == "Coop.Arch00", ls[ls.size() - 2]);
    check("comment lines preserved verbatim",
          out.contains("; ORIGINAL FEAR ARCHIVES\r\n") && out.contains("; FEAR XP ARCHIVES\r\n"));
    check("the blank line preserved", out.contains("../FEARA.Arch00\r\n\r\n; FEAR XP"));
    check("../ entries preserved", out.contains("../FEAR.Arch00\r\n"));
}

static void testIdempotentAndCaseInsensitive()
{
    std::cout << "\n[archcfg: once is enough, and case does not make a second copy]\n";
    const QString once  = configure(kFear2, {"MyMod.Arch01"});
    const QString twice = configure(once, {"MyMod.Arch01"});
    check("a second run changes nothing", twice == once);
    // FEARXP2 lists FEARM_XP.Arch00 while the file on disk is FEARM_XP.arch00:
    // the game runs on a case-insensitive view, so so does the match.
    const QString lower = configure(once, {"mymod.arch01"});
    check("a different-case spelling is the same archive", lower == once);
    check("an entry that is already vanilla is not re-added",
          configure(kFear2, {"Layer01.Arch01"}) == kFear2);
    // A bare name never collides with a parent-folder entry's path, but it is
    // the same FILE NAME, and listing it would make the engine open it twice.
    const QString xp = configure(kFearXP, {"FEAR.Arch00"});
    check("a mod named like a ../ vanilla archive is not listed twice", xp == kFearXP);
}

static void testRefusesToInventAList()
{
    std::cout << "\n[archcfg: an empty file means the wrong folder]\n";
    check("empty input comes back empty", configure(QString(), {"X.Arch00"}).isEmpty());
    check("whitespace-only likewise",
          configure(QStringLiteral(" \r\n"), {"X.Arch00"}) == QStringLiteral(" \r\n"));
    check("no archives to add leaves a newline-terminated file byte-identical",
          configure(kFear2, {}) == kFear2);
}

static void testEntries()
{
    std::cout << "\n[archcfg: reading the list back]\n";
    const QStringList e = entries(kFearXP);
    check("comments, blank and Game are not entries",
          e == QStringList{"../FEAR.Arch00", "../FEARA.Arch00", "FEAR_XP.Arch00", "FEARA_XP.Arch00"},
          e.join(','));
    check("the root list reads whole without a final newline",
          entries(kFearRoot).size() == 4);
}

static void testRemovals()
{
    std::cout << "\n[archcfg: an archive no longer deployed comes off the list]\n";
    const QString listed = configure(kFear2, {"MyMod.Arch01"});
    check("dropping it gives the vanilla file back, byte for byte",
          configure(listed, {}, {"MyMod.Arch01"}) == kFear2);
    check("case does not matter for the drop either",
          configure(listed, {}, {"MYMOD.arch01"}) == kFear2);
    check("a name that is not listed changes nothing",
          configure(kFear2, {}, {"Gone.Arch01"}) == kFear2);
    const QString xp = configure(kFearXP, {"Coop.Arch00"});
    check("dropped from before a trailing Game, the expansion's file is its own again",
          configure(xp, {}, {"Coop.Arch00"}) == kFearXP);
    check("dropping one while placing another lists exactly the other",
          linesOf(configure(listed, {"Other.Arch01"}, {"MyMod.Arch01"})) ==
              linesOf(kFear2) + QStringList{"Other.Arch01"});
}

// The five adapters, pinned the way Sekiro's and RE4's are: the values a
// guess gets wrong.
static void testFearAdapters()
{
    std::cout << "\n[F.E.A.R.: five games, one shared folder, three mechanisms]\n";
    using Style = GameAdapter::ArchiveConfig::Style;
    struct Want { const char *id, *folder, *exe, *appid, *cfg, *suffix; };
    static const Want kWant[] = {
        {"fear",                "FEAR Ultimate Shooter Edition", "FEAR.exe",            "21090", "Default.archcfg", ".Arch00"},
        {"fearextractionpoint", "FEAR Ultimate Shooter Edition", "FEARXP/FEARXP.exe",   "21110", "Default.archcfg", ".Arch00"},
        {"fearperseusmandate",  "FEAR Ultimate Shooter Edition", "FEARXP2/FEARXP2.exe", "21120", "Default.archcfg", ".Arch00"},
        {"fear2",               "FEAR2",                         "FEAR2.exe",           "16450", "default.archcfg", ".Arch01"},
    };
    for (const Want &w : kWant) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(w.id));
        check("adapter exists", a != nullptr, QLatin1String(w.id));
        if (!a) continue;
        check("Steam app id", a->steamAppId() == QLatin1String(w.appid), a->steamAppId());
        check("Steam folder", a->steamLayout().folder == QLatin1String(w.folder), a->steamLayout().folder);
        check("exe", a->steamLayout().exe == QLatin1String(w.exe), a->steamLayout().exe);
        const auto cfg = a->archiveConfig();
        check("writes a plain line list", cfg.style == Style::PlainLineList);
        check("to the file as it is spelled on disk", cfg.iniName == QLatin1String(w.cfg), cfg.iniName);
        check("for the right archive suffix", cfg.archiveSuffix == QLatin1String(w.suffix), cfg.archiveSuffix);
        check("the list lives beside the exe", cfg.listInGameDir);
        check("never invents the list", !cfg.createIfMissing);
        check("overlays the exe's own folder", a->dataSubdir() == "." && a->overlayDeploy());
        check("Game/ is the loose folder", a->gameFolders() == QStringList{"Game"});
        // scratch/fear-probe, 2026-12-24: deploy, untick, re-deploy and undeploy
        // on every one of the five installs here, each archcfg byte for byte
        // afterwards.
        check("proven on a real install", a->deployProven());
    }
    // Three apps, one folder, three exes: that is the shape, not a mistake.
    const GameAdapter *f = GameAdapterRegistry::find("fear"), *xp = GameAdapterRegistry::find("fearextractionpoint"),
                      *xp2 = GameAdapterRegistry::find("fearperseusmandate");
    check("the trio shares one Steam folder",
          f && xp && xp2 && f->steamLayout().folder == xp->steamLayout().folder
              && xp->steamLayout().folder == xp2->steamLayout().folder);
    check("and has three different exes",
          f && xp && xp2 && f->steamLayout().exe != xp->steamLayout().exe
              && xp->steamLayout().exe != xp2->steamLayout().exe);
    // F.E.A.R. 3 is another engine: loose overlay, nothing written.
    const GameAdapter *f3 = GameAdapterRegistry::find("fear3");
    check("F.E.A.R. 3 exists", f3 != nullptr);
    if (f3) {
        check("its exe keeps the dots and the space", f3->steamLayout().exe == "F.E.A.R. 3.exe", f3->steamLayout().exe);
        check("it writes no archive list", f3->archiveConfig().style == Style::None);
        check("resources/ is its game folder", f3->gameFolders() == QStringList{"resources"});
    }
}

} // namespace fear_archcfg_section

static void run_fear_archcfg()
{
    std::cout << "=== F.E.A.R. archcfg tests ===\n";
    fear_archcfg_section::testFear2GameFirstAppendsAtEnd();
    fear_archcfg_section::testFearRootNoTrailingNewline();
    fear_archcfg_section::testFearXPGameLastIsKeptLast();
    fear_archcfg_section::testIdempotentAndCaseInsensitive();
    fear_archcfg_section::testRefusesToInventAList();
    fear_archcfg_section::testEntries();
    fear_archcfg_section::testRemovals();
    fear_archcfg_section::testFearAdapters();
}

// === Valve: GoldSrc and Source ===
//
// The four adapters, pinned the way the F.E.A.R. ones are: folder and both
// spellings of the program from Steam's records, the engine's own mod folder
// and the file that marks a mod as a game of its own, read off the installs.
namespace valve_section {

static void testValveAdapters()
{
    std::cout << "\n[Valve: four games, two engines, both depots]\n";
    struct Want {
        const char *id, *folder, *exe, *other, *appid, *content, *archives, *marker;
        bool        proven;
    };
    static const Want kWant[] = {
        // Proven: scratch/valve-probe on the three installs here, 2026-12-24.
        // Black Mesa was not installed and is Steam's records alone.
        {"halflife",         "Half-Life",          "hl.sh",        "hl.exe",  "70",      "valve_addon",           "",           "liblist.gam",  true},
        {"halfliferestored", "Half-Life Restored", "restored.exe", "",        "1283930", "vector_addon",          "",           "liblist.gam",  true},
        {"halflife2",        "Half-Life 2",        "hl2.sh",       "hl2.exe", "220",     "hl2/custom/nerevarine", "hl2/custom", "gameinfo.txt", true},
        {"blackmesa",        "Black Mesa",         "bms.sh",       "bms.exe", "362890",  "bms/custom/nerevarine", "bms/custom", "gameinfo.txt", false},
    };
    for (const Want &w : kWant) {
        const GameAdapter *a = GameAdapterRegistry::find(QLatin1String(w.id));
        check("adapter exists", a != nullptr, QLatin1String(w.id));
        if (!a) continue;
        const auto layout = a->steamLayout();
        check("Steam app id", a->steamAppId() == QLatin1String(w.appid), a->steamAppId());
        check("Steam folder", layout.folder == QLatin1String(w.folder), layout.folder);
        check("the program as its first depot spells it", layout.exe == QLatin1String(w.exe), layout.exe);
        const QStringList other = QLatin1String(w.other).isEmpty() ? QStringList{} : QStringList{QLatin1String(w.other)};
        check("and as the other depot does", layout.otherExes == other, layout.otherExes.join(','));
        check("deploys over the install root",
              a->dataSubdir() == "." && a->overlayDeploy() && a->gameRootFromData() == ".");
        check("content goes to the engine's own mod folder",
              a->looseContentSubdir() == QLatin1String(w.content), a->looseContentSubdir());
        check("whose top is one of the game's folders, so a mod shipping it is left alone",
              a->gameFolders().contains(QString(QLatin1String(w.content)).section('/', 0, 0), Qt::CaseInsensitive));
        check("a bare archive goes where the engine opens one",
              a->looseArchiveSubdir() == QLatin1String(w.archives), a->looseArchiveSubdir());
        if (!QLatin1String(w.archives).isEmpty())
            check("and that archive is a .vpk", a->looseArchiveExts() == QStringList{".vpk"});
        check("a folder with the engine's game file is a game of its own",
              a->rootMarkerFiles() == QStringList{QLatin1String(w.marker)}, a->rootMarkerFiles().join(','));
        check("writes no archive list", a->archiveConfig().style == GameAdapter::ArchiveConfig::Style::None);
        check(w.proven ? "proven on a real install" : "not yet proven", a->deployProven() == w.proven);
    }
    const GameAdapter *hl = GameAdapterRegistry::find("halflife"), *hl2 = GameAdapterRegistry::find("halflife2");
    check("no Lutris token tells Half-Life from its sequel, so it has none",
          hl && hl->lutrisTokens().isEmpty());
    check("the sequel's names itself whole", hl2 && hl2->lutrisTokens() == QStringList{"half-life-2"});
}

} // namespace valve_section

static void run_valve_adapters()
{
    std::cout << "=== Valve adapter tests ===\n";
    valve_section::testValveAdapters();
}

// === The three Witchers ===
//
// Three engines, three places a mod goes, and all three were launch-only
// profiles until they got a dataSubdir. The store facts are Steam's own and
// the titles Heroic records; the folder lists are the engines' documented
// layout until a copy is installed here.
namespace witcher_section {

static void testWitcherAdapters()
{
    std::cout << "\n[The Witchers: three engines, three deploy roots]\n";
    const GameAdapter *w1 = GameAdapterRegistry::find("witcher");
    const GameAdapter *w2 = GameAdapterRegistry::find("witcher2");
    const GameAdapter *w3 = GameAdapterRegistry::find("witcher3");
    check("all three exist", w1 && w2 && w3);
    if (!w1 || !w2 || !w3) return;

    for (const GameAdapter *a : {w1, w2, w3}) {
        check("deploys as an overlay", a->overlayDeploy(), a->id());
        check("with a GOG layout, which is the copy here",
              !a->gogLayouts().isEmpty(), a->id());
    }
    // All three were installed from GOG and deployed into while this was
    // written (scratch/install-probe --deploy).
    check("all three are proven on an install here",
          w1->deployProven() && w2->deployProven() && w3->deployProven());

    // The first game keeps its content one folder over from its exe.
    check("Witcher 1 deploys into Data/, beside System/",
          w1->dataSubdir() == ".." "/Data" && w1->gameRootFromData() == "..",
          w1->dataSubdir());
    check("and a bare tree goes to Override",
          w1->looseContentSubdir() == "Override" && w1->gameFolders().contains("Override"));
    check("its Steam folder and exe are Steam's own record",
          w1->steamLayout().folder == "The Witcher Enhanced Edition"
              && w1->steamLayout().exe == "System/witcher.exe"
              && w1->steamAppId() == "20900");

    check("Witcher 2 deploys over the install root, from bin/",
          w2->dataSubdir() == ".." && w2->gameRootFromData() == ".");
    check("and a loose file goes to CookedPC",
          w2->looseContentSubdir() == "CookedPC" && w2->gameFolders().contains("CookedPC"));
    // The GOG copy installed here is the native Linux build, which keeps the
    // binary and CookedPC together in game/ where ".." would name the folder
    // above the content - so the root is found by looking for CookedPC.
    check("and the deploy root is found by the folder it must hold",
          w2->dataMarkerFolder() == "CookedPC", w2->dataMarkerFolder());
    check("the Linux binary is one of its layouts",
          w2->gogLayouts().size() == 2 && w2->gogLayouts().first().exe == "game/witcher2",
          w2->gogLayouts().isEmpty() ? QString() : w2->gogLayouts().first().exe);
    check("and is spelled for the exe check too, which looks from the game root",
          w2->steamLayout().otherExes == QStringList{"witcher2"});
    check("no other Witcher needs the marker",
          w1->dataMarkerFolder().isEmpty() && w3->dataMarkerFolder().isEmpty());

    check("Witcher 3's exe is two folders down, as Cyberpunk's is",
          w3->dataSubdir() == "../.." && w3->gameRootFromData() == ".");
    check("the Steam folder is what Steam now says",
          w3->steamLayout().folder == "The Witcher 3", w3->steamLayout().folder);
    // Steam's record spells it lower case; the file on disk is REDprelauncher.exe.
    check("and the prelauncher is the launcher, not the game",
          w3->steamLayout().launcher == "REDprelauncher.exe" && w3->hasLauncher(),
          w3->steamLayout().launcher);
    // The Remaster installed here has NO bin/x64 at all, so a layout naming
    // only that finds nothing: both folders are tried, on both stores.
    check("the other exe folder the game has shipped is tried too",
          w3->steamLayout().otherExes == QStringList{"bin/x64_dx12/witcher3.exe"});
    check("and the GOG side leads with the one the Remaster has",
          w3->gogLayouts().size() == 2
              && w3->gogLayouts().first().exe == "bin/x64_dx12/witcher3.exe",
          w3->gogLayouts().isEmpty() ? QString() : w3->gogLayouts().first().exe);
    check("a mod folder goes under mods/, a dlc one under dlc/",
          w3->folderPrefixRoutes()
              == QList<QPair<QString, QString>>({{"mod", "mods"}, {"dlc", "dlc"}}));
    check("and nothing else routes by prefix",
          w1->folderPrefixRoutes().isEmpty() && w2->folderPrefixRoutes().isEmpty());
}

} // namespace witcher_section

static void run_witcher_adapters()
{
    std::cout << "=== The Witcher adapter tests ===\n";
    witcher_section::testWitcherAdapters();
}

// === Knights of the Old Republic I and II ===
//
// The store facts are the stores' own: Steam's appinfo for the app ids,
// install folders and launch entries, Heroic's library for the GOG titles,
// Lutris's API for the slugs. What is NOT recorded anywhere is each game's
// own top-level folder list, which is what decides whether a mod's Modules/
// stays Modules/ or is swept into Override/ - so gameFolders was read off
// the two GOG installs here, and both were deployed into and undeployed with
// scratch/install-probe before deployProven was allowed to stay true.
namespace kotor_section {

static void testKotorAdapters()
{
    std::cout << "\n[KOTOR: one engine, two storefront shapes]\n";
    const GameAdapter *k1 = GameAdapterRegistry::find("kotor");
    const GameAdapter *k2 = GameAdapterRegistry::find("kotor2");
    check("both exist", k1 && k2);
    if (!k1 || !k2) return;

    for (const GameAdapter *a : {k1, k2}) {
        const QString id = a->id();
        // The exe sits at the install root and Override is beside it, so the
        // deploy root and the game root are both that folder. The default
        // gameRootFromData of ".." would name steamapps/common.
        check(qPrintable(id + ": the install root is both deploy root and game root"),
              a->dataSubdir() == "." && a->gameRootFromData() == ".",
              a->dataSubdir() + " / " + a->gameRootFromData());
        check(qPrintable(id + ": which makes it an overlay without saying so"),
              a->overlayDeploy());
        check(qPrintable(id + ": a tree that is not the game's own goes to Override"),
              a->looseContentSubdir() == "Override", a->looseContentSubdir());
        // No plugin list, no LOOT, no script extender: the engine has none of
        // them, and claiming any would put a dead button on the toolbar.
        check(qPrintable(id + ": no load order to write"),
              a->loadOrderStyle() == LoadOrderStyle::Unknown
                  && a->lootSlug().isEmpty()
                  && a->scriptExtenderLoaders().isEmpty());
        check(qPrintable(id + ": its Nexus section is its id, and resolves back"),
              a->nexusDomains() == QStringList({id})
                  && GameAdapterRegistry::findByNexusDomain(id) == a,
              a->nexusDomains().join(','));
        check(qPrintable(id + ": not pinned, not in the first-run chooser"),
              !a->pinned() && !a->builtin());
        // A TSLPatcher mod is input to that tool, not game files. The marker
        // is a file name because externalInstallerPackages matches suffixes.
        const GameAdapter::ExternalInstaller inst = a->externalInstaller();
        check(qPrintable(id + ": TSLPatcher mods are declared, not deployed"),
              inst.name.contains("TSLPatcher")
                  && inst.exts.contains("changes.ini")
                  && inst.exts.contains("namespaces.ini"),
              inst.name + " " + inst.exts.join(','));
        check(qPrintable(id + ": and a deploy has been through a real copy"),
              a->deployProven());
        // Both installs already have an Override full of GOG's own patch,
        // so the folder list has to name it or a mod shipping Override/
        // would be nested into Override/Override/.
        check(qPrintable(id + ": its own folder list names Override"),
              a->gameFolders().contains("Override", Qt::CaseInsensitive),
              a->gameFolders().join(','));
    }

    // The folder lists are each install's own, and they differ: Obsidian
    // renamed streamwaves to StreamVoice and added LocalVault, so one shared
    // list would route a mod's folder away on one of the two games.
    check("the first game keeps streamwaves, the second has StreamVoice",
          k1->gameFolders().contains("streamwaves", Qt::CaseInsensitive)
              && !k1->gameFolders().contains("StreamVoice", Qt::CaseInsensitive)
              && k2->gameFolders().contains("StreamVoice", Qt::CaseInsensitive)
              && !k2->gameFolders().contains("streamwaves", Qt::CaseInsensitive));
    check("and only the sequel has LocalVault",
          k2->gameFolders().contains("LocalVault", Qt::CaseInsensitive)
              && !k1->gameFolders().contains("LocalVault", Qt::CaseInsensitive));
    // Both installs spell the shared folders differently - the first game
    // lower case, the second capitalised - which only works because
    // root_routes compares them without case.
    check("Modules is declared by both, in the case each install uses",
          k1->gameFolders().contains("modules")
              && k2->gameFolders().contains("Modules"));

    // Steam's own records for the two apps (appinfo, 2026-12-28).
    check("KOTOR I is app 32370 in swkotor/, launching swkotor.exe",
          k1->steamAppId() == "32370" && k1->steamLayout().folder == "swkotor"
              && k1->steamLayout().exe == "swkotor.exe",
          k1->steamLayout().folder + "/" + k1->steamLayout().exe);
    check("KOTOR II is app 208580, in a folder spelled out in full",
          k2->steamAppId() == "208580"
              && k2->steamLayout().folder == "Knights of the Old Republic II"
              && k2->steamLayout().exe == "swkotor2.exe",
          k2->steamLayout().folder + "/" + k2->steamLayout().exe);
    // Only the sequel has a native Linux depot, whose launch entry is
    // ./KOTOR2 - the exe check has to know both spellings or that install is
    // invisible, the same case as Half-Life's hl.sh and The Witcher 2's.
    check("and only the sequel ships a native Linux binary",
          k2->steamLayout().otherExes == QStringList{"KOTOR2"}
              && k1->steamLayout().otherExes.isEmpty(),
          k2->steamLayout().otherExes.join(','));
    check("neither game has a separate launcher to offer",
          !k1->hasLauncher() && !k2->hasLauncher());

    // Named for the shelf people look on. Filed as "Star Wars: ..." these two
    // sorted between Skyrim and Stardew Valley in the add list and the
    // keyboard could not reach them, so the label leads with the words that
    // get typed and the shops' own name became an alias instead.
    for (const GameAdapter *a : {k1, k2}) {
        check(qPrintable(a->id() + ": sorts and reads under Knights"),
              a->displayName().startsWith("Knights of the Old Republic"),
              a->displayName());
        check(qPrintable(a->id() + ": and carries the word people type"),
              a->displayName().contains("KOTOR"), a->displayName());
        check(qPrintable(a->id() + ": with Star Wars kept as an alias"),
              a->searchAliases().contains("Star Wars"),
              a->searchAliases().join(','));
        check(qPrintable(a->id() + ": so both names find it"),
              game_visibility::matchesSearch(a->displayName(), a->id(),
                                             a->searchAliases(), "kotor")
                  && game_visibility::matchesSearch(a->displayName(), a->id(),
                                                    a->searchAliases(), "star wars"));
    }
    check("and the two are told apart by the sequel's number",
          game_visibility::matchesSearch(k2->displayName(), k2->id(),
                                         k2->searchAliases(), "kotor 2")
              && !game_visibility::matchesSearch(k1->displayName(), k1->id(),
                                                 k1->searchAliases(), "kotor 2"));

    // The GOG side. Heroic's library here calls them "STAR WARS™: Knights of
    // the Old Republic" and "STAR WARS™ Knights of the Old Republic™ II: The
    // Sith Lords™", which no exact candidate equals - the name pass is a
    // subset test, so what matters is that each adapter's candidate is a
    // subset of its own title.
    const QString t1 = QStringLiteral("STAR WARS™: Knights of the Old Republic");
    const QString t2 = QStringLiteral(
        "STAR WARS™ Knights of the Old Republic™ II: The Sith Lords™");
    check("each GOG candidate matches its own store title",
          !k1->gogLayouts().isEmpty() && !k2->gogLayouts().isEmpty()
              && store_scan::titleMatches(k1->gogLayouts().first().folder, t1)
              && store_scan::titleMatches(k2->gogLayouts().first().folder, t2));
    // The trap: the first game's name is INSIDE the second's, so its
    // candidate matches the sequel's title too. The exe is what tells them
    // apart, and the fuzzy pass only answers when that file exists.
    check("the first game's candidate also matches the sequel's title",
          store_scan::titleMatches(k1->gogLayouts().first().folder, t2));
    check("so the two exes have to differ, and do",
          k1->gogLayouts().first().exe == "swkotor.exe"
              && k2->gogLayouts().first().exe == "swkotor2.exe");
    check("while the sequel's candidate cannot match the first game",
          !store_scan::titleMatches(k2->gogLayouts().first().folder, t1));

    // Lutris: the first game's slug is a prefix of the sequel's
    // ("star-wars-knights-of-the-old-republic" against "...-ii"), the token
    // test is a substring match with no way to exclude, and the finder
    // answers with the first config whose exe exists - so the first game
    // declares no tokens rather than risk answering with the sequel.
    check("KOTOR II matches its own Lutris slug and not the first game's",
          k2->lutrisTokens() == QStringList{"knights-of-the-old-republic-ii"},
          k2->lutrisTokens().join(','));
    check("and KOTOR I declares none, because every token it could would "
          "match the sequel too",
          k1->lutrisTokens().isEmpty(), k1->lutrisTokens().join(','));
}

} // namespace kotor_section

static void run_kotor_adapters()
{
    std::cout << "=== KOTOR adapter tests ===\n";
    kotor_section::testKotorAdapters();
}

// === Avowed ===
//
// An Unreal game, so the deploy is the pak route and nothing else. The one
// thing worth a test is that it points at the right folder: the Unreal
// project is named for Obsidian's codename, Alabama, so an adapter that
// guessed "Avowed" would create a folder the engine never reads and report
// success. Written from Steam's own appinfo, then read off the Steam install
// here and proven by a deploy into it.
namespace avowed_section {

static void testAvowedAdapter()
{
    std::cout << "\n[Avowed: an Unreal game whose project is called Alabama]\n";
    const GameAdapter *a = GameAdapterRegistry::find("avowed");
    check("it exists", a != nullptr);
    if (!a) return;

    check("Steam's own record: app 2457220, in a folder called Avowed",
          a->steamAppId() == "2457220" && a->steamLayout().folder == "Avowed"
              && a->steamLayout().exe == "Avowed.exe",
          a->steamLayout().folder + "/" + a->steamLayout().exe);
    // Avowed.exe is Unreal's launcher stub; the game is four folders down.
    check("and the shipping exe is tried as well",
          a->steamLayout().otherExes
              == QStringList{"Alabama/Binaries/Win64/Avowed-Win64-Shipping.exe"},
          a->steamLayout().otherExes.join(','));
    check("Windows only, so there is no launcher of its own to offer",
          !a->hasLauncher());

    // The whole point of the adapter.
    check("pak mods go under the project folder, not under the game's name",
          a->pakModsSubdir() == "Alabama/Content/Paks/~mods", a->pakModsSubdir());
    check("which is a tilde folder, or the engine loads none of it",
          a->pakModsSubdir().contains("/~mods"));
    // root_routes reads LogicMods off this path's parent, so the parent has
    // to be the real Paks folder and not something a level out.
    check("and its parent is Paks, which is where LogicMods lands",
          QFileInfo(a->pakModsSubdir()).path() == "Alabama/Content/Paks",
          QFileInfo(a->pakModsSubdir()).path());

    check("the install root is both deploy root and game root",
          a->dataSubdir() == "." && a->gameRootFromData() == ".",
          a->dataSubdir() + " / " + a->gameRootFromData());
    // Either executable has to resolve to the folder HOLDING Alabama. The
    // shipping exe is three levels down, which is exactly as far as
    // install_layout::dataDirForExe will walk.
    check("found by the folder it must hold, so both exes resolve the same",
          a->dataMarkerFolder() == "Alabama", a->dataMarkerFolder());

    check("no plugin list, no LOOT, no extender loader",
          a->loadOrderStyle() == LoadOrderStyle::Unknown && a->lootSlug().isEmpty()
              && a->scriptExtenderLoaders().isEmpty());

    // Not every Avowed mod is a pak. A ReShade preset's whole payload is a
    // ShaderToggler.ini that the add-on reads from beside the game's own
    // program, four folders down - overlaid where the mod kept it, it lands
    // at the install root and is read by nothing (2026-12-29).
    check("a loose ShaderToggler.ini goes to the exe's folder",
          a->looseArchiveSubdir() == "Alabama/Binaries/Win64", a->looseArchiveSubdir());
    // Whole file names, not extensions: the matcher is an endsWith, and a
    // bare ".ini" would claim every config file in every mod.
    check("matched by name, with the add-on suffixes beside them",
          a->looseArchiveExts().contains("ShaderToggler.ini")
              && a->looseArchiveExts().contains("ReShade.ini")
              && a->looseArchiveExts().contains(".addon64")
              && !a->looseArchiveExts().contains(".ini"),
          a->looseArchiveExts().join(','));
    // The route skips anything already under one of the game's own folders,
    // so a mod shipping the full path keeps it.
    check("and Alabama is a game folder, so a full path is left alone",
          a->gameFolders().contains("Alabama"));
    // The pak route claims .pak/.ucas/.utoc first, so this one never sees
    // them whatever its suffix list says.
    check("the loose route does not touch paks",
          !a->looseArchiveExts().contains(".pak")
              && !a->looseArchiveExts().contains(".ucas"));
    check("its Nexus section is its id, and resolves back",
          a->nexusDomains() == QStringList({QStringLiteral("avowed")})
              && GameAdapterRegistry::findByNexusDomain("avowed") == a);
    check("Nexus sends its files over nxm, so no download watcher",
          !a->manualDownloadsOnly());
    check("and a deploy has been through a real copy", a->deployProven());
    // Read off that install: Alabama is the game, Engine is Unreal's own,
    // and the two GamingRepair folders are the Game Pass repair tooling that
    // ships in the Steam build too.
    check("its folder list is the install's own",
          a->gameFolders() == QStringList({"Alabama", "Engine", "GamingRepair",
                                           "GamingRepairScript"}),
          a->gameFolders().join(','));

    // "avowed" is inside "unavowed" and "disavowed", both real games with
    // real Lutris slugs, and the token test is a substring match.
    check("and it declares no Lutris tokens, because every one would also "
          "match Unavowed",
          a->lutrisTokens().isEmpty(), a->lutrisTokens().join(','));
}

// Bloober's Unreal 5 horror game: the same deploy as Avowed, and the same
// trap one folder along. Steam's record is the only place the two spellings
// come from, and both are odd enough to be worth a test of their own.
static void testCronosAdapter()
{
    std::cout << "\n[Cronos: a full stop in the folder, and a project of its own]\n";
    const GameAdapter *a = GameAdapterRegistry::find("cronosthenewdawn");
    check("it exists", a != nullptr);
    if (!a) return;

    // "Cronos. The New Dawn", with the full stop. Nobody types that by
    // accident, and getting it wrong means the Steam copy is never found.
    check("Steam's own installdir, full stop and all",
          a->steamAppId() == "2101960"
              && a->steamLayout().folder == "Cronos. The New Dawn",
          a->steamLayout().folder);
    // Both executables are called Cronos.exe; what tells them apart is the
    // path. The root one is the launcher stub Steam starts.
    check("the stub at the root is what Steam launches",
          a->steamLayout().exe == "Cronos.exe", a->steamLayout().exe);
    // Cronos.sh is what made the install here findable: Steam put down the
    // native Linux depot, which has no .exe anywhere in it. The shipping
    // binary's real name is Cronos-Linux-Shipping; Steam's record also lists
    // a plain "Cronos" for an internal dev build that no depot ships.
    check("and the real program, plus both halves of the native Linux build",
          a->steamLayout().otherExes
              == QStringList({"Cronos/Binaries/Win64/Cronos.exe", "Cronos.sh",
                              "Cronos/Binaries/Linux/Cronos-Linux-Shipping"}),
          a->steamLayout().otherExes.join(','));

    // The Unreal project is plain Cronos, inside a folder that is not.
    check("pak mods go under the project folder, not the install folder",
          a->pakModsSubdir() == "Cronos/Content/Paks/~mods", a->pakModsSubdir());
    check("and LogicMods lands beside it",
          QFileInfo(a->pakModsSubdir()).path() == "Cronos/Content/Paks",
          QFileInfo(a->pakModsSubdir()).path());
    check("the install root is both deploy root and game root",
          a->dataSubdir() == "." && a->gameRootFromData() == ".");
    // Two exes of the same name at different depths: a count of folders
    // cannot answer this, so the marker does.
    check("found by the folder it must hold",
          a->dataMarkerFolder() == "Cronos", a->dataMarkerFolder());
    check("its folder list names the project and Unreal's own",
          a->gameFolders() == QStringList({"Cronos", "Engine"}),
          a->gameFolders().join(','));

    check("no plugin list, no LOOT, no extender loader",
          a->loadOrderStyle() == LoadOrderStyle::Unknown && a->lootSlug().isEmpty()
              && a->scriptExtenderLoaders().isEmpty());
    check("its Nexus section is its id, and resolves back",
          a->nexusDomains() == QStringList({QStringLiteral("cronosthenewdawn")})
              && GameAdapterRegistry::findByNexusDomain("cronosthenewdawn") == a);
    check("Nexus sends its files over nxm, so no download watcher",
          !a->manualDownloadsOnly());
    check("and a deploy has been through a real copy", a->deployProven());

    // No ReShade route here, unlike Avowed: the copy installed is the native
    // Linux build, which has no Binaries/Win64 and cannot load a Windows dll
    // anyway, so a route at that folder would invent one the game never had.
    check("no ReShade route, because the build here is the native Linux one",
          a->looseArchiveSubdir().isEmpty(), a->looseArchiveSubdir());
    // Unlike KOTOR I and Avowed, the names its Lutris slug also matches are
    // the same game in another package, so there is nothing to refuse.
    check("and it keeps its Lutris token, which matches only itself",
          a->lutrisTokens() == QStringList({"cronos-the-new-dawn"}),
          a->lutrisTokens().join(','));
}

} // namespace avowed_section

static void run_avowed_adapter()
{
    std::cout << "=== Avowed adapter tests ===\n";
    avowed_section::testAvowedAdapter();
    avowed_section::testCronosAdapter();
}

// === Six more off the shelf (2026-12-30) ===
//
// Four of them are installed here and were proven by a deploy into the real
// copy before these were written; two are owned and not installed, written
// from the stores' own records and carrying "(experimental)" until a real
// install has been through them. What each test pins is the one fact that
// cannot be worked out from the game's name.
namespace shelf_section {

// Both Silent Hills hide behind an Unreal project named for something else,
// the Avowed trap twice over. Read off the installs here.
static void testSilentHillAdapters()
{
    std::cout << "\n[The two Silent Hills: SHProto and SHf]\n";
    const GameAdapter *two = GameAdapterRegistry::find("silenthill2");
    const GameAdapter *f   = GameAdapterRegistry::find("silenthillf");
    check("both exist", two != nullptr && f != nullptr);
    if (!two || !f) return;

    check("Silent Hill 2's project is SHProto, the remake's codename",
          two->pakModsSubdir() == "SHProto/Content/Paks/~mods", two->pakModsSubdir());
    check("Silent Hill f's is SHf",
          f->pakModsSubdir() == "SHf/Content/Paks/~mods", f->pakModsSubdir());
    for (const GameAdapter *a : {two, f}) {
        check("the tilde folder, or the engine loads none of it",
              a->pakModsSubdir().contains("/~mods"), a->id());
        check("and its parent is Paks, where LogicMods lands",
              QFileInfo(a->pakModsSubdir()).path().endsWith("/Content/Paks"),
              QFileInfo(a->pakModsSubdir()).path());
        check("the install root is both deploy root and game root",
              a->dataSubdir() == "." && a->gameRootFromData() == ".", a->id());
        // The root exe is Unreal's stub and the real one is three folders
        // down; the marker is what makes both resolve the same root.
        check("found by the project folder it must hold",
              a->dataMarkerFolder() == QFileInfo(a->pakModsSubdir()).path().section('/', 0, 0),
              a->dataMarkerFolder());
        check("the project and Unreal's own are the folder list",
              a->gameFolders() == QStringList({a->dataMarkerFolder(), "Engine"}),
              a->gameFolders().join(','));
        check("no plugin list, no LOOT, no extender loader",
              a->loadOrderStyle() == LoadOrderStyle::Unknown && a->lootSlug().isEmpty()
                  && a->scriptExtenderLoaders().isEmpty(), a->id());
        check("its Nexus section is its id, and resolves back",
              GameAdapterRegistry::findByNexusDomain(a->id()) == a, a->id());
        check("and a deploy has been through a real copy", a->deployProven(), a->id());
    }

    // Steam's record for SH2 names a dev build at a path no depot ships; what
    // is declared is the stub and the shipping binary that is on disk.
    check("Silent Hill 2: Steam 2124490, GOG's folder as Heroic names it",
          two->steamAppId() == "2124490" && two->steamLayout().folder == "SILENT HILL 2"
              && two->gogLayouts().size() == 1
              && two->gogLayouts().first().folder == "Silent Hill 2",
          two->steamLayout().folder + " | " + two->gogLayouts().first().folder);
    check("and both its executables are tried",
          two->steamLayout().exe == "SHProto.exe"
              && two->steamLayout().otherExes
                     == QStringList{"SHProto/Binaries/Win64/SHProto-Win64-Shipping.exe"},
          two->steamLayout().otherExes.join(','));
    check("Silent Hill f: Steam 2947440, Steam only",
          f->steamAppId() == "2947440" && f->steamLayout().folder == "SILENT HILL f"
              && f->gogLayouts().isEmpty(),
          f->steamLayout().folder);
    check("and both its executables are tried",
          f->steamLayout().exe == "SHf.exe"
              && f->steamLayout().otherExes
                     == QStringList{"SHf/Binaries/Win64/SHf-Win64-Shipping.exe"},
          f->steamLayout().otherExes.join(','));
}

// Atomfall is the one with no routes at all, and the test is that it stays
// that way: a route invented for it would move files the mod placed by hand.
static void testAtomfallAdapter()
{
    std::cout << "\n[Atomfall: a plain overlay, and an exe one folder down]\n";
    const GameAdapter *a = GameAdapterRegistry::find("atomfall");
    check("it exists", a != nullptr);
    if (!a) return;

    check("Steam's own record: app 801800, in a folder called Atomfall",
          a->steamAppId() == "801800" && a->steamLayout().folder == "Atomfall",
          a->steamLayout().folder);
    // Steam starts launcher\Atomfall.exe, so nothing is at the root to find
    // the install by - hence a marker, unlike every other overlay game.
    check("what Steam starts is a folder down, with the dx12 exe beside it",
          a->steamLayout().exe == "launcher/Atomfall.exe"
              && a->steamLayout().otherExes == QStringList{"bin/Atomfall_dx12.exe"},
          a->steamLayout().exe + " | " + a->steamLayout().otherExes.join(','));
    check("so the root is found by a folder it must hold, not by the exe's own",
          a->dataMarkerFolder() == "bin", a->dataMarkerFolder());
    check("the install root is both deploy root and game root",
          a->dataSubdir() == "." && a->gameRootFromData() == ".");

    // Asura, not Unreal: its mods are the game's own folders with files
    // replaced, which is what the deploy does by default.
    check("no pak route, no loose route, no archive route: a plain overlay",
          a->pakModsSubdir().isEmpty() && a->looseContentSubdir().isEmpty()
              && a->looseArchiveSubdir().isEmpty(),
          a->pakModsSubdir() + a->looseContentSubdir() + a->looseArchiveSubdir());
    // The whole top level of the install, so a mod shipping any of them is
    // left exactly where its author put it.
    check("its folder list is the install's own nineteen",
          a->gameFolders().size() == 19 && a->gameFolders().contains("gui")
              && a->gameFolders().contains("envs") && a->gameFolders().contains("bin")
              && a->gameFolders().contains("launcher"),
          QString::number(a->gameFolders().size()) + ": " + a->gameFolders().join(','));
    check("no plugin list, no LOOT, no extender loader",
          a->loadOrderStyle() == LoadOrderStyle::Unknown && a->lootSlug().isEmpty()
              && a->scriptExtenderLoaders().isEmpty());
    check("its Nexus section is its id, and resolves back",
          GameAdapterRegistry::findByNexusDomain("atomfall") == a);
    check("and a deploy has been through a real copy", a->deployProven());
}

// Sekiro's mods/ folder is the point: it is not in a fresh install, and it is
// declared all the same so a mod that already ships it is not doubled.
static void testSekiroAdapter()
{
    std::cout << "\n[Sekiro: Mod Engine's mods/ folder, declared before it exists]\n";
    const GameAdapter *a = GameAdapterRegistry::find("sekiro");
    check("it exists", a != nullptr);
    if (!a) return;

    check("Steam's own record: app 814380, folder Sekiro, sekiro.exe at its root",
          a->steamAppId() == "814380" && a->steamLayout().folder == "Sekiro"
              && a->steamLayout().exe == "sekiro.exe",
          a->steamLayout().folder + "/" + a->steamLayout().exe);
    check("the install root is both deploy root and game root",
          a->dataSubdir() == "." && a->gameRootFromData() == ".");
    check("a bare parts/ or obj/ tree goes where Mod Engine reads it",
          a->looseContentSubdir() == "mods", a->looseContentSubdir());
    // Without this, a mod shipping mods/obj/... would be routed into
    // mods/mods/obj/..., the doubled path every guide for this game warns
    // about. The folder is not in a fresh install; the first deploy makes it.
    check("and mods/ is declared a game folder, so a full path is left alone",
          a->gameFolders().contains("mods"), a->gameFolders().join(','));
    check("beside the install's own two",
          a->gameFolders() == QStringList({"movie", "sound", "mods"}),
          a->gameFolders().join(','));
    // Mod Engine is version-gated against the game build and chainloads
    // awkwardly; it is overlaid like any other file, not managed.
    check("the dll loader is not managed: no extender, no load order",
          a->scriptExtenderLoaders().isEmpty()
              && a->loadOrderStyle() == LoadOrderStyle::Unknown);
    check("its Nexus section is its id, and resolves back",
          GameAdapterRegistry::findByNexusDomain("sekiro") == a);
    check("and a deploy has been through a real copy", a->deployProven());
}

// Owned, not installed. Both are written from the stores' own records, and
// what the test pins is that they say so.
static void testBloodlinesAdapter()
{
    std::cout << "\n[Bloodlines: a Source game whose mods are root folders]\n";
    const GameAdapter *a = GameAdapterRegistry::find("vampirebloodlines");
    check("it exists", a != nullptr);
    if (!a) return;

    check("Steam's own record: app 2600, and its installdir spelled out",
          a->steamAppId() == "2600"
              && a->steamLayout().folder == "Vampire The Masquerade - Bloodlines"
              && a->steamLayout().exe == "vampire.exe",
          a->steamLayout().folder + "/" + a->steamLayout().exe);
    // GOG's build manifest calls the folder VtMB and the exe Vampire.exe,
    // with a capital V that the Steam copy does not have; on this filesystem
    // that is a different file, so both spellings are tried.
    check("GOG's installDirectory is VtMB, which is what Heroic names it too",
          !a->gogLayouts().isEmpty() && a->gogLayouts().first().folder == "VtMB",
          a->gogLayouts().isEmpty() ? QString() : a->gogLayouts().first().folder);
    bool capital = false, lower = false;
    for (const auto &g : a->gogLayouts()) {
        if (g.exe == "Vampire.exe") capital = true;
        if (g.exe == "vampire.exe") lower = true;
    }
    check("and both spellings of the exe are candidates", capital && lower);

    check("the install root is both deploy root and game root",
          a->dataSubdir() == "." && a->gameRootFromData() == ".");
    // A mod here IS a root folder, launched with -game. Routing a loose tree
    // would have to guess which content folder the user plays, and the two
    // carry no marker file to tell them apart.
    check("a plain overlay: no loose route to guess a content folder with",
          a->looseContentSubdir().isEmpty() && a->rootMarkerFiles().isEmpty()
              && a->looseArchiveSubdir().isEmpty());
    check("the install's own four folders, the patch's among them",
          a->gameFolders()
              == QStringList({"Bin", "Docs", "Vampire", "Unofficial_Patch"}),
          a->gameFolders().join(','));
    check("its Nexus section is vampirebloodlines, and resolves back",
          GameAdapterRegistry::findByNexusDomain("vampirebloodlines") == a);
    check("and it says so: nobody here has it installed yet",
          !a->deployProven());
}

static void testDaggerfallUnityAdapter()
{
    std::cout << "\n[Daggerfall Unity: a .dfmod into StreamingAssets/Mods]\n";
    const GameAdapter *a = GameAdapterRegistry::find("daggerfallunity");
    check("it exists", a != nullptr);
    if (!a) return;

    check("GOG only, installDirectory \"Daggerfall Unity\"",
          a->steamAppId().isEmpty() && !a->gogLayouts().isEmpty()
              && a->gogLayouts().first().folder == "Daggerfall Unity"
              && a->gogLayouts().first().exe == "DaggerfallUnity.exe",
          a->gogLayouts().isEmpty() ? QString() : a->gogLayouts().first().folder);
    check("the install root is both deploy root and game root",
          a->dataSubdir() == "." && a->gameRootFromData() == ".");
    check("a .dfmod goes to one fixed folder, wherever the download kept it",
          a->looseArchiveSubdir() == "DaggerfallUnity_Data/StreamingAssets/Mods"
              && a->looseArchiveExts() == QStringList({".dfmod"}),
          a->looseArchiveSubdir() + " <- " + a->looseArchiveExts().join(','));
    // The other shape: a loose pack of textures or quests, which the engine
    // reads from StreamingAssets and not from the install root.
    check("and a bare Textures/ or Quests/ tree goes to StreamingAssets",
          a->looseContentSubdir() == "DaggerfallUnity_Data/StreamingAssets",
          a->looseContentSubdir());
    check("which is inside a declared folder, so a full path is left alone",
          a->gameFolders().contains("DaggerfallUnity_Data"),
          a->gameFolders().join(','));
    check("the folder list is GOG's own depot listing",
          a->gameFolders()
              == QStringList({"DAGGER", "DaggerfallUnity_Data", "MonoBleedingEdge",
                              "reshade-shaders", "screenshots"}),
          a->gameFolders().join(','));
    check("its Nexus section is daggerfallunity, and resolves back",
          GameAdapterRegistry::findByNexusDomain("daggerfallunity") == a);
    check("and it says so: nobody here has it installed yet",
          !a->deployProven());
}

} // namespace shelf_section

// The three games whose mods live in the user's Documents rather than in the
// install. What each test pins is that the adapter sends the deploy OUT of
// the game folder, because putting a mod in the install is not a smaller
// mistake here - it is the one place the engine will certainly not look.
static void testDocumentsGames()
{
    std::cout << "\n[the games that read their mods from Documents]\n";
    const GameAdapter *da  = GameAdapterRegistry::find("dragonage");
    const GameAdapter *dos = GameAdapterRegistry::find("divinityoriginalsin2");
    const GameAdapter *nwn = GameAdapterRegistry::find("neverwinter");
    check("all three exist", da && dos && nwn);
    if (!da || !dos || !nwn) return;

    for (const GameAdapter *a : {da, dos, nwn}) {
        // dataSubdir non-empty is what makes a Deploy entry appear at all, so
        // these still declare it even though the deploy goes elsewhere. The
        // game root walks back to the install: all three keep their program
        // a folder or two down, and the exe check and the moved-game follower
        // both read that root even though no mod is written there.
        check("it deploys", a->dataSubdir() == ".", a->id());
        check("and its game root walks back to the install",
              a->gameRootFromData() == QStringLiteral("..")
                  || a->gameRootFromData() == QStringLiteral("../.."),
              a->id() + ": " + a->gameRootFromData());
        check("and it says the mods go to Documents",
              !a->documentsSubdir().isEmpty(), a->id());
        check("a relative path, no leading slash, no drive letter",
              !a->documentsSubdir().startsWith('/')
                  && !a->documentsSubdir().contains(':')
                  && !a->documentsSubdir().contains('\\'),
              a->documentsSubdir());
        check("nobody here has it installed, so it says experimental",
              !a->deployProven(), a->id());
        check("its Nexus section is its id, and resolves back",
              GameAdapterRegistry::findByNexusDomain(a->id()) == a, a->id());
    }

    check("Dragon Age's override folder, four levels into Documents",
          da->documentsSubdir() == "BioWare/Dragon Age/packages/core/override",
          da->documentsSubdir());
    // A .dazip is a package for BioWare's own installer, which also writes
    // the mod into AddIns.xml. Dropped into override it does nothing, so it
    // is named as what it is rather than placed where it will be ignored.
    check("and a .dazip is declared as somebody else's installer",
          da->externalInstaller().exts == QStringList{".dazip"}
              && !da->externalInstaller().name.isEmpty(),
          da->externalInstaller().exts.join(','));
    check("Steam's Ultimate Edition app id, and the exe in bin_ship",
          da->steamAppId() == "47810"
              && da->steamLayout().exe == "bin_ship/DAOrigins.exe",
          da->steamLayout().exe);

    check("Divinity's Mods folder, under the Definitive Edition's own name",
          dos->documentsSubdir()
              == "Larian Studios/Divinity Original Sin 2 Definitive Edition/Mods",
          dos->documentsSubdir());
    check("Steam 435150, and the Definitive Edition exe tried first",
          dos->steamAppId() == "435150"
              && dos->steamLayout().exe == "DefEd/bin/EoCApp.exe"
              && dos->steamLayout().otherExes == QStringList{"bin/EoCApp.exe"},
          dos->steamLayout().exe);

    // The one that needed new machinery.
    check("Neverwinter's folder is Documents/Neverwinter Nights itself",
          nwn->documentsSubdir() == "Neverwinter Nights", nwn->documentsSubdir());
    check("Steam 704450, and both the Windows and the native Linux program",
          nwn->steamAppId() == "704450"
              && nwn->steamLayout().exe == "bin/win32/nwmain.exe"
              && nwn->steamLayout().otherExes
                     == QStringList{"bin/linux-x86_64/nwmain-linux"},
          nwn->steamLayout().otherExes.join(','));
    const auto routes = nwn->extensionRoutes();
    check("it files a mod's files by suffix", !routes.isEmpty(),
          QString::number(routes.size()));
    const auto destOf = [&routes](const QString &ext) {
        for (const auto &r : routes) if (r.first == ext) return r.second;
        return QString();
    };
    check("a .hak goes to hak/, a .mod to modules/, a .tlk to tlk/",
          destOf(".hak") == "hak" && destOf(".mod") == "modules"
              && destOf(".tlk") == "tlk",
          destOf(".hak") + "/" + destOf(".mod") + "/" + destOf(".tlk"));
    check("and the loose resources go to override/",
          destOf(".2da") == "override" && destOf(".dds") == "override"
              && destOf(".utc") == "override",
          destOf(".2da"));
    // root_routes runs one looseRoute per rule and none of them reads what an
    // earlier one took, so two rules claiming one file would both place it.
    // Disjointness is what makes the table unambiguous, not its order.
    QSet<QString> seen;
    bool          disjoint = true;
    for (const auto &r : routes) {
        if (r.first.isEmpty() || !r.first.startsWith('.')) disjoint = false;
        if (seen.contains(r.first)) disjoint = false;
        seen.insert(r.first);
    }
    check("every suffix appears once and starts with a dot", disjoint,
          QString::number(seen.size()) + " of " + QString::number(routes.size()));
    // A file whose suffix is in no rule must be left alone rather than swept
    // into override, or a readme ends up in a folder the engine reads.
    check("a readme's suffix is deliberately not in the table",
          destOf(".txt").isEmpty() && destOf(".ini").isEmpty()
              && destOf(".md").isEmpty());
    check("the folder list names the game's own and the mod folders",
          nwn->gameFolders().contains("override") && nwn->gameFolders().contains("hak")
              && nwn->gameFolders().contains("data"),
          nwn->gameFolders().join(','));

    // No other game may acquire either field by accident: both change where
    // a deploy writes, which is the one thing a mod manager must not get
    // wrong quietly.
    QStringList withDocs, withExts;
    for (const GameAdapter *a : GameAdapterRegistry::all()) {
        if (!a->documentsSubdir().isEmpty())  withDocs << a->id();
        if (!a->extensionRoutes().isEmpty())  withExts << a->id();
    }
    withDocs.sort();
    check("exactly three games deploy into Documents",
          withDocs == QStringList({"divinityoriginalsin2", "dragonage", "neverwinter"}),
          withDocs.join(','));
    check("and exactly one files its mods by suffix",
          withExts == QStringList{"neverwinter"}, withExts.join(','));
}

static void run_shelf_adapters()
{
    std::cout << "=== Six more adapters ===\n";
    shelf_section::testSilentHillAdapters();
    shelf_section::testAtomfallAdapter();
    shelf_section::testSekiroAdapter();
    shelf_section::testBloodlinesAdapter();
    shelf_section::testDaggerfallUnityAdapter();
    testDocumentsGames();
}

static void run_bethesda_archives()
{
    std::cout << "=== bethesda_archives tests ===\n";
    archives_section::testAppendToExisting();
    archives_section::testNoArchiveSection();
    archives_section::testNoSeedNeverInventsArchiveList();
    archives_section::testDedup();
    archives_section::testAddsMissingInvalidationKeys();
    archives_section::testIdempotent();
}

// -- bethesda_custom_ini -------------------------------------------------------
namespace custom_ini_section {

static QString keyValue(const QString &ini, const QString &key)
{
    for (const QString &raw : ini.split('\n')) {
        QString l = raw; if (l.endsWith('\r')) l.chop(1);
        if (l.trimmed().startsWith(key + "=", Qt::CaseInsensitive))
            return l.mid(l.indexOf('=') + 1);
    }
    return {};
}

static void testCreatesFromNothing()
{
    std::cout << "\n[Custom.ini: created from empty input]\n";
    // The normal case: neither FO4 nor Starfield ships this file, so the deploy
    // path hands us empty text and expects a complete, valid ini back.
    const QString out = bethesda_custom_ini::configureCustomIni(QString());
    check("[Archive] section present", out.contains("[Archive]"));
    check("loose files enabled (bInvalidateOlderFiles)",
          out.contains("bInvalidateOlderFiles=1"));
    check("loose files enabled (sResourceDataDirsFinal empty)",
          out.contains("sResourceDataDirsFinal=\r\n"), out);
    check("does not open with a blank line", !out.startsWith("\r\n"), out);
    check("output is CRLF", out.contains("\r\n"));
}

// The archive-list keys REPLACE the base ini's value instead of extending it,
// so writing one that holds only the mod's archives unloads every vanilla one.
// We must never author or rewrite them.
static void testNeverTouchesArchiveLists()
{
    std::cout << "\n[Custom.ini: archive-list keys are never authored or rewritten]\n";
    const QString fresh = bethesda_custom_ini::configureCustomIni(QString());
    for (const char *key : {"sResourceIndexFileList", "sResourceArchive2List",
                            "sResourceArchiveList2", "sResourceArchiveList"}) {
        check(QString("%1 not invented").arg(key).toUtf8().constData(),
              !fresh.contains(key, Qt::CaseInsensitive), fresh);
    }

    // A user's existing list must survive byte-for-byte.
    const QString userList =
        "[Archive]\r\n"
        "sResourceIndexFileList=Starfield - Textures01.ba2, MyMod - Textures.ba2\r\n";
    const QString out = bethesda_custom_ini::configureCustomIni(userList);
    check("existing vanilla+mod archive list preserved verbatim",
          keyValue(out, "sResourceIndexFileList")
              == "Starfield - Textures01.ba2, MyMod - Textures.ba2",
          keyValue(out, "sResourceIndexFileList"));
    check("invalidation still added alongside it",
          out.contains("bInvalidateOlderFiles=1") && out.contains("sResourceDataDirsFinal="));
}

static void testExtendsExistingSection()
{
    std::cout << "\n[Custom.ini: existing [Archive] extended, not replaced]\n";
    const QString ini =
        "[General]\r\nsTestFile1=MyMod.esm\r\n"
        "[Archive]\r\nbInvalidateOlderFiles=0\r\n";
    const QString out = bethesda_custom_ini::configureCustomIni(ini);
    check("invalidation flipped on", out.contains("bInvalidateOlderFiles=1"));
    check("old value gone", !out.contains("bInvalidateOlderFiles=0"));
    check("missing data-dirs key added", out.contains("sResourceDataDirsFinal="));
    check("unrelated section preserved",
          out.contains("[General]") && out.contains("sTestFile1=MyMod.esm"));
}

static void testIdempotent()
{
    std::cout << "\n[Custom.ini: re-running is a no-op]\n";
    const QString once  = bethesda_custom_ini::configureCustomIni(QString());
    const QString twice = bethesda_custom_ini::configureCustomIni(once);
    check("second run changes nothing", once == twice, twice, once);
    check("only one invalidation key",
          archives_section::count(twice, "bInvalidateOlderFiles", Qt::CaseInsensitive) == 1,
          twice);
    check("no blank line accumulated",
          archives_section::count(twice, "\r\n\r\n", Qt::CaseSensitive) == 0, twice);
}

static void testStrayArchiveDetection()
{
    std::cout << "\n[strayArchives: exactly the archives the engine will not auto-load]\n";
    // "<Plugin> - Main.ba2" / "- Textures.ba2" / "<Plugin>.ba2" auto-load.
    const QStringList ba2s = { "MyMod - Main.ba2", "MyMod - Textures.ba2",
                               "MyMod.ba2", "Orphan.ba2" };
    const QStringList plugins = { "MyMod.esm" };
    check("plugin-matched archives are not reported",
          bethesda_custom_ini::strayArchives(ba2s, plugins) == QStringList{"Orphan.ba2"},
          bethesda_custom_ini::strayArchives(ba2s, plugins).join(", "));

    // Regression: a bare startsWith() test called this covered, so an archive
    // that never loads was silently not reported.
    const QStringList sneaky = { "MyModPatch - Main.ba2" };
    check("a name merely PREFIXED by a plugin stem is still stray",
          bethesda_custom_ini::strayArchives(sneaky, plugins) == sneaky,
          bethesda_custom_ini::strayArchives(sneaky, plugins).join(", "));

    check("no plugins means every archive is stray",
          bethesda_custom_ini::strayArchives(ba2s, {}).size() == 4);
    check("no archives means nothing stray",
          bethesda_custom_ini::strayArchives({}, plugins).isEmpty());
}
} // namespace custom_ini_section

static void run_bethesda_custom_ini()
{
    std::cout << "=== bethesda_custom_ini tests ===\n";
    custom_ini_section::testCreatesFromNothing();
    custom_ini_section::testNeverTouchesArchiveLists();
    custom_ini_section::testExtendsExistingSection();
    custom_ini_section::testIdempotent();
    custom_ini_section::testStrayArchiveDetection();
}

static void run_proton_paths()
{
    std::cout << "=== proton path tests ===\n";

    const QString root = "/home/u/.local/share/Steam/steamapps/compatdata";

    {
        const QString p = proton::prefixUserDir(root, "22330");
        check("prefixUserDir builds the steamuser profile path",
              p == root + "/22330/pfx/drive_c/users/steamuser", p);
        check("prefixUserDir empty when appId empty",
              proton::prefixUserDir(root, "").isEmpty());
        check("prefixUserDir empty when root empty",
              proton::prefixUserDir("", "22330").isEmpty());
    }

    // localAppData: where Plugins.txt lives
    {
        const QString pu = proton::prefixUserDir(root, "22330");
        check("localAppData with folder -> AppData/Local/<folder>",
              proton::localAppData(pu, "Oblivion") == pu + "/AppData/Local/Oblivion",
              proton::localAppData(pu, "Oblivion"));
        check("localAppData without folder -> AppData/Local",
              proton::localAppData(pu) == pu + "/AppData/Local");
        check("localAppData empty when prefix empty",
              proton::localAppData("", "Oblivion").isEmpty());
    }

    // myGamesDirs: where the engine .ini lives, both variants in order
    {
        const QString pu = "/p/users/steamuser";
        const QStringList d = proton::myGamesDirs(pu, "Oblivion");
        check("myGamesDirs returns two candidates", d.size() == 2,
              QString::number(d.size()));
        check("myGamesDirs[0] = Documents/My Games (newer Proton)",
              d.value(0) == pu + "/Documents/My Games/Oblivion", d.value(0));
        check("myGamesDirs[1] = My Documents/My Games (older)",
              d.value(1) == pu + "/My Documents/My Games/Oblivion", d.value(1));
        check("myGamesDirs without folder stops at My Games",
              proton::myGamesDirs(pu).value(0) == pu + "/Documents/My Games");
    }

    // documentsDirs: where a game that keeps its MODS in Documents reads them
    // (GameAdapter::documentsSubdir). One level up from My Games, same two
    // spellings, and `sub` may be several levels deep - Dragon Age's is four.
    {
        const QString pu = "/p/users/steamuser";
        const QStringList d =
            proton::documentsDirs(pu, "BioWare/Dragon Age/packages/core/override");
        check("documentsDirs returns two candidates", d.size() == 2,
              QString::number(d.size()));
        check("documentsDirs[0] = Documents (newer Proton)",
              d.value(0) == pu + "/Documents/BioWare/Dragon Age/packages/core/override",
              d.value(0));
        check("documentsDirs[1] = My Documents (older)",
              d.value(1)
                  == pu + "/My Documents/BioWare/Dragon Age/packages/core/override",
              d.value(1));
        check("documentsDirs without a sub stops at Documents",
              proton::documentsDirs(pu).value(0) == pu + "/Documents",
              proton::documentsDirs(pu).value(0));
        check("and an empty prefix gives nothing, not /Documents",
              proton::documentsDirs(QString(), "Larian Studios").isEmpty());
    }

    {
        const QStringList common = {
            "/home/u/.local/share/Steam/steamapps/common",
            "/mnt/games/SteamLibrary/steamapps/common",
            "/weird/path/not/matching",                     // skipped
            "/home/u/.local/share/Steam/steamapps/common",  // dup -> collapsed
        };
        const QStringList cd = proton::compatdataRootsFromCommon(common);
        check("compatdataRootsFromCommon maps common->compatdata + dedups",
              cd == QStringList({
                  "/home/u/.local/share/Steam/steamapps/compatdata",
                  "/mnt/games/SteamLibrary/steamapps/compatdata",
              }),
              cd.join(" | "));
        check("compatdataRootsFromCommon empty input -> empty",
              proton::compatdataRootsFromCommon({}).isEmpty());
    }

    // A remembered prefix path after the game moved to another drive.
    //
    // Verbatim from the install that prompted this: Skyrim was reinstalled
    // onto a second NVMe, so Data/ resolves to the 4 TB library while the
    // remembered Plugins.txt still named the 2 TB one. The old prefix is
    // still there and still readable - which is exactly why "does the file
    // exist" kept choosing it, and the load order went where the game would
    // never read it.
    {
        const QStringList live = {
            "/mnt/nvme_4TB/SteamLibrary/steamapps/compatdata",
            "/home/u/.local/share/Steam/steamapps/compatdata",
        };
        const QString stale =
            "/mnt/nvme_2TB/SteamLibrary/steamapps/compatdata/489830/pfx/drive_c"
            "/users/steamuser/AppData/Local/Skyrim Special Edition/Plugins.txt";
        const QString current =
            "/mnt/nvme_4TB/SteamLibrary/steamapps/compatdata/489830/pfx/drive_c"
            "/users/steamuser/AppData/Local/Skyrim Special Edition/Plugins.txt";

        // The derivation that produces `live` in the first place. Without it
        // a game on a second drive is only ever looked for in the default
        // Steam locations, which name the first library and nothing else.
        check("the install's own library gives its compatdata root",
              proton::compatdataRootForInstall(
                  "/mnt/nvme_4TB/SteamLibrary/steamapps/common/Skyrim Special Edition/Data")
                  == "/mnt/nvme_4TB/SteamLibrary/steamapps/compatdata");
        check("and the abandoned library gives a different one",
              proton::compatdataRootForInstall(
                  "/mnt/nvme_2TB/SteamLibrary/steamapps/common/Skyrim Special Edition/Data")
                  == "/mnt/nvme_2TB/SteamLibrary/steamapps/compatdata");
        check("an install outside any Steam library gives nothing",
              proton::compatdataRootForInstall("/opt/games/Skyrim/Data").isEmpty()
              && proton::compatdataRootForInstall("").isEmpty());

        // End to end: the real pair off the machine that reported this. The
        // remembered Plugins.txt must lose to the library the game is in.
        const QStringList derived = {
            proton::compatdataRootForInstall(
                "/mnt/nvme_4TB/SteamLibrary/steamapps/common/Skyrim Special Edition/Data")
        };
        check("so the stale Plugins.txt is rejected against the real install",
              !proton::prefixPathBelongsTo(stale, derived));
        check("while the one in the new library is kept",
              proton::prefixPathBelongsTo(current, derived));

        check("a prefix in the game's own library is kept",
              proton::prefixPathBelongsTo(current, live));
        check("one left behind in the old library is not",
              !proton::prefixPathBelongsTo(stale, live));
        check("the home library counts too",
              proton::prefixPathBelongsTo(
                  "/home/u/.local/share/Steam/steamapps/compatdata/489830/pfx/x",
                  live));
        // The user's own choice is never second-guessed: a Heroic or Lutris
        // prefix is not under steamapps/compatdata at all.
        check("a hand-set path outside any Steam prefix is left alone",
              proton::prefixPathBelongsTo(
                  "/home/u/Games/Heroic/Prefixes/Skyrim/pfx/drive_c/x", live));
        check("and so is a plain path",
              proton::prefixPathBelongsTo("/somewhere/Plugins.txt", live));
        check("with no roots at all, only Steam prefixes are rejected",
              !proton::prefixPathBelongsTo(stale, {})
              && proton::prefixPathBelongsTo("/somewhere/Plugins.txt", {}));
        // Trailing slashes and doubled separators must not change the answer.
        check("roots are compared as cleaned paths",
              proton::prefixPathBelongsTo(
                  current, {"/mnt/nvme_4TB/SteamLibrary/steamapps/compatdata/"}));
    }
}

namespace adapters_section {

// empty id breaks profile lookup; empty displayName = blank menu entry
static void testAllAdaptersHaveBasicIdentity()
{
    std::cout << "\n-- adapters: every entry has id + displayName --\n";
    for (const GameAdapter *a : GameAdapterRegistry::all()) {
        check("non-empty id",
              !a->id().isEmpty(),
              QStringLiteral("displayName=%1").arg(a->displayName()));
        check("non-empty displayName",
              !a->displayName().isEmpty(),
              QStringLiteral("id=%1").arg(a->id()));
    }
}

// duplicate ids shadow each other - second is unreachable via find()
static void testIdsAreUnique()
{
    std::cout << "\n-- adapters: ids are unique --\n";
    QSet<QString> seen;
    bool clean = true;
    for (const GameAdapter *a : GameAdapterRegistry::all()) {
        if (seen.contains(a->id())) {
            clean = false;
            std::cout << "    duplicate id: " << a->id().toStdString() << "\n";
        }
        seen.insert(a->id());
    }
    check("no duplicate ids", clean);
}

// find()==nullptr = unknown game (fall back to file picker); known ids must resolve
static void testFindLookup()
{
    std::cout << "\n-- adapters: find() round-trips known and unknown ids --\n";
    const GameAdapter *m = GameAdapterRegistry::find("morrowind");
    check("find(morrowind) is non-null", m != nullptr);
    if (m) check("find(morrowind) returns the OpenMW adapter",
                 m->isMorrowind());

    check("find(\"\") is null",     GameAdapterRegistry::find("") == nullptr);
    check("find(unknown) is null",  GameAdapterRegistry::find("nope") == nullptr);
}

// hasLauncher() = "any layout declares a launcher". Pin known cases so a
// refactor doesn't silently flip toolbar visibility.
static void testHasLauncherDerivedFromLayouts()
{
    std::cout << "\n-- adapters: hasLauncher() reflects layout data --\n";
    const auto *fnv = GameAdapterRegistry::find("falloutnewvegas");
    check("Fallout NV declares a launcher",  fnv && fnv->hasLauncher());

    const auto *flondon = GameAdapterRegistry::find("falloutlondon");
    // total conversion forces hasLauncher() false even though its borrowed
    // Steam folder lists Fallout4Launcher.exe
    check("Fallout London hides the launcher",
          flondon && !flondon->hasLauncher());

    const auto *cyber = GameAdapterRegistry::find("cyberpunk2077");
    // Both layouts name REDprelauncher. Until they did, hasLauncher() was
    // false and the toolbar hid the Launcher button for this profile, so
    // Start and Launcher resolved to the same exe and neither could skip the
    // prelauncher - the split every other game gets.
    check("Cyberpunk 2077 declares its prelauncher", cyber && cyber->hasLauncher());
}

// pinned subset feeds the toolbar's "switch game" section; OpenMW (Morrowind)
// must be in it
static void testPinnedContainsOpenMW()
{
    std::cout << "\n-- adapters: pinned() includes OpenMW (Morrowind) --\n";
    bool foundOpenMW = false;
    for (const GameAdapter *a : GameAdapterRegistry::pinned()) {
        if (a->isMorrowind()) { foundOpenMW = true; break; }
    }
    check("Morrowind is pinned", foundOpenMW);
}

// deployProven() decides one thing: whether the Deploy entry wears
// "(experimental)". One blanket warning over every game said nothing, so the
// games nobody has run a deploy on for real are the ones that carry it.
//
// Both directions are checked. Saying "experimental" over Skyrim is the bug
// this replaced; dropping it from a game built against a folder of empty
// files would be a worse one.
static void testDeployProvenMarksOnlyTheUntriedGames()
{
    std::cout << "\n-- adapters: deployProven() names the games nobody has tried --\n";
    // Every adapter whose own comment says it was built against a fake
    // install, or is unpinned until a real one has been through a deploy.
    static const char *kUntried[] = {
        "mafia3", "mafiadefinitiveedition", "mafia2", "mafia2definitiveedition",
        "mafiatheoldcountry", "conanexiles", "gta5enhanced",
        "farcry4", "farcry5", "farcry6", "farcryprimal", "farcrynewdawn",
        "kingdomcomedeliverance", "kingdomcomedeliverance2",
        // Added with Steam's records but no copy on the machine to try.
        "wuchangfallenfeathers", "enotria", "hogwartslegacy",
        "residentevil2", "residentevil3", "residentevil4", "devilmaycry5",
        "subnautica", "subnauticabelowzero",
    };
    // The counterpart: added in the same batch, but installed here, so their
    // layout was read off disk rather than taken from a record.
    static const char *kReadOffDisk[] = {
        "sekiro", "eldenring", "silenthillf", "silenthill2", "ghostrunner2",
        "horizonzerodawn", "yakuzakiwami", "starcrawlers",
        "starcrawlerschimera",
    };
    QStringList notRead;
    for (const char *id : kReadOffDisk) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(id));
        if (!a || !a->deployProven()) notRead << QLatin1String(id);
    }
    check("the ones read off a real install are not called experimental",
          notRead.isEmpty(), notRead.join(QStringLiteral(", ")));

    // And the third case, which was in the list above until the 0.79 audit
    // asked what the label is for. Its layout WAS read off the install, so by
    // the rule above it should be proven - but the label is about the deploy,
    // not the layout, and Frostbite reads no loose file: the .fbmod every mod
    // for this game ships as does nothing whatsoever when deployed. There is
    // no deploy here worth proving, so the entry says "(experimental)" and the
    // release note says why. It keeps its own group rather than being dropped
    // from the test, so that the exception is visible and has to be argued
    // with rather than merely edited.
    static const char *kReadOffDiskButNothingToProve[] = {"masseffectandromeda"};
    QStringList overclaiming;
    for (const char *id : kReadOffDiskButNothingToProve) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(id));
        if (!a || a->deployProven()) overclaiming << QLatin1String(id);
    }
    check("a game whose mods the deploy cannot use says experimental anyway",
          overclaiming.isEmpty(), overclaiming.join(QStringLiteral(", ")));
    QStringList missing, wrong;
    for (const char *id : kUntried) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(id));
        if (!a) missing << QLatin1String(id);
        else if (a->deployProven()) wrong << QLatin1String(id);
    }
    check("every untried game is in the registry", missing.isEmpty(),
          missing.join(QStringLiteral(", ")));
    check("and none of them is claimed as proven", wrong.isEmpty(),
          wrong.join(QStringLiteral(", ")));

    // The games people actually play, including the one a Nexus report
    // confirmed is working.
    static const char *kProven[] = {
        "morrowind", "skyrimspecialedition", "skyrimanniversaryedition",
        "fallout4", "cyberpunk2077",
    };
    QStringList cryingWolf;
    for (const char *id : kProven) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(id));
        if (!a || !a->deployProven()) cryingWolf << QLatin1String(id);
    }
    check("the games people play do not say experimental", cryingWolf.isEmpty(),
          cryingWolf.join(QStringLiteral(", ")));
    // The untried ones are the exception, not the rule: if this ever flips,
    // the default has been set the wrong way round.
    int untried = 0;
    for (const GameAdapter *a : GameAdapterRegistry::all())
        if (!a->deployProven()) ++untried;
    check("most of the registry is proven", untried * 2 < GameAdapterRegistry::all().size(),
          QStringLiteral("%1 untried of %2")
              .arg(untried).arg(GameAdapterRegistry::all().size()));
}

// builtin subset (first-run wizard chooser) must be a subset of all() and
// include OpenMW
static void testBuiltinIsSubsetOfAll()
{
    std::cout << "\n-- adapters: builtin() ⊆ all() --\n";
    QSet<QString> allIds;
    for (const GameAdapter *a : GameAdapterRegistry::all()) allIds.insert(a->id());

    bool subset = true;
    bool foundOpenMW = false;
    for (const GameAdapter *a : GameAdapterRegistry::builtin()) {
        if (!allIds.contains(a->id())) {
            subset = false;
            std::cout << "    builtin id not in all(): "
                      << a->id().toStdString() << "\n";
        }
        if (a->isMorrowind()) foundOpenMW = true;
    }
    check("every builtin id appears in all()", subset);
    check("builtin() includes Morrowind",      foundOpenMW);
}

// misclassification routes a game through the wrong load-order writer. One
// case per LoadOrderStyle, plus the data-dir/config-name fields Oblivion needs.
// Unclassified games must stay Unknown or they get treated as managed.
static void testLoadOrderClassification()
{
    std::cout << "\n-- adapters: load-order style classification --\n";
    const auto *mw = GameAdapterRegistry::find("morrowind");
    check("Morrowind -> OpenMW style",
          mw && mw->loadOrderStyle() == LoadOrderStyle::OpenMW);

    const auto *ob = GameAdapterRegistry::find("oblivion");
    check("Oblivion -> TimestampPluginsTxt style",
          ob && ob->loadOrderStyle() == LoadOrderStyle::TimestampPluginsTxt);
    check("Oblivion data subdir is Data",
          ob && ob->dataSubdir() == QStringLiteral("Data"));
    check("Oblivion config folder names resolve to Oblivion",
          ob && ob->localAppDataName() == QStringLiteral("Oblivion")
             && ob->myGamesName() == QStringLiteral("Oblivion"));

    const auto *se = GameAdapterRegistry::find("skyrimspecialedition");
    check("Skyrim SE -> AsteriskPluginsTxt style",
          se && se->loadOrderStyle() == LoadOrderStyle::AsteriskPluginsTxt);

    const auto *fo4 = GameAdapterRegistry::find("fallout4");
    check("Fallout 4 -> AsteriskPluginsTxt style",
          fo4 && fo4->loadOrderStyle() == LoadOrderStyle::AsteriskPluginsTxt);
    const auto *fnv = GameAdapterRegistry::find("falloutnewvegas");
    check("Fallout NV -> TimestampPluginsTxt style",
          fnv && fnv->loadOrderStyle() == LoadOrderStyle::TimestampPluginsTxt);
    const auto *fo3 = GameAdapterRegistry::find("fallout3");
    check("Fallout 3 -> TimestampPluginsTxt + FalloutNV/Fallout3 config names",
          fo3 && fo3->loadOrderStyle() == LoadOrderStyle::TimestampPluginsTxt
              && fo3->localAppDataName() == QStringLiteral("Fallout3")
              && fnv && fnv->localAppDataName() == QStringLiteral("FalloutNV"));

    const auto *cyber = GameAdapterRegistry::find("cyberpunk2077");
    check("unclassified game stays Unknown",
          cyber && cyber->loadOrderStyle() == LoadOrderStyle::Unknown);

    // Oblivion lists OBSE loaders, xOBSE first; unclassified games have none
    check("Oblivion lists OBSE loaders, xOBSE first",
          ob && ob->scriptExtenderLoaders().value(0) == QStringLiteral("xobse_loader.exe")
             && ob->scriptExtenderLoaders().contains(QStringLiteral("obse_loader.exe")));
    check("unclassified game has no script extender",
          cyber && cyber->scriptExtenderLoaders().isEmpty());
}

// Archive config used to be `if (id != "oblivion") return;` inside the deploy
// path, so every other engine deployed its mods and then loaded none of the
// loose ones. It is adapter data now, and these pin it per engine family so a
// newly classified game cannot quietly inherit "no archive config".
static void testArchiveConfigPerEngineFamily()
{
    std::cout << "\n[archiveConfig: each classified engine says how to load loose files]\n";
    using Style = GameAdapter::ArchiveConfig::Style;
    auto cfg = [](const char *id) {
        const GameAdapter *a = GameAdapterRegistry::find(id);
        return a ? a->archiveConfig() : GameAdapter::ArchiveConfig{};
    };

    // Modern family: a *Custom.ini the game does not ship, so it gets created.
    for (const char *id : {"fallout4", "starfield"}) {
        const auto c = cfg(id);
        check(QString("%1 uses the modern custom-ini style").arg(id).toUtf8().constData(),
              c.style == Style::ModernCustomIni);
        check(QString("%1 targets a Custom ini and creates it").arg(id).toUtf8().constData(),
              c.iniName.endsWith("Custom.ini") && c.createIfMissing, c.iniName);
        check(QString("%1 looks for .ba2").arg(id).toUtf8().constData(),
              c.archiveSuffix == ".ba2", c.archiveSuffix);
    }
    check("fallout4 writes Fallout4Custom.ini",
          cfg("fallout4").iniName == "Fallout4Custom.ini", cfg("fallout4").iniName);

    // Gamebryo family: edits an ini the game ships, so never created.
    for (const char *id : {"oblivion", "falloutnewvegas", "fallout3"}) {
        const auto c = cfg(id);
        check(QString("%1 uses the Gamebryo SArchiveList style").arg(id).toUtf8().constData(),
              c.style == Style::GamebryoArchiveList);
        check(QString("%1 never creates the ini").arg(id).toUtf8().constData(),
              !c.createIfMissing);
        check(QString("%1 looks for .bsa").arg(id).toUtf8().constData(),
              c.archiveSuffix == ".bsa", c.archiveSuffix);
    }
    check("New Vegas edits Fallout.ini",
          cfg("falloutnewvegas").iniName == "Fallout.ini", cfg("falloutnewvegas").iniName);
    check("New Vegas carries its own vanilla seed, not Oblivion's",
          cfg("falloutnewvegas").vanillaSeed.contains("Fallout - Textures.bsa")
              && !cfg("falloutnewvegas").vanillaSeed.contains("Oblivion - Meshes.bsa"),
          cfg("falloutnewvegas").vanillaSeed.join(", "));
    check("Fallout 3 ships no seed rather than a guessed one",
          cfg("fallout3").vanillaSeed.isEmpty());

    // Skyrim SE genuinely needs nothing: loose files and name-matched BSAs
    // both load on their own.
    check("Skyrim SE correctly has no archive config",
          cfg("skyrimspecialedition").style == Style::None);
}

static void testFallout4IsDiscoverable()
{
    std::cout << "\n[Fallout 4: fully classified AND reachable from the menu]\n";
    const GameAdapter *fo4 = GameAdapterRegistry::find("fallout4");
    check("fallout4 adapter exists", fo4 != nullptr);
    if (!fo4) return;
    check("deployable (Data/ declared)", fo4->dataSubdir() == "Data");
    check("'*'-prefixed Plugins.txt style",
          fo4->loadOrderStyle() == LoadOrderStyle::AsteriskPluginsTxt);
    check("F4SE loader listed",
          fo4->scriptExtenderLoaders().contains("f4se_loader.exe"));
    // It was fully classified but unpinned, so working support sat behind
    // Settings > Show all games.
    check("pinned, so it appears without 'Show all games'", fo4->pinned());
    check("still out of the first-run chooser (unverified on a real install)",
          !fo4->builtin());
}

// Starfield was pinned and detectable but left at every "not a managed title"
// default, so Deploy stayed hidden and no Plugins.txt was ever written. These
// pin the classification that turns the generic Bethesda machinery on.
static void testStarfieldIsFullyClassified()
{
    std::cout << "\n[Starfield: classified for deploy + Plugins.txt]\n";
    const GameAdapter *sf = GameAdapterRegistry::find("starfield");
    check("starfield adapter exists", sf != nullptr);
    if (!sf) return;
    check("uses the '*'-prefixed Plugins.txt style (as Skyrim SE / FO4)",
          sf->loadOrderStyle() == LoadOrderStyle::AsteriskPluginsTxt);
    check("declares Data/ so the deploy actions are visible",
          sf->dataSubdir() == QStringLiteral("Data"), sf->dataSubdir());
    check("AppData/Local folder set (Plugins.txt lives there)",
          sf->localAppDataName() == QStringLiteral("Starfield"), sf->localAppDataName());
    check("My Games folder set (StarfieldCustom.ini lives there)",
          sf->myGamesName() == QStringLiteral("Starfield"), sf->myGamesName());
    check("SFSE loader listed",
          sf->scriptExtenderLoaders().contains(QStringLiteral("sfse_loader.exe")),
          sf->scriptExtenderLoaders().join(", "));
    check("stays out of the first-run chooser until verified on a real install",
          !sf->builtin());
}

// Enderal's ids must equal the Nexus game domains - that's what routes nxm://
// downloads and the Wabbajack import table with no extra mapping - and the SE
// edition mirrors Skyrim SE's deploy classification while the LE-engine
// original stays modlists-only (no Deploy actions).
static void testEnderalClassification()
{
    std::cout << "\n[Enderal: SE fully classified, original modlists-only]\n";
    const GameAdapter *se = GameAdapterRegistry::find("enderalspecialedition");
    check("enderalspecialedition adapter exists (id == Nexus domain)", se != nullptr);
    if (se) {
        check("SE uses the '*'-prefixed Plugins.txt style",
              se->loadOrderStyle() == LoadOrderStyle::AsteriskPluginsTxt);
        check("SE declares Data/ so the deploy actions are visible",
              se->dataSubdir() == QStringLiteral("Data"), se->dataSubdir());
        check("SE has its own AppData/Local dir (not Skyrim SE's)",
              se->localAppDataName() == QStringLiteral("Enderal Special Edition"),
              se->localAppDataName());
        check("SE has its own My Games dir (not Skyrim SE's)",
              se->myGamesName() == QStringLiteral("Enderal Special Edition"),
              se->myGamesName());
        check("SKSE64 loader listed",
              se->scriptExtenderLoaders().contains(QStringLiteral("skse64_loader.exe")),
              se->scriptExtenderLoaders().join(", "));
        check("SE engine needs no archive ini (like Skyrim SE)",
              se->archiveConfig().style == GameAdapter::ArchiveConfig::Style::None);
        check("pinned so a profile can be created from the dropdown",
              se->pinned());
        check("stays out of the first-run chooser", !se->builtin());
    }
    const GameAdapter *le = GameAdapterRegistry::find("enderal");
    check("enderal adapter exists (id == Nexus domain)", le != nullptr);
    if (le) {
        check("original stays unclassified for deploy (LE engine)",
              le->loadOrderStyle() == LoadOrderStyle::Unknown);
        check("original hides the Deploy actions (no dataSubdir)",
              le->dataSubdir().isEmpty(), le->dataSubdir());
        check("pinned so a profile can be created from the dropdown",
              le->pinned());
    }
}
// Skyrim ships as three separately-modded things and used to be two adapters,
// one of them just called "Skyrim". These pin what makes each distinct: SE and
// AE share an engine and a Nexus section but never a profile, while Oldrim
// shares nothing with either. The subtle one is AE's nexusDomain(): its id is
// NOT a Nexus game, so anything building a URL from the profile id alone (the
// MO2 importer) writes 404s unless it goes through the adapter.
static void testSkyrimEditionsAreSeparate()
{
    std::cout << "\n[Skyrim: SE, AE and Oldrim are three separate games]\n";
    const GameAdapter *se = GameAdapterRegistry::find("skyrimspecialedition");
    const GameAdapter *ae = GameAdapterRegistry::find("skyrimanniversaryedition");
    const GameAdapter *le = GameAdapterRegistry::find("skyrim");
    check("all three adapters exist", se && ae && le);
    if (!se || !ae || !le) return;

    check("three distinct profile ids, so three mods dirs and modlists",
          se->id() != ae->id() && ae->id() != le->id() && se->id() != le->id());
    check("three distinct names, none of them a bare \"Skyrim\"",
          se->displayName() != ae->displayName()
              && ae->displayName() != le->displayName()
              && le->displayName() != QStringLiteral("Skyrim"),
          le->displayName());
    check("all three reachable without \"Show all games\"",
          se->pinned() && ae->pinned() && le->pinned());

    // AE is SE patched to 1.6.x: same engine, same exe, same everything that
    // faces outward. Inherited rather than restated, so this guards the
    // inheritance as much as the values.
    check("AE runs SE's exe from SE's Steam app",
          ae->steamAppId() == se->steamAppId()
              && ae->steamLayout().exe == se->steamLayout().exe,
          ae->steamAppId() + "/" + ae->steamLayout().exe);
    check("AE deploys like SE ('*'-prefixed Plugins.txt into Data/)",
          ae->loadOrderStyle() == LoadOrderStyle::AsteriskPluginsTxt
              && ae->dataSubdir() == QStringLiteral("Data"));
    check("AE shares SE's prefix dirs (one install, one set of configs)",
          ae->localAppDataName() == se->localAppDataName()
              && ae->myGamesName() == se->myGamesName(),
          ae->myGamesName());
    check("AE is the same LOOT game as SE",
          ae->lootSlug() == se->lootSlug(), ae->lootSlug());
    check("AE lists SKSE64, same as SE",
          ae->scriptExtenderLoaders() == se->scriptExtenderLoaders(),
          ae->scriptExtenderLoaders().join(", "));

    // The one thing AE must NOT take from its id.
    check("AE asks Nexus for skyrimspecialedition, not its own id",
          ae->nexusDomain() == QStringLiteral("skyrimspecialedition")
              && ae->nexusDomain() != ae->id(),
          ae->nexusDomain());
    check("SE's Nexus domain is still its id", se->nexusDomain() == se->id());

    // Oldrim: a different engine, and nothing shared with SE/AE.
    check("Oldrim is its own Steam app running TESV.exe",
          le->steamAppId() == QStringLiteral("72850")
              && le->steamLayout().exe == QStringLiteral("TESV.exe"),
          le->steamAppId() + "/" + le->steamLayout().exe);
    check("Oldrim is its own Nexus section and its own LOOT game",
          le->nexusDomain() == QStringLiteral("skyrim")
              && le->lootSlug() == QStringLiteral("Skyrim"));
    check("Oldrim lists 32-bit SKSE, not SE/AE's skse64",
          le->scriptExtenderLoaders() == QStringList{QStringLiteral("skse_loader.exe")},
          le->scriptExtenderLoaders().join(", "));
    check("Oldrim has its own config dirs, not SE's",
          le->myGamesName() == QStringLiteral("Skyrim")
              && le->myGamesName() != se->myGamesName());
    // loadorder.txt + plugins.txt is a third scheme with no writer here.
    // Claiming either existing style would deploy the mods and load them in
    // the wrong order, so Deploy stays hidden - as for Enderal's LE original.
    check("Oldrim stays unclassified for deploy (no writer for its scheme)",
          le->loadOrderStyle() == LoadOrderStyle::Unknown);
    check("Oldrim hides the Deploy actions (no dataSubdir)",
          le->dataSubdir().isEmpty(), le->dataSubdir());

    // prefsIniName drives the "Tune INI" toolbar action, which was gated on
    // an `id == "skyrimspecialedition"` compare - AE would have lost it.
    check("SE and AE both offer the INI tuner",
          se->prefsIniName() == QStringLiteral("SkyrimPrefs.ini")
              && ae->prefsIniName() == se->prefsIniName());
    check("Oldrim does not (tuner keys verified on SE only)",
          le->prefsIniName().isEmpty());
    check("a game with no tuner reports no prefs ini",
          GameAdapterRegistry::find("morrowind")->prefsIniName().isEmpty());
}

// Every id doubles as a Nexus domain unless the adapter says otherwise, and
// call sites that only have a profile id rely on that. Skyrim AE is the sole
// SE and AE are one install, one folder and one SkyrimSE.exe. A path check
// alone therefore reports BOTH installed for everybody, which is how a user
// with only AE ended up looking at two Skyrims in the game menu. The exe's own
// FileVersion is the only thing that separates them, and these are the rules
// the installed-games sweep applies to it.
static void testSkyrimEditionRuntimeSplit()
{
    std::cout << "\n[Skyrim SE vs AE: the exe version decides which is installed]\n";
    const GameAdapter *se = GameAdapterRegistry::find("skyrimspecialedition");
    const GameAdapter *ae = GameAdapterRegistry::find("skyrimanniversaryedition");
    check("both adapters exist", se && ae);
    if (!se || !ae) return;

    const auto ver = [](int a, int b, int c) {
        pe_info::Version v; v.major = a; v.minor = b; v.build = c; v.valid = true;
        return v;
    };

    check("both ask for the version read, since neither can be told apart without it",
          se->editionNeedsRuntime() && ae->editionNeedsRuntime());

    // 1.5.97 is the SE line.
    check("1.5.97 is SE and not AE",
          se->editionMatchesRuntime(ver(1, 5, 97))
              && !ae->editionMatchesRuntime(ver(1, 5, 97)));
    // 1.6 and up is the AE line. 1.7.104 is a real measured install, and a
    // rule written as "== 1.6" rather than ">= 1.6" answers it backwards.
    check("1.6.640 is AE and not SE",
          ae->editionMatchesRuntime(ver(1, 6, 640))
              && !se->editionMatchesRuntime(ver(1, 6, 640)));
    check("1.7.104 is AE and not SE",
          ae->editionMatchesRuntime(ver(1, 7, 104))
              && !se->editionMatchesRuntime(ver(1, 7, 104)));

    // The safety rule. An exe that will not open must not hide Skyrim.
    check("an unreadable version matches BOTH rather than hiding either",
          se->editionMatchesRuntime({}) && ae->editionMatchesRuntime({}));

    // Exactly one of them claims any given readable install, so the menu can
    // never show both as detected.
    for (const auto &v : {ver(1, 5, 97), ver(1, 5, 80), ver(1, 6, 317),
                          ver(1, 6, 1170), ver(1, 7, 104), ver(2, 0, 0)}) {
        const bool both = se->editionMatchesRuntime(v) && ae->editionMatchesRuntime(v);
        const bool none = !se->editionMatchesRuntime(v) && !ae->editionMatchesRuntime(v);
        check(("exactly one edition claims " + v.shortString()).toStdString().c_str(),
              !both && !none);
    }

    // No other adapter pays for the read.
    QStringList asking;
    for (const GameAdapter *a : GameAdapterRegistry::all())
        if (a->editionNeedsRuntime()) asking << a->id();
    asking.sort();
    check("only the Skyrim pair reads the executable",
          asking == QStringList({QStringLiteral("skyrimanniversaryedition"),
                                 QStringLiteral("skyrimspecialedition")}),
          asking.join(", "));
}

// The cache behind the game menu. The rule that matters is the default: a
// game with no entry must read as Unknown and still be shown. A default
// meaning "not installed" would empty the dropdown for every existing user
// the first time a new build ran - this project has shipped that bug once
// already, when a new field made old cache entries parse as "not installed".
static void testGameDetectDefaults()
{
    std::cout << "\n[game_detect: an unknown game is shown, not hidden]\n";
    using namespace game_detect;

    check("a default-constructed result is Unknown", Result{}.presence == Presence::Unknown);
    check("and Unknown counts as detected, so the menu shows it", Result{}.detected());
    check("but Unknown is not a claim that it is installed", !Result{}.installed());

    Result missing; missing.presence = Presence::Missing;
    check("only Missing drops a game out of the detected section", !missing.detected());

    // An install that is there but is the sibling edition's: present on disk,
    // and still not this game.
    Result wrongEdition;
    wrongEdition.presence       = Presence::Installed;
    wrongEdition.editionMatches = false;
    check("an install of the other edition is not this game",
          !wrongEdition.detected() && wrongEdition.installed());

    // A game played through a separate engine (nv-rs) on a machine without
    // it: the files found are the vanilla game's, which has its own entry.
    Result noEngine;
    noEngine.presence       = Presence::Installed;
    noEngine.runtimePresent = false;
    check("an install whose engine is missing is installed but not found",
          noEngine.installed() && !noEngine.detected());
    check("the engine is presumed present by default", Result{}.runtimePresent);

    // Unknown is the zero value, which is what an absent QSettings key and
    // any older cache entry both deserialise to.
    check("Unknown is the zero value", int(Presence::Unknown) == 0);
}

// nexusDomain() is the id unless Nexus spells the section otherwise - three
// exceptions today; another added without the override would silently
// build dead URLs, so assert the rule holds for everyone else.
static void testNexusDomainDefaultsToId()
{
    std::cout << "\n[nexusDomain: id by default, overridden only where Nexus spells it otherwise]\n";
    QStringList overridden, blank;
    for (const GameAdapter *a : GameAdapterRegistry::all()) {
        if (a->nexusDomain().isEmpty()) blank << a->id();
        else if (a->nexusDomain() != a->id()) overridden << a->id();
    }
    check("no adapter reports an empty Nexus domain", blank.isEmpty(),
          blank.join(", "));
    // Skyrim AE, Skywind and Skyblivion share SE's section. Fallout: New Vegas
    // is filed under `newvegas` while its id was spelled out in full and stays
    // so (settings, modlist file names and MO2 imports are keyed by it); the
    // nv-rs profile is the same game under another engine and inherits it.
    // The first Gothic is filed under `gothic`, and Forsaken Gods has no
    // section of its own - its mods are in Gothic 3's.
    check("only the known exceptions override their Nexus domain",
          overridden == QStringList{QStringLiteral("falloutnewvegas"),
                                    QStringLiteral("falloutnewvegasnvrs"),
                                    QStringLiteral("skyrimanniversaryedition"),
                                    QStringLiteral("skywind"),
                                    QStringLiteral("skyblivion"),
                                    QStringLiteral("gothic1"),
                                    QStringLiteral("gothic3fg")},
          overridden.join(", "));
    const GameAdapter *fnv = GameAdapterRegistry::find(QStringLiteral("falloutnewvegas"));
    check("Fallout: New Vegas answers to newvegas, the section every link names",
          fnv && fnv->nexusDomain() == QStringLiteral("newvegas"));
}

// Every Steam app id in the Gothic family, pinned against what Steam's own
// appdetails API answers for it. Three of the five named other games
// entirely until 2026-12-19: 39600 is Agatha Christie: And Then There Were
// None, 39640 is AquaNox 2: Revelation, and 1291550 is no app at all. The
// cost was not only a wrong store page - locateInSteam() and steamExe() read
// the app manifest FIRST and only then guess the folder name, and the Proton
// prefix is resolved from the id, so a wrong one quietly demotes detection to
// a folder-name guess and leaves the prefix lookup with nothing.
static void testGothicFamilyAppIdsAndDomains()
{
    std::cout << "\n[adapters: the Gothic family's Steam app ids and Nexus sections]\n";
    struct Row { const char *id; const char *appId; const char *domain; const char *steamName; };
    static const Row kRows[] = {
        {"gothic1",       "65540",   "gothic",        "Gothic 1 Classic"},
        {"gothic2",       "39510",   "gothic2",       "Gothic II: Gold Classic"},
        {"gothic3",       "39500",   "gothic3",       "Gothic 3 Classic"},
        {"gothic3fg",     "65600",   "gothic3",       "Gothic 3 Forsaken Gods Enhanced Edition"},
        {"gothic1remake", "1297900", "gothic1remake", "Gothic 1 Remake"},
    };
    for (const Row &r : kRows) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(r.id));
        check(QStringLiteral("%1 is registered").arg(QString::fromLatin1(r.id))
                  .toUtf8().constData(), a != nullptr);
        if (!a) continue;
        check(QStringLiteral("  %1 -> Steam app %2 (%3)")
                  .arg(QString::fromLatin1(r.id), QString::fromLatin1(r.appId),
                       QString::fromLatin1(r.steamName)).toUtf8().constData(),
              a->steamAppId() == QString::fromLatin1(r.appId), a->steamAppId());
        check(QStringLiteral("  %1 -> Nexus section %2")
                  .arg(QString::fromLatin1(r.id), QString::fromLatin1(r.domain)).toUtf8().constData(),
              a->nexusDomain() == QString::fromLatin1(r.domain), a->nexusDomain());
    }
}

// Gothic 3 and its add-on run the Genome engine: no plugin list, no script
// extender, and an exe at the TOP of the install beside Data/, Ini/ and some
// thirty DLLs. A mod overlays that whole folder, so dataSubdir is "." - which
// is also what turns the Deploy actions on - and the load-order machinery must
// stay out of it.
static void testGothic3DeploysAsAnOverlay()
{
    std::cout << "\n[adapters: Gothic 3 deploys by overlaying the install folder]\n";
    for (const char *id : {"gothic3", "gothic3fg"}) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(id));
        check(QStringLiteral("%1 is registered").arg(QString::fromLatin1(id))
                  .toUtf8().constData(), a != nullptr);
        if (!a) continue;
        check(QStringLiteral("  %1 deploys into the exe's own folder")
                  .arg(QString::fromLatin1(id)).toUtf8().constData(),
              a->dataSubdir() == QStringLiteral("."), a->dataSubdir());
        check(QStringLiteral("  %1 overlays rather than hunting for a data root")
                  .arg(QString::fromLatin1(id)).toUtf8().constData(),
              a->overlayDeploy());
        check(QStringLiteral("  %1 roots its routes at that same folder")
                  .arg(QString::fromLatin1(id)).toUtf8().constData(),
              a->gameRootFromData() == QStringLiteral("."), a->gameRootFromData());
        // The engine has no Plugins.txt and no openmw.cfg: what loads is the
        // numbered Data/<Name>.pNN volumes the mods themselves ship.
        check(QStringLiteral("  %1 is not treated as a managed load order")
                  .arg(QString::fromLatin1(id)).toUtf8().constData(),
              a->loadOrderStyle() == LoadOrderStyle::Unknown);
        check(QStringLiteral("  %1 has no script extender").arg(QString::fromLatin1(id)).toUtf8().constData(),
              a->scriptExtenderLoaders().isEmpty());
    }
}

// Dark Souls II: an engine with no plugins at all. It deploys by overlaying
// the folder that holds the .exe, which is dataSubdir "." - so the interesting
// property is that declaring it turns the Deploy actions on WITHOUT dragging in
// any of the Plugins.txt / archive-ini machinery.
// Sekiro, read off a real install on this machine rather than guessed. The
// two values worth pinning are the ones a guess gets wrong and nothing else
// catches: the Steam folder is "Sekiro" and not the display name, and the
// program is lower-case "sekiro.exe" at the root, where every sibling in this
// family keeps its exe under Game/ or in CamelCase. A wrong app id or folder
// points the Proton prefix, Start and the deploy at another game entirely.
static void testSekiroClassification()
{
    std::cout << "\n[Sekiro: game-folder overlay, layout read off a real install]\n";
    const GameAdapter *a = GameAdapterRegistry::find(QStringLiteral("sekiro"));
    check("adapter exists", a != nullptr);
    if (!a) return;
    check("app 814380", a->steamAppId() == QStringLiteral("814380"), a->steamAppId());
    check("Steam folder is \"Sekiro\"",
          a->steamLayout().folder == QStringLiteral("Sekiro"),
          a->steamLayout().folder);
    check("the program is lower-case sekiro.exe at the root",
          a->steamLayout().exe == QStringLiteral("sekiro.exe"), a->steamLayout().exe);
    check("no separate launcher", a->steamLayout().launcher.isEmpty());
    // The rest is the Souls bargain, inherited rather than restated.
    check("deploys into the exe's own folder (dataSubdir \".\")",
          a->dataSubdir() == QStringLiteral("."), a->dataSubdir());
    check("no plugin list to write", a->loadOrderStyle() == LoadOrderStyle::Unknown);
    check("no archive ini to configure",
          a->archiveConfig().style == GameAdapter::ArchiveConfig::Style::None);
    check("LOOT does not know this game", a->lootSlug().isEmpty(), a->lootSlug());
    check("no script extender", a->scriptExtenderLoaders().isEmpty());
    check("stays out of the first-run chooser", !a->builtin());
}

// The three Unreal games whose mods are .pak files. What this pins is the
// project folder in the Paks path, because it is a codename and not the
// game's name: Wuchang ships as Project_Plague and Hogwarts Legacy as
// Phoenix. Get it wrong and the deploy writes into a folder the engine never
// opens, and says it worked.
// Elden Ring and the RE Engine games: one family each, both overlaying the
// folder that holds the program. The values pinned here are the ones a guess
// gets wrong - Capcom's folder names in particular, where Resident Evil 4
// installs to a name carrying TWO spaces and Resident Evil 3 to plain "RE3".
static void testOverlayGameFolders()
{
    std::cout << "\n[Elden Ring and RE Engine: overlay the exe's own folder]\n";
    struct Want { const char *id, *folder, *exe, *appid; };
    static const Want kWant[] = {
        {"eldenring",     "ELDEN RING",                      "Game/eldenring.exe", "1245620"},
        {"residentevil2", "RESIDENT EVIL 2  BIOHAZARD RE2",  "re2.exe",            "883710"},
        {"residentevil3", "RE3",                             "re3.exe",            "952060"},
        {"residentevil4", "RESIDENT EVIL 4  BIOHAZARD RE4",  "re4.exe",            "2050650"},
        {"devilmaycry5",  "Devil May Cry 5",                 "DevilMayCry5.exe",   "601150"},
        // Not at the top of its own folder: everything is under runtime/media.
        {"yakuzakiwami",  "Yakuza Kiwami R",
         "runtime/media/yakuzakiwami_r.exe", "3717330"},
    };
    for (const Want &w : kWant) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(w.id));
        check("adapter exists", a != nullptr, QLatin1String(w.id));
        if (!a) continue;
        check("Steam app id", a->steamAppId() == QLatin1String(w.appid),
              a->steamAppId(), QLatin1String(w.appid));
        check("Steam folder, exactly as Steam spells it",
              a->steamLayout().folder == QLatin1String(w.folder),
              a->steamLayout().folder, QLatin1String(w.folder));
        check("launch exe", a->steamLayout().exe == QLatin1String(w.exe),
              a->steamLayout().exe, QLatin1String(w.exe));
        check("deploys into the exe's own folder, and overlays it",
              a->dataSubdir() == QStringLiteral(".") && a->overlayDeploy(),
              a->dataSubdir());
        check("no plugin list", a->loadOrderStyle() == LoadOrderStyle::Unknown);
        check("no archive ini",
              a->archiveConfig().style == GameAdapter::ArchiveConfig::Style::None);
    }
    // The GOG-only installs on this machine. Silent Hill 2's codename and
    // Horizon's Packed_DX12 were both seen on disk, and Horizon is the one
    // game here whose mods do NOT go beside the exe.
    const GameAdapter *sh2 = GameAdapterRegistry::find(QStringLiteral("silenthill2"));
    check("Silent Hill 2 ships as SHProto",
          sh2 && sh2->pakModsSubdir() == QStringLiteral("SHProto/Content/Paks/~mods"),
          sh2 ? sh2->pakModsSubdir() : QString());
    check("and is found in GOG's own folder name",
          sh2 && !sh2->gogLayouts().isEmpty()
              && sh2->gogLayouts().first().folder == QStringLiteral("Silent Hill 2"));
    const GameAdapter *hzd = GameAdapterRegistry::find(QStringLiteral("horizonzerodawn"));
    check("Horizon deploys into Packed_DX12, not beside the exe",
          hzd && hzd->dataSubdir() == QStringLiteral("Packed_DX12"),
          hzd ? hzd->dataSubdir() : QString());
    const GameAdapter *gr2 = GameAdapterRegistry::find(QStringLiteral("ghostrunner2"));
    check("Ghostrunner 2 ships as Ghostrunner2",
          gr2 && gr2->pakModsSubdir()
                     == QStringLiteral("Ghostrunner2/Content/Paks/~mods"),
          gr2 ? gr2->pakModsSubdir() : QString());
    // No GOG-only game claims a Steam app id. A wrong one points the prefix,
    // Start and the deploy at another game, so they say nothing rather than
    // guess.
    //
    // silenthill2 came off this list when the two branches merged: it is on
    // GOG here, which is why it was in it, but Steam's own record gives app
    // 2124490 and installdir "SILENT HILL 2", so that id is read rather than
    // invented and the game is found on either store now.
    for (const char *id : {"ghostrunner2", "starcrawlerschimera"}) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(id));
        check("no invented Steam app id", a && a->steamAppId().isEmpty(),
              QLatin1String(id));
        check("but a GOG layout read off the install",
              a && !a->gogLayouts().isEmpty(), QLatin1String(id));
    }
    // StarCrawlers' GOG build here is native Linux: there is no .exe to name.
    const GameAdapter *sc = GameAdapterRegistry::find(QStringLiteral("starcrawlers"));
    check("StarCrawlers' GOG build is the Linux binary",
          sc && !sc->gogLayouts().isEmpty()
              && sc->gogLayouts().first().exe.endsWith(QStringLiteral(".x86_64")),
          sc && !sc->gogLayouts().isEmpty() ? sc->gogLayouts().first().exe : QString());

    // Capcom's two spaces are a real thing and easy to "tidy" away by hand.
    const GameAdapter *re4 = GameAdapterRegistry::find(QStringLiteral("residentevil4"));
    check("RE4's folder really does carry a double space",
          re4 && re4->steamLayout().folder.contains(QStringLiteral("4  BIOHAZARD")));
    // Elden Ring deliberately does NOT launch the anti-cheat wrapper.
    const GameAdapter *er = GameAdapterRegistry::find(QStringLiteral("eldenring"));
    check("Elden Ring starts the game, not start_protected_game.exe",
          er && !er->steamLayout().exe.contains(QStringLiteral("protected")));
}

static void testUnrealPakModGames()
{
    std::cout << "\n[Unreal .pak games: the Paks path is a codename, not the title]\n";
    struct Want { const char *id, *folder, *exe, *paks, *appid; };
    static const Want kWant[] = {
        {"wuchangfallenfeathers", "Wuchang Fallen Feathers", "Project_Plague.exe",
         "Project_Plague/Content/Paks/~mods", "2277560"},
        {"enotria", "Enotria", "Enotria.exe",
         "Enotria/Content/Paks/~mods", "2102450"},
        {"hogwartslegacy", "Hogwarts Legacy", "HogwartsLegacy.exe",
         "Phoenix/Content/Paks/~mods", "990080"},
        // Installed here, so SHf/Content/Paks was seen on disk, not inferred.
        {"silenthillf", "SILENT HILL f", "SHf.exe",
         "SHf/Content/Paks/~mods", "2947440"},
    };
    for (const Want &w : kWant) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(w.id));
        check("adapter exists", a != nullptr, QLatin1String(w.id));
        if (!a) continue;
        check("Steam app id", a->steamAppId() == QLatin1String(w.appid),
              a->steamAppId(), QLatin1String(w.appid));
        check("Steam folder", a->steamLayout().folder == QLatin1String(w.folder),
              a->steamLayout().folder, QLatin1String(w.folder));
        check("launch exe", a->steamLayout().exe == QLatin1String(w.exe),
              a->steamLayout().exe, QLatin1String(w.exe));
        check("the ~mods path uses the project codename",
              a->pakModsSubdir() == QLatin1String(w.paks),
              a->pakModsSubdir(), QLatin1String(w.paks));
        check("overlays the install root", a->overlayDeploy()
              && a->dataSubdir() == QStringLiteral("."), a->dataSubdir());
        check("unpinned, since no real install has been through it",
              !a->pinned());
        check("no plugin list", a->loadOrderStyle() == LoadOrderStyle::Unknown);
        check("stays out of the first-run chooser", !a->builtin());
    }
}

static void testDarkSouls2Classification()
{
    std::cout << "\n[Dark Souls II: game-folder overlay, no plugin machinery]\n";
    for (const char *id : {"darksouls2sotfs", "darksouls2"}) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(id));
        check("adapter exists", a != nullptr, QString::fromLatin1(id));
        if (!a) continue;
        check("deploys into the exe's own folder (dataSubdir \".\")",
              a->dataSubdir() == QStringLiteral("."), a->dataSubdir());
        check("no plugin list to write", a->loadOrderStyle() == LoadOrderStyle::Unknown);
        check("no archive ini to configure",
              a->archiveConfig().style == GameAdapter::ArchiveConfig::Style::None);
        check("LOOT does not know this game", a->lootSlug().isEmpty(), a->lootSlug());
        check("no script extender", a->scriptExtenderLoaders().isEmpty());
        check("no separate launcher exe", !a->hasLauncher());
        check("stays out of the first-run chooser", !a->builtin());
        check("exe lives in the Game/ subfolder",
              a->steamLayout().exe == QStringLiteral("Game/DarkSoulsII.exe"),
              a->steamLayout().exe);
    }
    const GameAdapter *sotfs = GameAdapterRegistry::find("darksouls2sotfs");
    const GameAdapter *og    = GameAdapterRegistry::find("darksouls2");
    if (sotfs && og) {
        check("Scholar is pinned (the edition mods target)", sotfs->pinned());
        check("the original is not pinned (same support, one menu entry)",
              !og->pinned());
        check("separate Steam apps, so separate prefixes and profiles",
              sotfs->steamAppId() == QStringLiteral("335300")
                  && og->steamAppId() == QStringLiteral("236430"),
              sotfs->steamAppId() + "/" + og->steamAppId());
    }
}

// Cyberpunk 2077: the install folder overlaid whole, exe two levels down in
// bin/x64/. The deploy root, the exe check and the Proton prefix all have to
// agree on the same folder.
static void testCyberpunkClassification()
{
    std::cout << "\n[Cyberpunk 2077: install folder overlaid, exe under bin/x64]\n";
    const GameAdapter *a = GameAdapterRegistry::find("cyberpunk2077");
    check("adapter exists", a != nullptr);
    if (!a) return;
    check("deploys into the folder two above the exe (dataSubdir \"../..\")",
          a->dataSubdir() == QStringLiteral("../.."), a->dataSubdir());
    check("overlays as-is", a->overlayDeploy());
    check("the game root is the deploy folder itself",
          a->gameRootFromData() == QStringLiteral("."), a->gameRootFromData());
    check("the exe stays where the game keeps it, under bin/x64",
          a->steamLayout().exe == QStringLiteral("bin/x64/Cyberpunk2077.exe"),
          a->steamLayout().exe);
    check("GOG keeps the same layout",
          !a->gogLayouts().isEmpty() &&
              a->gogLayouts().first().exe == a->steamLayout().exe);
    check("no plugin list to write", a->loadOrderStyle() == LoadOrderStyle::Unknown);
    check("no script extender", a->scriptExtenderLoaders().isEmpty());
    // Read off the GOG install here (2026-12-30), where the install probe
    // found two of them missing. The list is what stops the .archive route
    // claiming a file, so an .archive a mod ships inside one of the game's
    // own folders was being swept into archive/pc/mod instead of left alone.
    for (const char *f : {"archive", "bin", "engine", "mods", "r6", "tools", "GOG"})
        check(qPrintable(QStringLiteral("the install's %1 is declared").arg(f)),
              a->gameFolders().contains(QLatin1String(f)),
              a->gameFolders().join(','));
    // And one that a fresh install does NOT have: RED4ext's own installer
    // makes it, and declaring it is what lets a mod shipping the whole
    // red4ext/plugins path keep it, exactly as Sekiro's mods/ does.
    check("and red4ext, which a tool rather than the game creates",
          a->gameFolders().contains(QStringLiteral("red4ext")));
    // The game and its launcher are different exes, which is what lets Start
    // skip REDprelauncher and the Launcher button show it.
    check("the prelauncher is named, and is not the game",
          a->steamLayout().launcher == QStringLiteral("REDprelauncher.exe")
              && a->steamLayout().launcher != a->steamLayout().exe,
          a->steamLayout().launcher);
    check("and the GOG copy names it too",
          !a->gogLayouts().isEmpty()
              && a->gogLayouts().first().launcher == QStringLiteral("REDprelauncher.exe"));
    // Pinned in 0.76, once it had been run against a real GOG install: an
    // unpinned game is absent from the game menu unless "Show all games" is
    // on, and the download guard will only offer to add a pinned one.
    check("pinned, so the game menu lists it", a->pinned());
    bool inPinned = false;
    for (const GameAdapter *p : GameAdapterRegistry::pinned())
        if (p == a) inPinned = true;
    check("and the pinned list really carries it", inPinned);
    check("stays out of the first-run chooser", !a->builtin());
}

// Mafia III: the install folder overlaid whole, like Cyberpunk, but with the
// exe at its root - so the deploy folder, the game root and the exe's folder
// are all one folder.
// The Far Cry family (Ubisoft Dunia): the install folder overlaid whole, the
// exe one level down in bin/. The engine reads packed .fat/.dat archive pairs
// from ONE folder, and which folder is the thing the family does not agree
// on - 4 and Primal use data_win32, New Dawn keeps its a level deeper under
// data_final/pc and has no data_win32 at all. A mod ships either that folder
// or a bare patch.fat + patch.dat pair, which overlaid where it sits would
// land at the install root, where nothing reads it, and the deploy would
// report success. Only one patch pair can exist and the engine has no
// loose-file override, so two mods that both ship one replace each other and
// the load order settles it.
//
// Every row here was read off a real install: the names resist guessing, as
// Primal's FCPrimal.exe and Far Cry 4's FarCry4.exe-beside-an-FC64.dll show.
static void testFarCrySeriesClassification()
{
    std::cout
        << "\n[Far Cry 4, Primal, New Dawn: install overlaid, archives in one folder]\n";
    struct Want {
        const char *id, *app, *folder, *exe, *archives, *topFolder;
    };
    const Want wants[] = {
        {"farcry4", "298110", "Far Cry 4", "bin/FarCry4.exe", "data_win32", "data_win32"},
        {"farcryprimal", "371660", "Far Cry Primal", "bin/FCPrimal.exe", "data_win32",
         "data_win32"},
        {"farcrynewdawn", "939960", "Far Cry New Dawn", "bin/FarCryNewDawn.exe",
         "data_final/pc", "data_final"},
    };
    for (const Want &w : wants) {
        const QString      id = QString::fromLatin1(w.id);
        const GameAdapter *a  = GameAdapterRegistry::find(id);
        check(qPrintable(id + ": adapter exists"), a != nullptr);
        if (!a) continue;
        check(qPrintable(id + ": Steam app"), a->steamAppId() == QLatin1String(w.app),
              a->steamAppId());
        check(qPrintable(id + ": Steam folder and exe"),
              a->steamLayout().folder == QLatin1String(w.folder) &&
                  a->steamLayout().exe == QLatin1String(w.exe),
              a->steamLayout().folder + "/" + a->steamLayout().exe);
        check(qPrintable(id + ": not sold on GOG"), a->gogLayouts().isEmpty());
        check(qPrintable(id + ": no launcher"), !a->hasLauncher());

        // The deploy folder, the game root and the install folder are one. The
        // default gameRootFromData ".." would name steamapps/common, where the
        // exe check finds no game. This is what catches a wrong exe depth.
        const QString install = QStringLiteral("/lib/steamapps/common/") + w.folder;
        const QString exeDir  = QFileInfo(install + "/" + a->steamLayout().exe).path();
        const QString dataDir = QDir::cleanPath(exeDir + "/" + a->dataSubdir());
        check(qPrintable(id + ": deploys into the install folder"), dataDir == install,
              a->dataSubdir() + " -> " + dataDir);
        check(qPrintable(id + ": which is the game root too"),
              QDir::cleanPath(dataDir + "/" + a->gameRootFromData()) == install);
        check(qPrintable(id + ": overlays as-is"), a->overlayDeploy());

        // The one rule of its own, and the one the family disagrees about.
        check(qPrintable(id + ": archives go to its own folder"),
              a->looseArchiveSubdir() == QLatin1String(w.archives),
              a->looseArchiveSubdir());
        check(qPrintable(id + ": and it is .fat/.dat that are collected"),
              a->looseArchiveExts() == QStringList({".fat", ".dat"}) &&
                  a->archivePairExts() == QStringList({".fat", ".dat"}),
              a->looseArchiveExts().join(','));
        check(qPrintable(id + ": names its own top-level folders"),
              a->gameFolders().contains(QLatin1String(w.topFolder)) &&
                  a->gameFolders().contains(QStringLiteral("bin")) &&
                  a->gameFolders().contains(QStringLiteral("support")),
              a->gameFolders().join(','));

        // An overlay game with none of the Bethesda machinery, as Mafia III is.
        check(qPrintable(id + ": no plugin list, archive ini, LOOT or extender"),
              a->loadOrderStyle() == LoadOrderStyle::Unknown &&
                  a->archiveConfig().style == GameAdapter::ArchiveConfig::Style::None &&
                  a->lootSlug().isEmpty() && a->scriptExtenderLoaders().isEmpty() &&
                  a->pakModsSubdir().isEmpty() && a->looseScriptSubdir().isEmpty() &&
                  a->vanillaNameRoute().suffix.isEmpty() &&
                  a->scriptHookLauncher().isEmpty());

        // Its packages need a separate tool, and the message names the game.
        const GameAdapter::ExternalInstaller inst = a->externalInstaller();
        check(qPrintable(id + ": names the packages a separate installer takes"),
              inst.exts == QStringList({".a2", ".a3", ".a4", ".a5", ".bin"}),
              inst.exts.join(','));
        check(qPrintable(id + ": names the tool, its page and this repo's guide"),
              inst.name == QStringLiteral("Far Cry Mod Installer") &&
                  inst.url.startsWith(QStringLiteral("https://")) &&
                  inst.doc == QStringLiteral("docs/far-cry.md"),
              inst.name + " " + inst.doc);

        check(qPrintable(id + ": its Nexus section is its id, and resolves back"),
              a->nexusDomains() == QStringList({id}) &&
                  GameAdapterRegistry::findByNexusDomain(id) == a,
              a->nexusDomains().join(','));
        check(qPrintable(id + ": Nexus sends its files over nxm"),
              !a->manualDownloadsOnly());
        check(qPrintable(id + ": not pinned, not in the first-run chooser"),
              !a->pinned() && !a->builtin());
    }

    // Every id is lowercase and URL-safe, because an id is two things at once
    // and both forbid anything else: it is the Nexus section by default
    // (nexusDomain returns it), so an nxm:// link for the game has to match
    // it character for character, and it is the profile key on disk, so it
    // cannot be corrected after a release without orphaning somebody's mod
    // list. Mass Effect Andromeda arrived as "massEffectandromeda", which
    // would have matched no nxm:// link this app was ever handed.
    QStringList badIds;
    for (const GameAdapter *g : GameAdapterRegistry::all()) {
        const QString id = g->id();
        static const QRegularExpression ok(QStringLiteral("^[a-z0-9]+$"));
        if (!ok.match(id).hasMatch()) badIds << id;
    }
    check("every game id is lowercase letters and digits only", badIds.isEmpty(),
          badIds.join(", "));

    // The game root has to undo exactly the folders the exe path walks down.
    //
    // dataSubdir "." means the deploy writes into the folder the program sits
    // in; gameRootFromData then says how to get from there back to the game
    // root, which is what steamLayout().exe is relative to. So for an exe at
    // the install root it is ".", for one in Game/ it is "..", for one two
    // folders down "../..". Get it wrong and bethesdaGameRoot names a folder
    // the game is not in - on a GOG library, the folder holding every OTHER
    // game - and the exe check then reports the game as missing.
    //
    // Four adapters had it wrong when the more-games branch merged: the
    // BepInEx Unity four and the RE Engine four pointed one above their own
    // install, Mass Effect Andromeda likewise, and Yakuza Kiwami walked back
    // one of the two folders its program is under. The install probe found
    // the first on a real StarCrawlers Chimera install; this is the rule.
    QStringList wrongRoot;
    for (const GameAdapter *g : GameAdapterRegistry::all()) {
        if (g->dataSubdir() != QStringLiteral(".")) continue;   // not this shape
        // A marker means the data dir is found by looking for that folder
        // rather than by walking up from the exe, so the exe's depth says
        // nothing about where the root is (Atomfall's program is one folder
        // down and its install is found by the bin/ it must hold).
        if (!g->dataMarkerFolder().isEmpty()) continue;
        const QString exe = g->steamLayout().exe.isEmpty()
                                ? (g->gogLayouts().isEmpty()
                                       ? QString() : g->gogLayouts().first().exe)
                                : g->steamLayout().exe;
        if (exe.isEmpty()) continue;
        const int down = exe.count(QLatin1Char('/'));
        const QStringList up = g->gameRootFromData()
                                   .split(QLatin1Char('/'), Qt::SkipEmptyParts);
        const int back = (g->gameRootFromData() == QStringLiteral("."))
                             ? 0 : int(up.count(QStringLiteral("..")));
        if (back != down)
            wrongRoot << QStringLiteral("%1 (exe %2 folders down, root goes %3 up)")
                             .arg(g->id()).arg(down).arg(back);
    }
    check("every deploy-in-place game walks back exactly as far as its exe is down",
          wrongRoot.isEmpty(), wrongRoot.join("; "));

    // Which games say a separate tool installs their mods. An exact set
    // rather than "no other game", so a fourth Far Cry is expected here and a
    // game that grows one by accident still trips it. The two KOTORs are the
    // other family: TSLPatcher merges rows into the game's own 2DAs and
    // strings into dialog.tlk, which no amount of copying files does. Dragon
    // Age is the third: a .dazip is a package for BioWare's own installer,
    // which also registers the mod in AddIns.xml, so dropped into override it
    // does nothing at all.
    QStringList modded;
    for (const GameAdapter *g : GameAdapterRegistry::all())
        if (!g->externalInstaller().isEmpty()) modded << g->id();
    modded.sort();
    check("the Dunia Far Crys, the two KOTORs and Dragon Age are modded by a "
          "separate installer",
          modded ==
              QStringList({QStringLiteral("dragonage"), QStringLiteral("farcry4"),
                           QStringLiteral("farcry5"), QStringLiteral("farcry6"),
                           QStringLiteral("farcrynewdawn"),
                           QStringLiteral("farcryprimal"), QStringLiteral("kotor"),
                           QStringLiteral("kotor2")}),
          modded.join(", "));

    // One Lutris config cannot be mistaken for another game's in the family.
    const QStringList configs{"far-cry-3", "far-cry-4",      "far-cry-5",
                              "far-cry-6", "far-cry-primal", "far-cry-new-dawn"};
    for (const Want &w : wants) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(w.id));
        if (!a) continue;
        QStringList matched;
        for (const QString &cfg : configs) {
            bool all = true;
            for (const QString &tok : a->lutrisTokens())
                if (!cfg.contains(tok, Qt::CaseInsensitive)) all = false;
            if (all && !a->lutrisTokens().isEmpty()) matched << cfg;
        }
        check(qPrintable(QString::fromLatin1(w.id) +
                         ": its Lutris tokens match only its own"),
              matched.size() == 1, matched.join(','));
    }
}

static void testMafia3Classification()
{
    std::cout << "\n[Mafia III: install folder overlaid, exe at its root]\n";
    const GameAdapter *a = GameAdapterRegistry::find("mafia3");
    check("adapter exists", a != nullptr);
    if (!a) return;
    check("Steam app 360430, the Definitive Edition everyone has",
          a->steamAppId() == QStringLiteral("360430"), a->steamAppId());
    check("Steam keeps it in \"Mafia III\" with the exe at the root",
          a->steamLayout().folder == QStringLiteral("Mafia III") &&
              a->steamLayout().exe == QStringLiteral("Mafia3DefinitiveEdition.exe"),
          a->steamLayout().folder + "/" + a->steamLayout().exe);
    check("GOG names its folder after the edition, same exe",
          !a->gogLayouts().isEmpty() &&
              a->gogLayouts().first().folder ==
                  QStringLiteral("Mafia III Definitive Edition") &&
              a->gogLayouts().first().exe == a->steamLayout().exe);
    check("no launcher, so no Launcher button", !a->hasLauncher());
    check("deploys into the exe's own folder (dataSubdir \".\")",
          a->dataSubdir() == QStringLiteral("."), a->dataSubdir());
    check("overlays as-is", a->overlayDeploy());
    // The default ".." would put the game root in steamapps/common, where the
    // exe check finds no game and the moved-game logic goes looking for one.
    check("the game root is the deploy folder itself",
          a->gameRootFromData() == QStringLiteral("."), a->gameRootFromData());
    const QString install = QStringLiteral("/lib/steamapps/common/Mafia III");
    check("so the game root resolves to the install folder",
          QDir::cleanPath(QDir::cleanPath(install + "/" + a->dataSubdir()) + "/" +
                          a->gameRootFromData()) == install);
    check("every file is a manual download (no Mod Manager Download button)",
          a->manualDownloadsOnly());
    check("no plugin list to write", a->loadOrderStyle() == LoadOrderStyle::Unknown);
    check("no script extender to launch instead of the game",
          a->scriptExtenderLoaders().isEmpty());
    check("its own Nexus section is its id", a->nexusDomain() == QStringLiteral("mafia3"),
          a->nexusDomain());
    check("and that domain resolves back to it",
          GameAdapterRegistry::findByNexusDomain("mafia3") == a);
    // Built against a fake install, as Cyberpunk was before 0.76.
    check("not pinned until a real install has been through it", !a->pinned());
    check("stays out of the first-run chooser", !a->builtin());
}

// Greavesy's ScriptHook hooks a game that is already running: its launcher is
// run by hand once a save has loaded. The toolbar offers that only while the
// launcher is in the game folder, spelled however the mod's archive spells it.
static void testMafia3ScriptHook()
{
    std::cout << "\n[Mafia III: ScriptHook's launcher, found in the game folder]\n";
    const GameAdapter *a = GameAdapterRegistry::find("mafia3");
    check("adapter exists", a != nullptr);
    if (!a) return;
    check("names the launcher its author says to run",
          a->scriptHookLauncher() == QStringLiteral("M3ScripthookLauncher.exe"),
          a->scriptHookLauncher());
    QStringList others;
    for (const GameAdapter *g : GameAdapterRegistry::all())
        if (g != a && !g->scriptHookLauncher().isEmpty()) others << g->id();
    check("and no other game names one", others.isEmpty(), others.join(','));

    QTemporaryDir t;
    const QString root = t.filePath("Mafia III");
    deploy_section::touch(root + "/Mafia3DefinitiveEdition.exe", "MZ");
    check("not offered before it is deployed",
          game_runtime::fileInRoot(root, a->scriptHookLauncher()).isEmpty());
    // Not beside the exe, and a folder rather than the file.
    deploy_section::touch(root + "/scripts/M3ScripthookLauncher.exe", "MZ");
    QDir().mkpath(root + "/m3scripthooklauncher.exe");
    check("nor from a subfolder, nor as a folder of that name",
          game_runtime::fileInRoot(root, a->scriptHookLauncher()).isEmpty());
    // As the mod's archive spells it.
    deploy_section::touch(root + "/M3ScriptHookLauncher.exe", "MZ");
    check("found beside the exe whatever its case, as the disk spells it",
          game_runtime::fileInRoot(root, a->scriptHookLauncher()) ==
              QDir(root).filePath("M3ScriptHookLauncher.exe"),
          game_runtime::fileInRoot(root, a->scriptHookLauncher()));
    check("no folder or no name, nothing",
          game_runtime::fileInRoot({}, a->scriptHookLauncher()).isEmpty() &&
              game_runtime::fileInRoot(root, {}).isEmpty());
}

// The rest of the series. Each is its own install with its own Nexus section,
// all manual downloads, all unpinned until a real install has been through.
static void testMafiaSeriesClassification()
{
    std::cout << "\n[Mafia DE, Mafia II, Mafia II DE, The Old Country]\n";
    struct Want {
        const char *id, *app, *folder, *exe, *data;
    };
    const Want wants[] = {
        {"mafiadefinitiveedition", "1030840", "Mafia Definitive Edition",
         "mafiadefinitiveedition.exe", "."},
        {"mafia2", "50130", "Mafia II", "pc/mafia2.exe", ".."},
        {"mafia2definitiveedition", "1030830", "Mafia II Definitive Edition",
         "pc/Mafia II Definitive Edition.exe", ".."},
        {"mafiatheoldcountry", "1941540", "Mafia The Old Country",
         "MafiaTheOldCountry/Binaries/Win64/MafiaTheOldCountry.exe", "../../.."},
    };
    for (const Want &w : wants) {
        const QString      id = QString::fromLatin1(w.id);
        const GameAdapter *a  = GameAdapterRegistry::find(id);
        check(qPrintable(id + ": adapter exists"), a != nullptr);
        if (!a) continue;
        check(qPrintable(id + ": Steam app"), a->steamAppId() == QLatin1String(w.app),
              a->steamAppId());
        check(qPrintable(id + ": Steam folder and exe"),
              a->steamLayout().folder == QLatin1String(w.folder) &&
                  a->steamLayout().exe == QLatin1String(w.exe),
              a->steamLayout().folder + "/" + a->steamLayout().exe);
        check(qPrintable(id + ": no launcher"), !a->hasLauncher());
        // The deploy folder, the game root and the install folder are one.
        const QString install = QStringLiteral("/lib/steamapps/common/") + w.folder;
        const QString exeDir  = QFileInfo(install + "/" + a->steamLayout().exe).path();
        const QString dataDir = QDir::cleanPath(exeDir + "/" + a->dataSubdir());
        check(qPrintable(id + ": deploys into the install folder"), dataDir == install,
              a->dataSubdir() + " -> " + dataDir);
        check(qPrintable(id + ": which is the game root too"),
              QDir::cleanPath(dataDir + "/" + a->gameRootFromData()) == install);
        check(qPrintable(id + ": overlaid as-is"), a->overlayDeploy());
        check(qPrintable(id + ": every file is a manual download"),
              a->manualDownloadsOnly());
        check(qPrintable(id + ": its Nexus section is its id, and resolves back"),
              a->nexusDomains() == QStringList({id}) &&
                  GameAdapterRegistry::findByNexusDomain(id) == a);
        check(qPrintable(id + ": no ScriptHook launcher"),
              a->scriptHookLauncher().isEmpty());
        check(qPrintable(id + ": not pinned, not in the first-run chooser"),
              !a->pinned() && !a->builtin());
    }

    const GameAdapter *de = GameAdapterRegistry::find("mafiadefinitiveedition");
    check("Mafia DE: .sds homes under sds_retail, as in Mafia III",
          de && de->vanillaNameRoute().suffix == QStringLiteral(".sds") &&
              de->vanillaNameRoute().underDir == QStringLiteral("sds_retail"));
    check("Mafia DE: sold on GOG under the same folder name",
          de && de->gogLayouts().size() == 1 &&
              de->gogLayouts().first().folder == de->steamLayout().folder &&
              de->gogLayouts().first().exe == de->steamLayout().exe);
    for (const char *id : {"mafia2", "mafia2definitiveedition"}) {
        const GameAdapter *a = GameAdapterRegistry::find(id);
        check(qPrintable(QString::fromLatin1(id) + ": .sds homes under pc/"),
              a && a->vanillaNameRoute().suffix == QStringLiteral(".sds") &&
                  a->vanillaNameRoute().underDir == QStringLiteral("pc"));
    }
    const GameAdapter *old = GameAdapterRegistry::find("mafiatheoldcountry");
    check("The Old Country: paks go to Content/Paks/~mods",
          old && old->pakModsSubdir() ==
                     QStringLiteral("MafiaTheOldCountry/Content/Paks/~mods"));
    check("The Old Country: no .sds routing",
          old && old->vanillaNameRoute().suffix.isEmpty());

    // Lutris configs are named after the game's slug. The matcher drops
    // "definitive" and "edition", so tokens that tell the originals from the
    // remakes are impossible; a game either has tokens only it can match, or
    // none. Every Mafia's tokens are tried against every Mafia's slug.
    const QStringList slugs = {"mafia-iii-definitive-edition-1.yml",
                               "mafia-definitive-edition-1.yml", "mafia-ii-1.yml",
                               "mafia-ii-definitive-edition-1.yml",
                               "mafia-the-old-country-1.yml"};
    const QStringList ids   = {"mafia3", "mafiadefinitiveedition", "mafia2",
                               "mafia2definitiveedition", "mafiatheoldcountry"};
    for (int i = 0; i < ids.size(); ++i) {
        const GameAdapter *a = GameAdapterRegistry::find(ids[i]);
        if (!a || a->lutrisTokens().isEmpty()) continue;
        QStringList hits;
        for (const QString &slug : slugs) {
            bool all = true;
            for (const QString &tok : a->lutrisTokens())
                if (!slug.contains(tok) && !store_scan::normalizeTitle(slug).contains(
                                               store_scan::normalizeTitle(tok)))
                    all = false;
            if (all) hits << slug;
        }
        check(qPrintable(ids[i] + ": Lutris tokens match only its own config"),
              hits == QStringList({slugs[i]}), hits.join(','));
    }
}

// Kingdom Come: Deliverance and its sequel: the install folder is the deploy
// folder, two up from the exe, and the one-folder-per-mod mapping in
// kcd_mods.h is switched on for these two and nothing else.
// Read off the real install on 2026-12-10, as the adapter's own comment
// records: the bootstrap exe at the root, the Funcom launcher beside it,
// paks gathered into ConanSandbox/Mods.
static void testConanExilesClassification()
{
    std::cout << "\n[Conan Exiles]\n";
    const QString      id = QStringLiteral("conanexiles");
    const GameAdapter *a  = GameAdapterRegistry::find(id);
    check("conanexiles: adapter exists", a != nullptr);
    if (a) {
        check("conanexiles: Steam app 440900, the original's id",
              a->steamAppId() == QLatin1String("440900"), a->steamAppId());
        check("conanexiles: Steam folder and the bootstrap exe at its root",
              a->steamLayout().folder == QLatin1String("Conan Exiles") &&
                  a->steamLayout().exe == QLatin1String("ConanSandbox.exe"),
              a->steamLayout().folder + "/" + a->steamLayout().exe);
        check("conanexiles: the Funcom launcher is a launcher",
              a->hasLauncher() &&
                  a->steamLayout().launcher == QLatin1String("Launcher/FuncomLauncher.exe"),
              a->steamLayout().launcher);
        // The exe sits at the install root, so the deploy root is the install
        // folder with no hop at all - the arithmetic that catches a wrong depth.
        const QString install = QStringLiteral("/games/Conan Exiles");
        const QString exeDir  = QFileInfo(install + "/" + a->steamLayout().exe).path();
        const QString dataDir = QDir::cleanPath(exeDir + "/" + a->dataSubdir());
        check("conanexiles: deploys into the install folder",
              dataDir == install &&
                  QDir::cleanPath(dataDir + "/" + a->gameRootFromData()) == install,
              dataDir);
        check("conanexiles: overlaid, not hunted for a Data/ root", a->overlayDeploy());
        check("conanexiles: paks gather into ConanSandbox/Mods",
              a->pakModsSubdir() == QLatin1String("ConanSandbox/Mods"), a->pakModsSubdir());
        check("conanexiles: the game's own folders are known",
              a->gameFolders().contains(QStringLiteral("ConanSandbox")) &&
                  a->gameFolders().contains(QStringLiteral("Engine")));
        check("conanexiles: the load list is its own, not a plugins.txt",
              a->isConanExiles() && a->loadOrderStyle() == LoadOrderStyle::Unknown &&
                  a->scriptExtenderLoaders().isEmpty());
        check("conanexiles: its Nexus section is its id, and resolves back",
              a->nexusDomains() == QStringList({id}) &&
                  GameAdapterRegistry::findByNexusDomain(id) == a);
        check("conanexiles: not pinned, not in the first-run chooser",
              !a->pinned() && !a->builtin());
    }
    // An exact set, like Kingdom Come's: a second game must not inherit the
    // generated load list by accident.
    QStringList others;
    for (const GameAdapter *g : GameAdapterRegistry::all())
        if (g->isConanExiles() && QString(g->id()) != id) others << g->id();
    check("no other game writes modlist.txt", others.isEmpty(), others.join(','));
}

static void testKingdomComeClassification()
{
    std::cout << "\n[Kingdom Come: Deliverance I and II]\n";
    struct Want {
        const char *id, *app, *folder, *exe, *gogFolder, *gogExe;
    };
    const Want wants[] = {
        {"kingdomcomedeliverance", "379430", "KingdomComeDeliverance",
         "Bin/Win64/KingdomCome.exe", "Kingdom Come Deliverance",
         "bin/Win64/KingdomCome.exe"},
        {"kingdomcomedeliverance2", "1771300", "KingdomComeDeliverance2",
         "Bin/Win64MasterMasterSteamPGO/KingdomCome.exe", "Kingdom Come Deliverance II",
         "Bin/Win64MasterMasterGogPGO/KingdomCome.exe"},
    };
    for (const Want &w : wants) {
        const QString      id = QString::fromLatin1(w.id);
        const GameAdapter *a  = GameAdapterRegistry::find(id);
        check(qPrintable(id + ": adapter exists"), a != nullptr);
        if (!a) continue;
        check(qPrintable(id + ": Steam app"), a->steamAppId() == QLatin1String(w.app),
              a->steamAppId());
        check(qPrintable(id + ": Steam folder and exe"),
              a->steamLayout().folder == QLatin1String(w.folder) &&
                  a->steamLayout().exe == QLatin1String(w.exe),
              a->steamLayout().folder + "/" + a->steamLayout().exe);
        check(qPrintable(id + ": GOG folder and exe, as GOG spells them"),
              a->gogLayouts().size() == 1 &&
                  a->gogLayouts().first().folder == QLatin1String(w.gogFolder) &&
                  a->gogLayouts().first().exe == QLatin1String(w.gogExe));
        check(qPrintable(id + ": no launcher"), !a->hasLauncher());
        // Both stores keep the exe two folders down, under different names.
        for (const QString &exe : {a->steamLayout().exe, a->gogLayouts().first().exe}) {
            const QString install = QStringLiteral("/games/Kingdom Come");
            const QString exeDir  = QFileInfo(install + "/" + exe).path();
            const QString dataDir = QDir::cleanPath(exeDir + "/" + a->dataSubdir());
            check(qPrintable(id + ": deploys into the install folder from " + exe),
                  dataDir == install &&
                      QDir::cleanPath(dataDir + "/" + a->gameRootFromData()) == install,
                  dataDir);
        }
        check(qPrintable(id + ": overlaid, not hunted for a Data/ root"),
              a->overlayDeploy());
        check(qPrintable(id + ": one folder per mod under Mods/"), a->isKingdomCome());
        check(
            qPrintable(id + ": Nexus sends its files over nxm, so no downloads watcher"),
            !a->manualDownloadsOnly());
        check(qPrintable(id + ": its Nexus section is its id, and resolves back"),
              a->nexusDomains() == QStringList({id}) &&
                  GameAdapterRegistry::findByNexusDomain(id) == a);
        check(qPrintable(id + ": no plugin list, no script extender, no pak route"),
              a->loadOrderStyle() == LoadOrderStyle::Unknown &&
                  a->scriptExtenderLoaders().isEmpty() && a->pakModsSubdir().isEmpty() &&
                  a->vanillaNameRoute().suffix.isEmpty());
        check(qPrintable(id + ": not pinned, not in the first-run chooser"),
              !a->pinned() && !a->builtin());
    }

    QStringList others;
    for (const GameAdapter *g : GameAdapterRegistry::all())
        if (g->isKingdomCome() && !QString(g->id()).startsWith("kingdomcomedeliverance"))
            others << g->id();
    check("no other game is given a folder per mod", others.isEmpty(), others.join(','));

    // The sequel's name only adds to the first game's, so nothing can match
    // the first game's Lutris config without matching the sequel's too.
    const QStringList slugs = {"kingdom-come-deliverance-1712345678.yml",
                               "kingdom-come-deliverance-ii-1712345678.yml"};
    const QStringList ids   = {"kingdomcomedeliverance", "kingdomcomedeliverance2"};
    for (int i = 0; i < ids.size(); ++i) {
        const GameAdapter *a = GameAdapterRegistry::find(ids[i]);
        if (!a || a->lutrisTokens().isEmpty()) continue;
        QStringList hits;
        for (const QString &slug : slugs) {
            bool all = true;
            for (const QString &tok : a->lutrisTokens())
                if (!slug.contains(tok) && !store_scan::normalizeTitle(slug).contains(
                                               store_scan::normalizeTitle(tok)))
                    all = false;
            if (all) hits << slug;
        }
        check(qPrintable(ids[i] + ": Lutris tokens match only its own config"),
              hits == QStringList({slugs[i]}), hits.join(','));
    }
    const GameAdapter *first  = GameAdapterRegistry::find("kingdomcomedeliverance");
    const GameAdapter *second = GameAdapterRegistry::find("kingdomcomedeliverance2");
    check("the first game has no Lutris tokens, the sequel has",
          first && second && first->lutrisTokens().isEmpty() &&
              !second->lutrisTokens().isEmpty());
}

// An nxm:// URL names a Nexus DOMAIN, while the adapters are keyed by profile
// id. The download guard needs the adapter behind a domain to name the game
// and to offer to add it, so the two spellings have to meet somewhere.
static void testAdapterByNexusDomain()
{
    std::cout << "\n[registry: a Nexus domain resolves to its adapter]\n";
    const GameAdapter *cyber = GameAdapterRegistry::findByNexusDomain("cyberpunk2077");
    check("a domain that is also an id resolves",
          cyber != nullptr && cyber->id() == QStringLiteral("cyberpunk2077"),
          cyber ? cyber->id() : QStringLiteral("<null>"));

    // Skyrim AE has no section of its own on Nexus, so its domain is SE's. A
    // file from that domain is an SE file, and SE is registered first.
    const GameAdapter *se = GameAdapterRegistry::findByNexusDomain("skyrimspecialedition");
    check("the shared Skyrim domain resolves to Special Edition, not Anniversary",
          se != nullptr && se->id() == QStringLiteral("skyrimspecialedition"),
          se ? se->id() : QStringLiteral("<null>"));
    const GameAdapter *ae = GameAdapterRegistry::find("skyrimanniversaryedition");
    check("and Anniversary really does buy from that domain",
          ae != nullptr && ae->nexusDomain() == QStringLiteral("skyrimspecialedition"),
          ae ? ae->nexusDomain() : QStringLiteral("<null>"));

    // Mafia III has a second section, the Definitive Edition's, and its
    // files are for the same install.
    const GameAdapter *mafia = GameAdapterRegistry::find("mafia3");
    check("Mafia III lists both of its sections, its own first",
          mafia &&
              mafia->nexusDomains() == QStringList({"mafia3", "mafia3definitiveedition"}),
          mafia ? mafia->nexusDomains().join(",") : QStringLiteral("<null>"));
    check("the DE section resolves to Mafia III",
          mafia &&
              GameAdapterRegistry::findByNexusDomain("mafia3definitiveedition") == mafia);
    check("whatever its case", mafia && GameAdapterRegistry::findByNexusDomain(
                                            "Mafia3DefinitiveEdition") == mafia);
    check("and is compared as Mafia III's own section",
          GameAdapterRegistry::primaryNexusDomain("mafia3definitiveedition") ==
              QStringLiteral("mafia3"),
          GameAdapterRegistry::primaryNexusDomain("mafia3definitiveedition"));
    check("a game's own section is left as it is",
          GameAdapterRegistry::primaryNexusDomain("skyrimspecialedition") ==
              QStringLiteral("skyrimspecialedition"));
    check("so is one nobody ships", GameAdapterRegistry::primaryNexusDomain("quakeiv") ==
                                        QStringLiteral("quakeiv"));
    check("a game with one section lists just that one",
          GameAdapterRegistry::find("morrowind") &&
              GameAdapterRegistry::find("morrowind")->nexusDomains() ==
                  QStringList({"morrowind"}));
    // An alias that were also some game's own section would hand that game's
    // downloads to the wrong profile.
    QString clashes;
    for (const GameAdapter *a : GameAdapterRegistry::all())
        for (const QString &alias : a->nexusDomainAliases())
            for (const GameAdapter *b : GameAdapterRegistry::all())
                if (b->id().compare(alias, Qt::CaseInsensitive) == 0 ||
                    b->nexusDomain().compare(alias, Qt::CaseInsensitive) == 0)
                    clashes += a->id() + ":" + alias + " ";
    check("no alias is another game's own section", clashes.isEmpty(), clashes);

    check("a game nobody ships resolves to nothing",
          GameAdapterRegistry::findByNexusDomain("quakeiv") == nullptr);
    check("an empty domain resolves to nothing",
          GameAdapterRegistry::findByNexusDomain("") == nullptr);

    // Every pinned game is one the guard may offer to add, so each of their
    // own domains has to come back to an adapter.
    QString unresolved;
    for (const GameAdapter *p : GameAdapterRegistry::pinned())
        if (!GameAdapterRegistry::findByNexusDomain(p->nexusDomain()))
            unresolved += p->id() + " ";
    check("every pinned game's own domain resolves", unresolved.isEmpty(), unresolved);
}
} // namespace adapters_section

namespace adapters_section {
// The layout measured on a Steam install, rebuilt in a temp dir: the paths the
// adapter states have to meet the files where the game actually keeps them.
static void testOblivionRemasteredLayout()
{
    std::cout << "\n-- adapters: Oblivion Remastered layout --\n";
    const auto *a = GameAdapterRegistry::find("oblivionremastered");
    check("registered", a != nullptr);
    if (!a) return;
    check("Steam app 2623190", a->steamAppId() == QStringLiteral("2623190"));
    check("deployable, with a plugin list kept inside Data/",
          !a->dataSubdir().isEmpty() && a->pluginsTxtInDataDir()
              && a->loadOrderStyle() == LoadOrderStyle::PlainListPluginsTxt);
    check("pinned", a->pinned());
    check("no separate launcher", !a->hasLauncher());

    QTemporaryDir t;
    const QString install = t.filePath("Oblivion Remastered");
    const QString exe  = install + "/" + a->steamLayout().exe;
    const QString data = QDir::cleanPath(QFileInfo(exe).absolutePath() + "/" + a->dataSubdir());
    check("Data/ resolves to Content/Dev/ObvData/Data",
          data.endsWith(QStringLiteral("/OblivionRemastered/Content/Dev/ObvData/Data")), data);
    check("and the game root back to the install folder",
          QDir::cleanPath(data + "/" + a->gameRootFromData()) == QDir::cleanPath(install));
    check("OBSE64's loader sits in Binaries/Win64",
          a->scriptExtenderLoaders().value(0)
              == QStringLiteral("OblivionRemastered/Binaries/Win64/obse64_loader.exe"));
    check("pak mods go to Content/Paks/~mods",
          a->pakModsSubdir() == QStringLiteral("OblivionRemastered/Content/Paks/~mods"));

    const auto *ob = GameAdapterRegistry::find("oblivion");
    check("the original keeps its old shape",
          ob && ob->gameRootFromData() == QStringLiteral("..") && !ob->pluginsTxtInDataDir()
              && ob->pakModsSubdir().isEmpty());
}
} // namespace adapters_section

static void run_game_adapters()
{
    std::cout << "=== GameAdapter registry tests ===\n";

    adapters_section::testAllAdaptersHaveBasicIdentity();
    adapters_section::testIdsAreUnique();
    adapters_section::testFindLookup();
    adapters_section::testHasLauncherDerivedFromLayouts();
    adapters_section::testPinnedContainsOpenMW();
    adapters_section::testDeployProvenMarksOnlyTheUntriedGames();
    adapters_section::testBuiltinIsSubsetOfAll();
    adapters_section::testLoadOrderClassification();
    adapters_section::testStarfieldIsFullyClassified();
    adapters_section::testSkyrimEditionsAreSeparate();
    adapters_section::testSkyrimEditionRuntimeSplit();
    adapters_section::testGameDetectDefaults();
    adapters_section::testNexusDomainDefaultsToId();
    adapters_section::testGothicFamilyAppIdsAndDomains();
    adapters_section::testGothic3DeploysAsAnOverlay();
    adapters_section::testEnderalClassification();
    adapters_section::testDarkSouls2Classification();
    adapters_section::testSekiroClassification();
    adapters_section::testOverlayGameFolders();
    adapters_section::testUnrealPakModGames();
    adapters_section::testCyberpunkClassification();
    adapters_section::testMafia3Classification();
    adapters_section::testFarCrySeriesClassification();
    adapters_section::testMafia3ScriptHook();
    adapters_section::testMafiaSeriesClassification();
    adapters_section::testKingdomComeClassification();
    adapters_section::testConanExilesClassification();
    adapters_section::testAdapterByNexusDomain();
    adapters_section::testArchiveConfigPerEngineFamily();
    adapters_section::testFallout4IsDiscoverable();
    adapters_section::testOblivionRemasteredLayout();

    // Skyblivion & Skywind run on the Skyrim SE/AE engine and share its Nexus
    // domain, Data/ deploy target, AsteriskPluginsTxt load order, and SKSE64.
    std::cout << "\n-- adapters: Skyblivion and Skywind SE engine classification --\n";
    for (const char *id : {"skyblivion", "skywind"}) {
        const GameAdapter *a = GameAdapterRegistry::find(QString::fromLatin1(id));
        check("Skyrim TC classified for Skyrim SE deployment",
              a && a->nexusDomain() == QStringLiteral("skyrimspecialedition")
                && a->dataSubdir() == QStringLiteral("Data")
                && a->loadOrderStyle() == LoadOrderStyle::AsteriskPluginsTxt
                && a->scriptExtenderLoaders() == QStringList({QStringLiteral("skse64_loader.exe")}),
              QString::fromLatin1(id));
    }
    check("shared skyrimspecialedition domain still resolves to SE first",
          GameAdapterRegistry::findByNexusDomain("skyrimspecialedition") ==
              GameAdapterRegistry::find("skyrimspecialedition"));
}

// -- deployment_report --------------------------------------------------------

static void run_deployment_report()
{
    std::cout << "=== deployment_report ===\n";

    // A fully-resolved Oblivion deployment: exercise the found/missing markers,
    // the Oblivion-only ini section, the manifest count, and prefix probing.
    deployment_report::Facts f;
    f.gameName = "Oblivion"; f.gameId = "oblivion";
    f.loadOrderStyle = "timestamp + Plugins.txt (Oblivion/FO3/FNV)";
    f.steamAppId = "22330";
    f.dataFolder = { "/games/Oblivion/Data", true };
    f.installDirKnown = true; f.scriptExtender = "obse_loader.exe";
    f.pluginsTxt = { "/prefix/Plugins.txt", false };
    f.showOblivionIni = true;
    f.oblivionIni = { "/prefix/Oblivion.ini", true };
    f.manifestPath = "/state/deploy.json"; f.haveManifest = true; f.deployedFileCount = 42;
    f.backupDir = "/state/backup";
    f.enabledInstalledMods = 7; f.dataRootCount = 3;
    f.prefixCandidates = { "/a/compatdata", "/b/compatdata" };
    f.prefixExists = { "  [found]", "  [MISSING]" };

    const QString r = deployment_report::format(f);
    check("header names the game+id", r.contains("Game:        Oblivion (oblivion)"));
    check("resolved+existing data folder is [found]",
          r.contains("/games/Oblivion/Data  [found]"));
    check("resolved+missing plugins.txt is [MISSING]",
          r.contains("/prefix/Plugins.txt  [MISSING]"));
    check("script-extender loader named", r.contains("obse_loader.exe [found]"));
    check("oblivion ini section present for oblivion", r.contains("Oblivion.ini:"));
    check("manifest file count shown", r.contains("[42 files currently deployed]"));
    check("mods-to-deploy line", r.contains("7 enabled+installed mod(s), 3 data root(s)"));
    check("prefix markers rendered per candidate",
          r.contains("/a/compatdata  [found]") && r.contains("/b/compatdata  [MISSING]"));

    // Unresolved paths render the distinct *** NOT RESOLVED *** form, not
    // "  [MISSING]", and the non-oblivion path hides the ini section.
    deployment_report::Facts g;
    g.gameName = "Skyrim SE"; g.gameId = "skyrimse";
    g.loadOrderStyle = "*-prefixed Plugins.txt (Skyrim SE/FO4)";
    g.dataFolder = { QString(), false };   // unresolved
    g.pluginsTxt = { QString(), false };
    g.showOblivionIni = false;
    g.manifestPath = "/state/deploy.json"; g.haveManifest = false;
    g.backupDir = "/state/backup";
    // no prefix candidates

    const QString r2 = deployment_report::format(g);
    check("unresolved data folder uses NOT RESOLVED, not MISSING",
          r2.contains("*** NOT RESOLVED") && !r2.contains("  [MISSING]"));
    check("no manifest -> nothing deployed yet",
          r2.contains("[nothing deployed yet]"));
    check("non-oblivion hides the ini section", !r2.contains("Oblivion.ini:"));
    check("empty steam appid shows (none)", r2.contains("Steam appid: (none)"));
    check("no prefix candidates -> explanatory line",
          r2.contains("(none - no steam appid or resolved install path)"));
}

// -- dll_overrides ------------------------------------------------------------
// Splicing entries into a live Proton prefix's user.reg. The file holds the
// whole prefix's configuration, so the bar is: touch the one section, leave
// every other byte alone, and never take away an override the user set.

namespace dllov_section {

// Shaped after a real Proton prefix: a per-exe AppDefaults override section
// (which must never be confused for the global one), the global section Wine
// keeps alphabetically sorted, and an unrelated section after it.
static QString sampleReg()
{
    return QStringLiteral(
        "WINE REGISTRY Version 2\n"
        ";; All keys relative to \\\\User\\\\S-1-5-21-0\n"
        "\n"
        "[Software\\\\Wine\\\\AppDefaults\\\\ffxvi.exe\\\\DllOverrides] 1785137682\n"
        "#time=1dd1d9a637cf812\n"
        "\"atiadlxx\"=\"builtin\"\n"
        "\n"
        "[Software\\\\Wine\\\\DllOverrides] 1785137682\n"
        "#time=1dd1d9a637ce01c\n"
        "\"atiadlxx\"=\"disabled\"\n"
        "\"atl100\"=\"native,builtin\"\n"
        "\"ucrtbase\"=\"native,builtin\"\n"
        "\n"
        "[Software\\\\Wine\\\\Drivers] 1785137682\n"
        "\"Graphics\"=\"x11\"\n");
}

static void testWrapperDetection()
{
    std::cout << "\n[dll_overrides: which DLLs even need an override]\n";
    check("dxgi is a wrapper (DS2LightingEngine, ReShade)",
          dll_overrides::isWrapperDll("dxgi.dll"));
    check("dinput8 is a wrapper (Souls Mod Engine)",
          dll_overrides::isWrapperDll("dinput8.dll"));
    check("extension and case are irrelevant",
          dll_overrides::isWrapperDll("D3D11"));
    check("a mod's own payload DLL is not (loaded by path, needs nothing)",
          !dll_overrides::isWrapperDll("nvngx_dlss.dll"));

    const QStringList picked = dll_overrides::wrapperDllsIn(
        {"dxgi.dll", "DINPUT8.DLL", "nvngx_dlss.dll", "shader/inner.dll",
         "readme.txt", "dxgi.dll"});
    check("root-level wrappers only, lowercased, deduped, sorted",
          picked == QStringList({"dinput8", "dxgi"}), picked.join(", "));
    check("a DLL in a subfolder is not on the loader's search path",
          !picked.contains("inner"));

    // Cyberpunk: the deploy root is the install folder and the exe sits in
    // bin/x64/, so that is the folder the loader searches - not the root.
    const QStringList cp = dll_overrides::wrapperDllsIn(
        {"bin/x64/version.dll", "bin/x64/winmm.dll", "bin/x64/plugins/cet.dll",
         "archive/pc/mod/x.archive", "dxgi.dll"},
        QStringLiteral("bin/x64"));
    check("with an app dir, the wrappers beside the exe count and nothing else",
          cp == QStringList({"version", "winmm"}), cp.join(", "));
}

static void testAddKeepsTheFileIntact()
{
    std::cout << "\n[dll_overrides: adding an entry]\n";
    QStringList added, skipped;
    const QString out = dll_overrides::addOverrides(sampleReg(), {"dxgi"},
                                                    &added, &skipped);
    check("reports what it added", added == QStringList({"dxgi"}), added.join(", "));
    check("nothing skipped", skipped.isEmpty(), skipped.join(", "));
    check("entry written with native first so the game still starts without it",
          out.contains("\"dxgi\"=\"native,builtin\""));

    // Wine writes the section sorted; keep it that way or the next Wine save
    // reshuffles our line and the diff looks like something else moved.
    const int atl = out.indexOf("\"atl100\"=");
    const int dxgi = out.indexOf("\"dxgi\"=");
    const int ucrt = out.indexOf("\"ucrtbase\"=");
    check("inserted in alphabetical order", atl < dxgi && dxgi < ucrt,
          QStringLiteral("atl100=%1 dxgi=%2 ucrtbase=%3").arg(atl).arg(dxgi).arg(ucrt));

    check("the header line survives untouched",
          out.contains("[Software\\\\Wine\\\\DllOverrides] 1785137682\n"
                       "#time=1dd1d9a637ce01c\n"));
    check("the per-exe AppDefaults section is left alone",
          out.contains("[Software\\\\Wine\\\\AppDefaults\\\\ffxvi.exe\\\\DllOverrides]"));
    check("unrelated sections after it survive", out.contains("\"Graphics\"=\"x11\""));
    check("no entry landed above the #time comment",
          out.indexOf("#time=1dd1d9a637ce01c") < dxgi);
}

static void testExistingValueIsNeverTouched()
{
    std::cout << "\n[dll_overrides: an override the user set themselves]\n";
    // The user runs their own ReShade via d3d11, or has disabled a DLL on
    // purpose. Overwriting it would break their setup; recording it as "added"
    // would be worse - undeploy would then delete their setting.
    QStringList added, skipped;
    const QString out = dll_overrides::addOverrides(sampleReg(), {"atiadlxx"},
                                                    &added, &skipped);
    check("left as-is, reported as skipped", added.isEmpty() && skipped == QStringList({"atiadlxx"}),
          QStringLiteral("added=%1 skipped=%2").arg(added.join(","), skipped.join(",")));
    check("their value is preserved verbatim", out.contains("\"atiadlxx\"=\"disabled\""));
    check("file is byte-identical when there is nothing to add", out == sampleReg());
}

static void testRemoveIsExactAndScoped()
{
    std::cout << "\n[dll_overrides: taking an entry back out]\n";
    QStringList added;
    const QString withDxgi = dll_overrides::addOverrides(sampleReg(), {"dxgi"}, &added);
    QStringList removed;
    const QString back = dll_overrides::removeOverrides(withDxgi, added, &removed);
    check("reports what it removed", removed == QStringList({"dxgi"}), removed.join(", "));
    check("add then remove restores the file exactly", back == sampleReg());

    // Scoping: the same name exists in the per-exe section, which is not ours.
    QStringList removed2;
    const QString scoped = dll_overrides::removeOverrides(sampleReg(), {"atiadlxx"}, &removed2);
    check("removed from the global section", !scoped.contains("\"atiadlxx\"=\"disabled\""));
    check("the per-exe section's same-named entry stays",
          scoped.contains("\"atiadlxx\"=\"builtin\""));

    QStringList removed3;
    const QString noop = dll_overrides::removeOverrides(sampleReg(), {"dxgi"}, &removed3);
    check("removing something that isn't there is a no-op",
          removed3.isEmpty() && noop == sampleReg());
}

static void testCreatesSectionWhenPrefixHasNone()
{
    std::cout << "\n[dll_overrides: a prefix with no overrides yet]\n";
    const QString bare = QStringLiteral(
        "WINE REGISTRY Version 2\n"
        "\n"
        "[Software\\\\Wine\\\\Drivers] 1785137682\n"
        "\"Graphics\"=\"x11\"\n");
    QStringList added;
    const QString out = dll_overrides::addOverrides(bare, {"dxgi.dll"}, &added);
    check("section created", out.contains("[Software\\\\Wine\\\\DllOverrides]"));
    check("entry present", out.contains("\"dxgi\"=\"native,builtin\""));
    check("reported as added", added == QStringList({"dxgi"}), added.join(", "));
    check("the existing section is untouched", out.contains("\"Graphics\"=\"x11\""));
    check("file still ends in a newline", out.endsWith(QLatin1Char('\n')));

    // Re-reading what we wrote must find it, or a second deploy would add a
    // duplicate key and undeploy would only ever remove one of them.
    QStringList added2, skipped2;
    const QString twice = dll_overrides::addOverrides(out, {"dxgi"}, &added2, &skipped2);
    check("adding twice is idempotent",
          added2.isEmpty() && skipped2 == QStringList({"dxgi"}) && twice == out);
}

} // namespace dllov_section

static void run_dll_overrides()
{
    std::cout << "=== dll_overrides (Proton prefix user.reg) tests ===\n";

    dllov_section::testWrapperDetection();
    dllov_section::testAddKeepsTheFileIntact();
    dllov_section::testExistingValueIsNeverTouched();
    dllov_section::testRemoveIsExactAndScoped();
    dllov_section::testCreatesSectionWhenPrefixHasNone();
}

// -- steam_client: is Steam up before a Proton launch -------------------------
//
// On 2026-10-19 Fallout 4 was started through F4SE with Steam closed and never
// appeared: the game started Steam to relaunch itself and the F4SE instance was
// lost. The launch now waits for Steam, and these are the files it asks.

namespace steam_section {

static void write(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) { f.write(bytes); f.close(); }
}

// registry.vdf as Steam writes it: HKLM's SteamPID, HKCU's ActiveProcess.
static QByteArray registry(qint64 pid, const char *activeUser)
{
    QByteArray r = "\"Registry\"\n{\n\t\"HKLM\"\n\t{\n\t\t\"Software\"\n\t\t{\n"
                   "\t\t\t\"Valve\"\n\t\t\t{\n\t\t\t\t\"Steam\"\n\t\t\t\t{\n"
                   "\t\t\t\t\t\"SteamPID\"\t\t\"" + QByteArray::number(pid) + "\"\n"
                   "\t\t\t\t}\n\t\t\t}\n\t\t}\n\t}\n";
    if (activeUser)
        r += "\t\"HKCU\"\n\t{\n\t\t\"ActiveProcess\"\n\t\t{\n"
             "\t\t\t\"ActiveUser\"\t\t\"" + QByteArray(activeUser) + "\"\n\t\t}\n\t}\n";
    return r + "}\n";
}

static void testState()
{
    std::cout << "\n[steam_client::state: Steam's own files]\n";
    QTemporaryDir dot;
    const qint64 steamPid = 4242;
    const steam_client::PidCheck isSteam = [&](qint64 pid) { return pid == steamPid; };
    const steam_client::AgeCheck age = [](qint64) { return qint64(30000); };

    write(dot.filePath("registry.vdf"), registry(0, nullptr));   // as left by an exit
    auto s = steam_client::state(dot.path(), isSteam, age);
    check("SteamPID 0 is not running", !s.running && !s.loggedIn);

    write(dot.filePath("steam.pid"), "4242\n");
    s = steam_client::state(dot.path(), isSteam, age);
    check("a starting Steam shows in steam.pid first", s.running && !s.loggedIn);

    write(dot.filePath("registry.vdf"), registry(steamPid, "0"));
    s = steam_client::state(dot.path(), isSteam, age);
    check("running but nobody signed in yet", s.running && s.knowsLogin && !s.loggedIn);

    write(dot.filePath("registry.vdf"), registry(steamPid, "123456789"));
    s = steam_client::state(dot.path(), isSteam, age);
    check("signed in: ready, and up for as long as the process says",
          s.running && s.loggedIn && s.runningForMs == 30000);

    write(dot.filePath("registry.vdf"), registry(9999, "123456789"));
    write(dot.filePath("steam.pid"), "9999");
    s = steam_client::state(dot.path(), isSteam, age);
    check("a pid that is not Steam's is not running, whatever the registry says",
          !s.running && !s.loggedIn);

    check("no files at all: not running",
          !steam_client::state(dot.filePath("nowhere"), isSteam, age).running);
}

static void testNext()
{
    std::cout << "\n[steam_client::next: go, wait, give up]\n";
    using steam_client::Next;
    using steam_client::State;
    const State down{false, false, false, 0};
    const State starting{true, false, true, 2000};
    const State ready{true, true, true, 500};
    const State noKeyNew{true, false, false, 1000};
    const State noKeyOld{true, false, false, steam_client::kNoLoginGraceMs};
    check("signed in: go", steam_client::next(ready, 500) == Next::Go);
    check("starting: wait", steam_client::next(starting, 5000) == Next::Wait);
    check("not up yet: wait", steam_client::next(down, 5000) == Next::Wait);
    check("no ActiveUser key: a Steam that has been up a while goes at once",
          steam_client::next(noKeyOld, 0) == Next::Go);
    check("one just started gets its sign-in time",
          steam_client::next(noKeyNew, 2000) == Next::Wait);
    check("and nothing waits for good",
          steam_client::next(starting, steam_client::kTimeoutMs) == Next::GiveUp
              && steam_client::next(down, steam_client::kTimeoutMs) == Next::GiveUp);
}

} // namespace steam_section

static void run_steam_client()
{
    std::cout << "=== steam_client tests ===\n";
    steam_section::testState();
    steam_section::testNext();
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    run_bethesda_deploy();
    run_bethesda_loadorder();
    run_root_routes();
    run_bethesda_archives();
    run_fear_archcfg();
    run_valve_adapters();
    run_witcher_adapters();
    run_kotor_adapters();
    run_avowed_adapter();
    run_shelf_adapters();
    run_bethesda_custom_ini();
    run_deployment_report();
    run_proton_paths();
    run_steam_client();
    run_dll_overrides();
    run_game_adapters();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
