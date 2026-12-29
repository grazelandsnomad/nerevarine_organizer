// The launch-blocking rules. These decide what stands between "play" and the
// game starting, and until now not one of them was under test - the largest of
// the zero-refactor gaps found in the 2026-09 coverage census: the module was
// already free functions with a header, it just had no target.
//
// scan() itself is judgement over row data, so every rule here is a table of
// rows in and a list of rows out. The dialog half (showDialog) stays untested
// for the usual reason: it ends in exec().

#include "launch_warnings.h"
#include "reshade_check.h"
#include "modlist_doctor.h"
#include "launch_ui.h"
#include "state_recovery.h"

#include "forbidden_mods.h"
#include "modentry.h"
#include "modroles.h"
#include "translator.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

namespace {

// One mod row, shaped the way a snapshot of the list shapes them.
ModEntry mod(const QString &name, bool enabled = true, int installStatus = 1,
             const QString &modPath = {})
{
    ModEntry e;
    e.displayName   = name;
    e.installStatus = installStatus;
    e.modPath       = modPath;
    e.checked       = enabled;
    return e;
}

void testOnlyEnabledModsCanBlockLaunch()
{
    std::cout << "\n[a warning needs an enabled mod behind it]\n";
    ModEntry off             = mod(QStringLiteral("Disabled One"), false);
    off.hasMissingDependency = true;
    off.missingDependencies  = {QStringLiteral("Some Framework - disabled")};

    ModEntry sep;
    sep.itemType    = QStringLiteral("separator");
    sep.displayName = QStringLiteral("-- Visuals --");
    sep.checked     = true;

    const auto r =
        launch_warnings::scan({off, sep}, nullptr, QStringLiteral("morrowind"));
    check("a disabled mod's missing deps are not launch-blocking",
          r.missingDeps.isEmpty(), r.missingDeps.join("; "));
    check("a separator is not a mod", r.total() == 0);
    check("no rows, no warnings", launch_warnings::scan({}, nullptr, {}).total() == 0);
}

void testMissingDependenciesAreNamedPerEntry()
{
    std::cout << "\n[missing dependencies, one row each]\n";
    ModEntry m = mod(QStringLiteral("Folder Name"));
    // The display name the user chose outranks the folder the row carries.
    m.customName           = QStringLiteral("My Nice Name");
    m.hasMissingDependency = true;
    m.missingDependencies  = {QStringLiteral("Framework A - disabled"),
                              QStringLiteral("Framework B - not installed")};

    const auto r = launch_warnings::scan({m}, nullptr, {});
    check("both entries become rows", r.missingDeps.size() == 2,
          QString::number(r.missingDeps.size()));
    check("named by the custom name, not the folder",
          r.missingDeps.first().startsWith(QStringLiteral("My Nice Name:")),
          r.missingDeps.first());
    check("they count toward the total", r.total() == 2);
}

void testAnEmptyInstallIsFlaggedAndAnyContentClearsIt()
{
    std::cout << "\n[an installed mod with nothing in it]\n";
    QTemporaryDir dir;

    // Truly empty folder: marked installed, nothing on disk.
    const QString emptyPath = dir.filePath(QStringLiteral("empty"));
    QDir().mkpath(emptyPath);

    // Any file at all is accepted - the format may simply be one this app
    // does not know, and flagging somebody's working mod is worse than
    // missing a broken one.
    const QString anyFilePath = dir.filePath(QStringLiteral("anyfile"));
    QDir().mkpath(anyFilePath);
    {
        QFile f(anyFilePath + QStringLiteral("/readme.txt"));
        check("fixture file opens", f.open(QIODevice::WriteOnly));
        f.write("hi");
    }

    const QList<ModEntry> rows = {
        mod(QStringLiteral("Empty"), true, 1, emptyPath),
        mod(QStringLiteral("HasFile"), true, 1, anyFilePath),
        // Not installed yet: nothing on disk is exactly what is expected.
        mod(QStringLiteral("Pending"), true, 0, emptyPath),
    };

    const auto r = launch_warnings::scan(rows, nullptr, {});
    check("the empty install is flagged", r.emptyInstalls.size() == 1,
          r.emptyInstalls.join("; "));
    check("and it is the right one",
          r.emptyInstalls.first().startsWith(QStringLiteral("Empty:")));
}

// Far Cry 4's archives come in pairs: patch.fat indexes patch.dat. A mod
// shipping half of one installs cleanly and then stops the game at boot, the
// commonest complaint for that game, so the half is named before the start.
// Only for a game whose adapter says its archives are paired.
// Off Nexus, most of Far Cry 4's scene ships packages for the Far Cry Mod
// Installer - .a2/.a3/.a4/.a5/.bin files fed to a separate Windows tool that
// rewrites the game's archives in place. They are not game files: deploying
// one puts it where nothing reads it and reports success. Say so instead.
void testAPackageForAnExternalInstallerIsNamed()
{
    std::cout << "\n[a mod that is a package for a separate installer]\n";
    QTemporaryDir dir;
    const auto    put = [&](const QString &rel) {
        const QString p = dir.filePath(rel);
        QDir().mkpath(QFileInfo(p).path());
        QFile f(p);
        check("fixture file opens", f.open(QIODevice::WriteOnly));
        f.write("x");
    };
    put(QStringLiteral("GoldenPath/_FC4_GoldenPath.bin"));
    put(QStringLiteral("GoldenPath/readme.txt"));
    put(QStringLiteral("Packs/one.a3"));
    put(QStringLiteral("Packs/two.a4"));
    put(QStringLiteral("Real/data_win32/patch.fat"));
    put(QStringLiteral("Real/data_win32/patch.dat"));

    // The detector on its own: pure, and the same answer both surfaces use.
    const QStringList exts{".a2", ".a3", ".a4", ".a5", ".bin"};
    check("it names the package, not the readme",
          launch_warnings::externalInstallerPackages(
              dir.filePath(QStringLiteral("GoldenPath")), exts) ==
              QStringList({QStringLiteral("_FC4_GoldenPath.bin")}));
    check("several come back sorted",
          launch_warnings::externalInstallerPackages(
              dir.filePath(QStringLiteral("Packs")), exts) ==
              QStringList({QStringLiteral("one.a3"), QStringLiteral("two.a4")}));
    check("a real archive pair is not one",
          launch_warnings::externalInstallerPackages(dir.filePath(QStringLiteral("Real")),
                                                     exts)
              .isEmpty());
    check("and no suffixes means no answer",
          launch_warnings::externalInstallerPackages(
              dir.filePath(QStringLiteral("GoldenPath")), {})
              .isEmpty());

    const QList<ModEntry> rows = {
        mod(QStringLiteral("GoldenPath"), true, 1,
            dir.filePath(QStringLiteral("GoldenPath"))),
        mod(QStringLiteral("Real"), true, 1, dir.filePath(QStringLiteral("Real"))),
    };
    const auto r = launch_warnings::scan(rows, nullptr, QStringLiteral("farcry4"));
    check("one row, for the package and not the archive pair",
          r.externalInstaller.size() == 1, r.externalInstaller.join("; "));
    check("and it names the mod and the file",
          !r.externalInstaller.isEmpty() &&
              r.externalInstaller.first() ==
                  QStringLiteral("GoldenPath: _FC4_GoldenPath.bin"),
          r.externalInstaller.join("; "));
    check("it counts toward the dialog's total", r.total() >= 1,
          QString::number(r.total()));

    // A game with no such tool says nothing, whatever the mod holds.
    check("no external installer declared, no rows",
          launch_warnings::scan(rows, nullptr, QStringLiteral("cyberpunk2077"))
              .externalInstaller.isEmpty());
}

void testHalfAnArchivePairIsNamed()
{
    std::cout << "\n[a mod shipping one half of an archive pair]\n";
    QTemporaryDir dir;
    const auto    put = [&](const QString &rel) {
        const QString p = dir.filePath(rel);
        QDir().mkpath(QFileInfo(p).path());
        QFile f(p);
        check("fixture file opens", f.open(QIODevice::WriteOnly));
        f.write("x");
    };
    put(QStringLiteral("Half/data_win32/patch.fat"));
    put(QStringLiteral("Whole/data_win32/patch.fat"));
    put(QStringLiteral("Whole/data_win32/patch.dat"));
    put(QStringLiteral("Bare/patch.dat"));

    const QList<ModEntry> rows = {
        mod(QStringLiteral("Half"), true, 1, dir.filePath(QStringLiteral("Half"))),
        mod(QStringLiteral("Whole"), true, 1, dir.filePath(QStringLiteral("Whole"))),
        mod(QStringLiteral("Bare"), true, 1, dir.filePath(QStringLiteral("Bare"))),
    };

    const auto r = launch_warnings::scan(rows, nullptr, QStringLiteral("farcry4"));
    check("the two halves are named, the complete pair is not",
          r.unpairedArchives.size() == 2, r.unpairedArchives.join("; "));
    check("the .fat with no .dat says which is missing",
          r.unpairedArchives.filter(QStringLiteral("Half: patch.fat without patch.dat"))
                  .size() == 1,
          r.unpairedArchives.join("; "));
    check("and so does the .dat with no .fat",
          r.unpairedArchives.filter(QStringLiteral("Bare: patch.dat without patch.fat"))
                  .size() == 1,
          r.unpairedArchives.join("; "));
    check("they count toward the dialog's total", r.total() >= 2,
          QString::number(r.total()));

    // A game whose archives are not paired says nothing about any of this.
    check("no pair rule, no rows",
          launch_warnings::scan(rows, nullptr, QStringLiteral("cyberpunk2077"))
              .unpairedArchives.isEmpty());
}

void testForbiddenModsAreCaughtByModPage()
{
    std::cout << "\n[an enabled mod on the forbidden list]\n";
    QTemporaryDir dir;

    // The registry's own on-disk shape: name \t url \t annotation. A
    // non-Morrowind game id, so the legacy-migration path stays out of the
    // fixture's way.
    const QString path = dir.filePath(QStringLiteral("forbidden_mods_oblivion.txt"));
    {
        QFile f(path);
        check("fixture list opens", f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("Bad Mod\thttps://www.nexusmods.com/oblivion/mods/123\tbreaks saves\n");
    }
    ForbiddenModsRegistry reg;
    reg.reload(path, QStringLiteral("oblivion"), QString());
    check("the fixture entry loaded", reg.size() == 1, QString::number(reg.size()));

    ModEntry bad  = mod(QStringLiteral("Bad Mod"));
    bad.nexusUrl  = QStringLiteral("https://www.nexusmods.com/oblivion/mods/123");
    ModEntry fine = mod(QStringLiteral("Fine Mod"));
    fine.nexusUrl = QStringLiteral("https://www.nexusmods.com/oblivion/mods/999");
    ModEntry off  = mod(QStringLiteral("Bad But Off"), false);
    off.nexusUrl  = QStringLiteral("https://www.nexusmods.com/oblivion/mods/123");
    const QList<ModEntry> rows = {bad, fine, off};

    const auto r = launch_warnings::scan(rows, &reg, QStringLiteral("oblivion"));
    check("the enabled forbidden mod is one row", r.forbiddenEnabled.size() == 1,
          r.forbiddenEnabled.join("; "));
    check("with the reason quoted",
          r.forbiddenEnabled.first().contains(QStringLiteral("breaks saves")),
          r.forbiddenEnabled.first());
    check("an unlisted mod is not touched",
          !r.forbiddenEnabled.first().startsWith(QStringLiteral("Fine Mod")));

    // No game id means the check cannot know which list applies - silence,
    // not a guess against the wrong game's list.
    check("no game id, no forbidden rows",
          launch_warnings::scan(rows, &reg, QString()).forbiddenEnabled.isEmpty());
}

void testScriptExtenderRowsOnlyExistWithFindings()
{
    std::cout << "\n[script-extender rows come from findings alone]\n";
    launch_warnings::Result r;
    launch_warnings::addScriptExtender(r, skse_check::Findings{});
    check("empty findings add nothing", r.total() == 0);
    check("and leave no explainer", r.scriptExtenderExplain.isEmpty());
}

void testDoctorRowsComeFromFindings()
{
    std::cout << "\n[the doctor's rows come from its findings]\n";
    using modlist_doctor::Finding;
    using modlist_doctor::Kind;
    launch_warnings::Result r;
    launch_warnings::addDoctor(r, modlist_doctor::Findings{});
    check("empty findings add nothing", r.total() == 0);
    modlist_doctor::Findings f;
    f.items << Finding{Kind::ObsoleteShaderAddon,
                       QStringLiteral("Grass Lighting"),
                       QStringLiteral("Community Shaders"),
                       {QStringLiteral("grasslighting.ini")}}
            << Finding{Kind::IncompleteTranslation,
                       QStringLiteral("AS - Spanish"),
                       QStringLiteral("Alternate Start"),
                       {}}
            << Finding{Kind::SiblingVariants,
                       QStringLiteral("SMIM"),
                       {},
                       {QStringLiteral("a.esp"), QStringLiteral("b.esp"),
                        QStringLiteral("38")}}
            << Finding{Kind::IdleConfigs,
                       QStringLiteral("Legionary"),
                       QStringLiteral("inventoryinjector.dll"),
                       {QStringLiteral("inventoryinjector"), QStringLiteral("3")}};
    launch_warnings::addDoctor(r, f);
    check("one row per finding, each in its own section",
          r.doctorObsolete.size() == 1 && r.doctorTranslations.size() == 1 &&
              r.doctorVariants.size() == 1 && r.doctorIdleConfigs.size() == 1 &&
              r.total() == 4);
    check("the rows are the findings through their keys",
          r.doctorObsolete.first() == T("launch_warn_doctor_obsolete_row")
                                          .arg(QStringLiteral("Grass Lighting"),
                                               QStringLiteral("grasslighting.ini"),
                                               QStringLiteral("Community Shaders")) &&
              r.doctorIdleConfigs.first() ==
                  T("launch_warn_doctor_idle_row")
                      .arg(QStringLiteral("inventoryinjector"),
                           QStringLiteral("inventoryinjector.dll"),
                           QStringLiteral("Legionary"), QStringLiteral("3")));
    check("the report on its own carries the same rows, and the all-clear when empty",
          launch_warnings::doctorReport(f).contains(r.doctorVariants.first()) &&
              launch_warnings::doctorReport(modlist_doctor::Findings{}) ==
                  T("doctor_report_clean"));
}

// Which paragraph goes above the list. Through T(), as the dialog composes it:
// the choice is what is under test, not the English.
void testTheExplainerNamesTheVersionThatChangedTheFormat()
{
    std::cout << "\n[script-extender explainer: the game's version or the format's]\n";

    skse_check::Findings f;
    f.game.major     = 1;
    f.game.minor     = 7;
    f.game.build     = 104;
    f.game.valid     = true;
    f.databaseFormat = 5;
    f.loaderFile     = QStringLiteral("skse64_1_7_104.dll");
    skse_check::Stale s;
    s.file  = QStringLiteral("MLO.dll");
    s.mod   = QStringLiteral("Modern Lighting Overhaul 2 (MLO2)");
    s.built = QDateTime(QDate(2026, 8, 14), QTime(12, 0)).toUTC();
    f.stale << s;

    // 1.7.104 kept the format 1.7.99 introduced: a build for 1.7.99 is what
    // the mod needs, and another game update changes nothing.
    f.formatSince.major = 1;
    f.formatSince.minor = 7;
    f.formatSince.build = 99;
    f.formatSince.valid = true;
    launch_warnings::Result inherited;
    launch_warnings::addScriptExtender(inherited, f);
    check("a format the game inherited names the version that brought it",
          inherited.scriptExtenderExplain.contains(
              T("launch_warn_skse_each_is_a_mod_since")
                  .arg(QStringLiteral("1.7.99"), QStringLiteral("5"),
                       QStringLiteral("1.7.104"))),
          inherited.scriptExtenderExplain);
    check("and one row is one row", inherited.scriptExtenderStale.size() == 1);

    // The button asks each mod's own page; an abandoned mod's working build
    // is somebody else's, published separately. Said whichever wording the
    // paragraph above took.
    check("where a rebuild actually lives is said too",
          inherited.scriptExtenderExplain.contains(
              T("launch_warn_skse_rebuilds_are_separate_mods")),
          inherited.scriptExtenderExplain);

    // The two outcomes, said once above the list.
    {
        skse_check::Findings two = f;
        two.stopping             = 1;
        skse_check::Stale refused;
        refused.file    = QStringLiteral("ImmersiveEquipmentDisplays.dll");
        refused.mod     = QStringLiteral("Immersive Equipment Displays");
        refused.built   = QDateTime(QDate(2023, 12, 10), QTime(12, 0)).toUTC();
        refused.outcome = skse_check::Stale::Outcome::RefusedBySkse;
        two.stale << refused;
        two.refused = 1;

        launch_warnings::Result r2;
        launch_warnings::addScriptExtender(r2, two);
        check("a refused row says the game runs without it",
              r2.scriptExtenderStale.last().contains(
                  T("launch_warn_skse_stale_refused")
                      .arg(QStringLiteral("Immersive Equipment Displays"),
                           QStringLiteral("ImmersiveEquipmentDisplays.dll"),
                           QStringLiteral("2023-12-10"))),
              r2.scriptExtenderStale.last());
        check(
            "and the split is explained above the list",
            r2.scriptExtenderExplain.contains(
                T("launch_warn_skse_outcomes")
                    .arg(QStringLiteral("1"), QStringLiteral("5"), QStringLiteral("1"))),
            r2.scriptExtenderExplain);
    }

    // A mod with no Nexus page cannot be part of the update check the dialog
    // is about to offer, so it is named instead of being dropped in silence.
    {
        ModEntry row;
        row.displayName          = QStringLiteral("Modern Lighting Overhaul 2 (MLO2)");
        row.itemType             = QStringLiteral("mod");
        skse_check::Findings one = f;
        one.stale.first().mod    = row.displayName;
        one.stopping             = 1;

        launch_warnings::Result linked;
        ModEntry                withPage = row;
        withPage.nexusUrl =
            QStringLiteral("https://www.nexusmods.com/skyrimspecialedition/mods/160748");
        launch_warnings::addScriptExtender(linked, one, {withPage});
        check("a mod with a page is not called unlinked",
              linked.scriptExtenderUnlinked.isEmpty());

        launch_warnings::Result unlinked;
        launch_warnings::addScriptExtender(unlinked, one, {row});
        check("one without is named, with where to put the page",
              unlinked.scriptExtenderUnlinked == QStringList{row.displayName} &&
                  unlinked.scriptExtenderExplain.contains(
                      T("launch_warn_skse_unlinked").arg(row.displayName)),
              unlinked.scriptExtenderExplain);
    }

    // The version that introduced the format: the game is the line.
    f.formatSince = f.game;
    launch_warnings::Result own;
    launch_warnings::addScriptExtender(own, f);
    check("a format this version introduced is explained by the game version",
          own.scriptExtenderExplain.contains(
              T("launch_warn_skse_each_is_a_mod").arg(QStringLiteral("1.7.104"))) &&
              !own.scriptExtenderExplain.contains(
                  T("launch_warn_skse_each_is_a_mod_since")
                      .arg(QStringLiteral("1.7.104"), QStringLiteral("5"),
                           QStringLiteral("1.7.104"))),
          own.scriptExtenderExplain);
}

// A mod that is nothing but a ReShade preset. Written for an Avowed nude mod
// whose whole download was AvowedNude.txt and ShaderToggler.ini: both files
// deployed, the row read installed, and the character stayed dressed because
// there was no ReShade in the game folder to read the second one.
static void testAReShadePresetIsRecognisedAndNeedsTheTool()
{
    std::cout << "\n[reshade: a mod that is only a preset]\n";
    QTemporaryDir tmp;
    const QDir base(tmp.path());
    const auto put = [&](const QString &rel, const QByteArray &body = "x") {
        QDir().mkpath(QFileInfo(base.filePath(rel)).absolutePath());
        QFile f(base.filePath(rel));
        if (f.open(QIODevice::WriteOnly)) f.write(body);
    };

    // The real mod: a readme and a preset, nothing the engine loads.
    put(QStringLiteral("preset/AvowedNude.txt"));
    put(QStringLiteral("preset/ShaderToggler.ini"));
    // The same preset shipped alongside actual content.
    put(QStringLiteral("both/ShaderToggler.ini"));
    put(QStringLiteral("both/stuff_P.pak"));
    // An ordinary mod.
    put(QStringLiteral("plain/stuff_P.pak"));

    check("the preset's files are found",
          reshade_check::configFilesIn(base.filePath("preset"))
              == QStringList{QStringLiteral("ShaderToggler.ini")});
    check("and it counts as config only",
          reshade_check::isOnlyConfig(base.filePath("preset")));
    // The distinction that matters: a pak mod with a preset in it works
    // whether or not ReShade is installed, so warning about it is noise.
    check("a mod that also ships a pak does not",
          !reshade_check::isOnlyConfig(base.filePath("both")));
    check("nor does a mod with no preset at all",
          !reshade_check::isOnlyConfig(base.filePath("plain"))
              && reshade_check::configFilesIn(base.filePath("plain")).isEmpty());

    // Is the tool there? Generous on purpose: a wrong "it is missing" tells
    // the user something untrue about their own install.
    put(QStringLiteral("exe_empty/Game.exe"));
    put(QStringLiteral("exe_reshade/ReShade.ini"));
    put(QStringLiteral("exe_proxy/dxgi.dll"));
    QDir().mkpath(base.filePath("exe_shaders/reshade-shaders"));
    check("an empty game folder has no ReShade",
          !reshade_check::installedIn(base.filePath("exe_empty")));
    check("ReShade.ini is ReShade", reshade_check::installedIn(base.filePath("exe_reshade")));
    check("so is the proxy dll it installs itself as",
          reshade_check::installedIn(base.filePath("exe_proxy")));
    check("so is its shader folder",
          reshade_check::installedIn(base.filePath("exe_shaders")));
    check("a folder that is not there is not a yes",
          !reshade_check::installedIn(base.filePath("nope")));

    // The rows.
    launch_warnings::Result quiet;
    launch_warnings::addReShade(quiet, reshade_check::Findings{});
    check("no findings, no rows", quiet.total() == 0 && quiet.reshadeExplain.isEmpty());

    reshade_check::Findings installed;
    installed.exeDir  = base.filePath("exe_reshade");
    installed.present = true;
    installed.rows    = {QStringLiteral("Avowed Nude: ShaderToggler.ini")};
    launch_warnings::Result withTool;
    launch_warnings::addReShade(withTool, installed);
    check("with ReShade there, nothing is said", withTool.reshadeConfig.isEmpty());

    reshade_check::Findings missing = installed;
    missing.present = false;
    missing.exeDir  = base.filePath("exe_empty");
    launch_warnings::Result r;
    launch_warnings::addReShade(r, missing);
    check("without it, the mod and its file are named",
          r.reshadeConfig.size() == 1
              && r.reshadeConfig.first().contains("Avowed Nude")
              && r.reshadeConfig.first().contains("ShaderToggler.ini"),
          r.reshadeConfig.join("; "));
    // The prose carries the folder to install the tool in. Its wording is a
    // translated string, and this binary loads no translations, so what can
    // be checked here is that there IS one - the wording itself is the
    // key-parity test's business.
    check("and there is prose to go with it", !r.reshadeExplain.isEmpty());
    check("it counts as a warning", r.total() == 1 && r.anything());
}

// Configs the distributor stopped reading: rows, and the prose that names
// the mods the game's own message does not.
static void testStrayConfigRowsNameTheirMods()
{
    std::cout << "\n[stray configs: rows and the mods behind them]\n";

    launch_warnings::Result empty;
    launch_warnings::addStrayConfigs(empty, kid_check::Findings{});
    check("empty findings add nothing",
          empty.total() == 0 && empty.strayConfigExplain.isEmpty());

    kid_check::Findings f;
    f.plugin.major    = 5;
    f.plugin.minor    = 0;
    f.plugin.build    = 1;
    f.plugin.valid    = true;
    const QString mod = QStringLiteral("B.O.O.B.I.E.S (aka Immersive Icons)");
    for (const char *file : {"BOOBIES_GENERAL_KID.ini", "BOOBIES_Skyrim_KID.ini"}) {
        kid_check::Stray s;
        s.file = QString::fromLatin1(file);
        s.mod  = mod;
        f.stray << s;
    }

    launch_warnings::Result r;
    launch_warnings::addStrayConfigs(r, f);
    check("one row per config", r.strayConfigs.size() == 2, r.strayConfigs.join("; "));
    check("and they count towards the dialog", r.total() == 2);
    // Through T(), as the dialog composes it: what is under test is which
    // values go where, not the English.
    check("the row is the mod and the file, in that order",
          r.strayConfigs.first() ==
              T("launch_warn_stray_kid_row")
                  .arg(mod, QStringLiteral("BOOBIES_GENERAL_KID.ini")),
          r.strayConfigs.first());
    // The whole point: the game's own box names no mod, so this must - the
    // distributor's version, the folder it reads, then the mods.
    check("the explanation carries the version, the folder and the mods",
          r.strayConfigExplain == T("launch_warn_stray_kid_lead")
                                      .arg(QStringLiteral("5.0.1"),
                                           QString::fromUtf16(kid_check::kConfigFolder),
                                           mod),
          r.strayConfigExplain);
}

// What Start looks like once it has been pressed. The widget half is not
// testable - WindowShell exposes no toolbar action - so the decision was put
// in launch_ui.h and this is it.
void testTheStartButtonStandsDownWhileRunning()
{
    std::cout << "\n[launch_ui: Start reads Running and refuses clicks]\n";
    const launch_ui::Look idle = launch_ui::look(false);
    check("idle is clickable and keeps the Start label",
          idle.enabled && idle.textKey == QStringLiteral("toolbar_launch_game"),
          idle.textKey);
    check("and idle styles nothing, so the green tint survives", idle.qss.isEmpty(),
          idle.qss);

    const launch_ui::Look run = launch_ui::look(true);
    check("running cannot be clicked", !run.enabled);
    check("running says so", run.textKey == QStringLiteral("toolbar_launch_running"),
          run.textKey);
    // The reason this is asserted: Qt greys a disabled button's text itself,
    // so without a :disabled rule the blue is thrown away and the state reads
    // as an ordinary dead button.
    check("and styles the disabled state, not just the base one",
          run.qss.contains(QStringLiteral("QToolButton:disabled")), run.qss);
    check("filled, which is what makes it readable on either theme",
          run.qss.contains(QStringLiteral("background-color")));
}

void testTheRunningStateAlwaysEnds()
{
    std::cout << "\n[launch_ui: the hold always expires]\n";
    const int loose = launch_ui::resetTimeoutMs(false);
    const int held  = launch_ui::resetTimeoutMs(true);
    // A launch handed to Heroic or a bare exe never reports back, so the hold
    // is short on purpose: long enough to eat a double click, short enough
    // that nobody is left waiting on a button.
    check("an unwatched launch is held for about half a minute",
          loose >= 10000 && loose <= 60000, QString::number(loose));
    check("a watched one waits for its own signal, with a longer backstop", held > loose,
          QString::number(held));
    check("but it is still bounded - nothing holds forever", held > 0 && held < 3600000,
          QString::number(held));
}

// The Launcher button gets the same hold with its own word: nothing is
// running while REDprelauncher is still coming up, so "Running" would be
// wrong, and "Launching" is what is happening.
void testTheLauncherButtonSaysLaunching()
{
    std::cout << "\n[launch_ui: Launcher reads Launching and refuses clicks]\n";
    using launch_ui::Button;
    const launch_ui::Look idle = launch_ui::look(Button::Launcher, false);
    check("idle keeps the Launcher label and is clickable",
          idle.enabled && idle.textKey == QStringLiteral("toolbar_launch_launcher"),
          idle.textKey);
    check("idle styles nothing and carries no tip",
          idle.qss.isEmpty() && idle.tipKey.isEmpty());

    const launch_ui::Look busy = launch_ui::look(Button::Launcher, true);
    check("busy cannot be clicked", !busy.enabled);
    check("busy says Launching, not Running",
          busy.textKey == QStringLiteral("toolbar_launcher_launching"), busy.textKey);
    check("with its own tip",
          busy.tipKey == QStringLiteral("toolbar_launcher_launching_tip"), busy.tipKey);
    check("and wears the one busy face Start wears",
          busy.qss == launch_ui::look(Button::Start, true).qss);

    // The first callers spell Start's face look(bool); that still means Start.
    check("look(bool) is still the Start face",
          launch_ui::look(true).textKey == launch_ui::look(Button::Start, true).textKey &&
              launch_ui::look(true).tipKey ==
                  QStringLiteral("toolbar_launch_running_tip"));
}

// When the app has lost its lists to a moved folder, as a user reported, and
// when it merely has none yet. The difference matters: one deserves a banner
// telling them where their lists went, the other must stay silent.
void testALostModlistIsRecognised()
{
    std::cout << "\n[state_recovery: a modlist file that is not where it should be]\n";
    using state_recovery::listLostNotFirstRun;
    //                   wizard  profile  fileExists  dirHasFolders  rowsEmpty
    check("a moved app folder is recognised",
          listLostNotFirstRun(true, true, false, true, true));
    check("a first run is not - there are no settings to have survived",
          !listLostNotFirstRun(false, true, false, true, true));
    check("an ordinary start is not: the file is there",
          !listLostNotFirstRun(true, true, true, true, true));
    check("an empty library is not, however it got that way",
          !listLostNotFirstRun(true, true, false, false, true));
    // A list the user emptied themselves still HAS a file, so the case above
    // covers it; this is the other half - rows loaded means nothing was lost.
    check("and neither is a list that loaded rows",
          !listLostNotFirstRun(true, true, false, true, false));
    check("no profile open, nothing to say",
          !listLostNotFirstRun(true, false, false, true, true));
}

} // namespace


// One stale script-extender row, built on `when`, with the given outcome.
static skse_check::Findings
staleFindings(skse_check::Stale::Outcome outcome,
              const QString             &when = QStringLiteral("2023-03-10"),
              const QString             &mod  = QStringLiteral("Scrambled Bugs"))
{
    skse_check::Findings f;
    f.game.major     = 1;
    f.game.minor     = 7;
    f.game.build     = 104;
    f.game.valid     = true;
    f.databaseFormat = 5;
    skse_check::Stale s;
    s.mod     = mod;
    s.file    = QStringLiteral("ScrambledBugs.dll");
    s.built   = QDateTime::fromString(when, QStringLiteral("yyyy-MM-dd"));
    s.outcome = outcome;
    f.stale << s;
    if (outcome == skse_check::Stale::Outcome::RefusedBySkse)
        f.refused = 1;
    else
        f.stopping = 1;
    return f;
}

static void testHeaderMatchesTheOutcome()
{
    std::cout << "\n[launch warnings: the headline matches what actually happens]\n";
    using O = skse_check::Stale::Outcome;

    launch_warnings::Result refused;
    launch_warnings::addScriptExtender(refused, staleFindings(O::RefusedBySkse));
    check("a refused plugin is counted as refused, not as stopping",
          refused.scriptExtenderRefused == 1 && refused.scriptExtenderStopping == 0,
          QStringLiteral("refused=%1 stopping=%2")
              .arg(refused.scriptExtenderRefused)
              .arg(refused.scriptExtenderStopping));
    const QString soft = launch_warnings::headerFor(refused);
    check("and the headline does NOT claim the game will not start",
          soft == T("launch_warn_header_skse_refused"), soft);

    launch_warnings::Result stopping;
    launch_warnings::addScriptExtender(stopping, staleFindings(O::StopsTheGame));
    const QString hard = launch_warnings::headerFor(stopping);
    check("a plugin that really does stop the game still says so",
          hard == T("launch_warn_header_skse"), hard);
    check("the two headlines are different sentences", soft != hard);

    // The bug was that one row of either kind produced the same words. Mixed,
    // the hard sentence is the true one: something will stop the game.
    launch_warnings::Result mixed;
    launch_warnings::addScriptExtender(mixed, staleFindings(O::RefusedBySkse));
    launch_warnings::addScriptExtender(mixed, staleFindings(O::StopsTheGame));
    check("one stopping row among refused ones wins the headline",
          launch_warnings::headerFor(mixed) == T("launch_warn_header_skse"));

    // Any other warning present and this is an ordinary mixed list again.
    launch_warnings::Result other = refused;
    other.emptyInstalls << QStringLiteral("Some Mod");
    check("with other warnings beside it, the generic headline returns",
          launch_warnings::headerFor(other) != soft &&
              launch_warnings::headerFor(other) != hard);
}

static void testAcknowledgedPluginsStayQuiet()
{
    std::cout << "\n[launch warnings: a plugin filed as known stays quiet]\n";
    using O = skse_check::Stale::Outcome;

    const QString entry = launch_warnings::skseAckEntry(
        QStringLiteral("Scrambled Bugs"), QStringLiteral("ScrambledBugs.dll"),
        QDateTime::fromString(QStringLiteral("2023-03-10"),
                              QStringLiteral("yyyy-MM-dd")));

    launch_warnings::Result shown;
    launch_warnings::addScriptExtender(shown, staleFindings(O::RefusedBySkse));
    check("unacknowledged, it is on the list", shown.scriptExtenderStale.size() == 1);
    check("and it carries the entry that would silence it",
          shown.scriptExtenderAck == QStringList{entry},
          shown.scriptExtenderAck.join(';'));

    launch_warnings::Result hidden;
    launch_warnings::addScriptExtender(hidden, staleFindings(O::RefusedBySkse), {},
                                       {entry});
    check("acknowledged, it says nothing at all",
          hidden.scriptExtenderStale.isEmpty() && hidden.total() == 0,
          QString::number(hidden.total()));

    // The point of keying on the build date: a rebuilt plugin is a new fact.
    launch_warnings::Result rebuilt;
    launch_warnings::addScriptExtender(
        rebuilt, staleFindings(O::RefusedBySkse, QStringLiteral("2026-11-01")), {},
        {entry});
    check("the same plugin rebuilt is news again",
          rebuilt.scriptExtenderStale.size() == 1,
          QString::number(rebuilt.scriptExtenderStale.size()));

    // A plugin that stops the game is not an opinion to be dismissed.
    launch_warnings::Result fatal;
    launch_warnings::addScriptExtender(fatal, staleFindings(O::StopsTheGame), {},
                                       {entry});
    check("one that stops the game cannot be acknowledged away",
          fatal.scriptExtenderStale.size() == 1);
    check("and it offers no entry to dismiss it with",
          fatal.scriptExtenderAck == QStringList{QString()},
          fatal.scriptExtenderAck.join(';'));
}

static void testMissingScriptExtenderWarnsInsteadOfSilentFallback()
{
    std::cout << "\n[script-extender missing loader: warn instead of silent launcher "
                 "fallback]\n";

    { // Multiple plugins deployed, no extender in the game folder at all.
        skse_check::Findings f;
        f.game.major    = 1;
        f.game.minor    = 7;
        f.game.build    = 104;
        f.game.valid    = true;
        f.missingLoader = true;
        f.pluginCount   = 33;

        launch_warnings::Result r;
        launch_warnings::addScriptExtender(r, f);
        check("missing extender adds a warning note",
              r.scriptExtenderNotes.size() == 1 && r.total() == 1);
        check("plural wording names plugin count and game version",
              r.scriptExtenderNotes.first() ==
                  T("launch_warn_skse_missing_loader")
                      .arg(QStringLiteral("33"), QStringLiteral("1.7.104")),
              r.scriptExtenderNotes.first());
    }
    { // Single plugin deployed, no extender.
        skse_check::Findings f;
        f.game.major    = 1;
        f.game.minor    = 7;
        f.game.build    = 104;
        f.game.valid    = true;
        f.missingLoader = true;
        f.pluginCount   = 1;

        launch_warnings::Result r;
        launch_warnings::addScriptExtender(r, f);
        check("singular wording is used for one plugin",
              r.scriptExtenderNotes ==
                  QStringList{T("launch_warn_skse_missing_loader_one")
                                  .arg(QStringLiteral("1.7.104"))});
    }
    { // Runtime DLL present, loader exe missing, plus a stale plugin: must
        // report the missing loader exe and must NOT reassure that the
        // extender is fine.
        skse_check::Findings f;
        f.game.major     = 1;
        f.game.minor     = 7;
        f.game.build     = 104;
        f.game.valid     = true;
        f.loaderFile     = QStringLiteral("skse64_1_7_104.dll");
        f.loaderRuntime  = f.game;
        f.missingLoader  = true;
        f.pluginCount    = 5;
        f.databaseFormat = 5;
        f.formatSince    = f.game;
        skse_check::Stale s;
        s.file  = QStringLiteral("Old.dll");
        s.mod   = QStringLiteral("Old Mod");
        s.built = QDateTime(QDate(2024, 1, 1), QTime(0, 0)).toUTC();
        f.stale << s;
        f.stopping = 1;

        launch_warnings::Result r;
        launch_warnings::addScriptExtender(r, f);
        check("missing loader exe names the runtime DLL and plugin count",
              r.scriptExtenderNotes ==
                  QStringList{T("launch_warn_skse_missing_loader_exe")
                                  .arg(QStringLiteral("skse64_1_7_104.dll"),
                                       QStringLiteral("5"))});
        check("does not claim the extender is fine when its exe is missing",
              !r.scriptExtenderExplain.contains(
                  T("launch_warn_skse_not_the_extender")
                      .arg(QStringLiteral("skse64_1_7_104.dll"))));
    }
    { // Single plugin with runtime DLL present and loader exe missing.
        skse_check::Findings f;
        f.game.major    = 1;
        f.game.minor    = 7;
        f.game.build    = 104;
        f.game.valid    = true;
        f.loaderFile    = QStringLiteral("skse64_1_7_104.dll");
        f.loaderRuntime = f.game;
        f.missingLoader = true;
        f.pluginCount   = 1;

        launch_warnings::Result r;
        launch_warnings::addScriptExtender(r, f);
        check("singular missing-loader-exe wording is used for one plugin",
              r.scriptExtenderNotes ==
                  QStringList{T("launch_warn_skse_missing_loader_exe_one")
                                  .arg(QStringLiteral("skse64_1_7_104.dll"))});
    }
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    testOnlyEnabledModsCanBlockLaunch();
    testMissingDependenciesAreNamedPerEntry();
    testAnEmptyInstallIsFlaggedAndAnyContentClearsIt();
    testForbiddenModsAreCaughtByModPage();
    testHalfAnArchivePairIsNamed();
    testAPackageForAnExternalInstallerIsNamed();
    testScriptExtenderRowsOnlyExistWithFindings();
    testDoctorRowsComeFromFindings();
    testTheExplainerNamesTheVersionThatChangedTheFormat();
    testMissingScriptExtenderWarnsInsteadOfSilentFallback();
    testAReShadePresetIsRecognisedAndNeedsTheTool();
    testStrayConfigRowsNameTheirMods();
    testHeaderMatchesTheOutcome();
    testAcknowledgedPluginsStayQuiet();
    testTheStartButtonStandsDownWhileRunning();
    testTheRunningStateAlwaysEnds();
    testTheLauncherButtonSaysLaunching();
    testALostModlistIsRecognised();

    std::cout << "\n";
    if (s_failed == 0)
        std::cout << "\033[32m" << s_passed << " / " << s_passed
                  << " tests passed\033[0m\n";
    else
        std::cout << s_passed << " passed, \033[31m" << s_failed << " failed\033[0m\n";
    return s_failed == 0 ? 0 : 1;
}
