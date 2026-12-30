// The flows the window hands its concerns to, driven through a fake shell:
// what they parse (import_formats) and what they do to the model, the
// persistence and the status line, with no window and no dialog.

#include "bethesda_deploy.h"
#include "creations.h"
#include "deploy_flow.h"
#include "import_flow.h"
#include "library_flow.h"
#include "import_formats.h"
#include "modentry.h"
#include "modlist_model.h"
#include "modroles.h"
#include "settings.h"
#include "user_state_paths.h"

#include <QApplication>
#include <QSettings>
#include <QStandardPaths>
#include <QDateTime>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QProcess>
#include <QThread>
#include <QTimer>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QStorageInfo>
#include <QTextStream>

#include <iostream>

#include "fake_shell.h"
#include "test_harness.h"

namespace {

// The VRAM check is about the machine, not the modlist: it is on by default
// and reports whatever else is holding video memory, so on any box with a
// GPU and a browser open every confirmLaunchIfWarnings() below would put up
// a modal nobody can answer and the suite would stop dead. Settings are
// isolated (QStandardPaths::setTestModeEnabled), so this touches no real
// config - but QSettings().clear() in a couple of tests wipes it, hence a
// helper rather than one call in main.
void quietVramCheck() { Settings::setVramCheckEnabled(false); }


void writeFile(const QString &path, const QString &text)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) f.write(text.toUtf8());
}

void testMO2LinesAndRows()
{
    std::cout << "testMO2LinesAndRows\n";
    using namespace import_formats;
    const QStringList lines = mo2ModlistLines(
        QStringLiteral("# comment\n+Low priority\n-Disabled one\n*unmanaged\n\n+Top_separator\n+Top mod\n"));
    check("comments and blanks go, the order flips (MO2 writes the top last)",
          lines == QStringList{QStringLiteral("+Top mod"), QStringLiteral("+Top_separator"),
                               QStringLiteral("*unmanaged"), QStringLiteral("-Disabled one"),
                               QStringLiteral("+Low priority")},
          lines.join(QLatin1Char('|')));

    QTemporaryDir tmp;
    const QString mods = tmp.filePath("mods");
    writeFile(mods + "/Top mod/meta.ini", QStringLiteral("[General]\nmodid=4242\nrepository=Nexus\n"));
    writeFile(mods + "/Foreign/meta.ini", QStringLiteral("[General]\nmodid=7\nrepository=GitHub\n"));
    QDir().mkpath(mods + "/Disabled one");

    const auto top = mo2Row(QStringLiteral("+Top mod"), mods, QStringLiteral("morrowind"), false);
    check("a Nexus mod gets its page and keeps its name as the custom name",
          top && top->nexusLinked && top->entry.nexusId == 4242
          && top->entry.nexusUrl == QStringLiteral("https://www.nexusmods.com/morrowind/mods/4242")
          && top->entry.customName == QStringLiteral("Top mod") && top->entry.checked
          && top->entry.installStatus == 0 && !top->folderLinked,
          top ? QStringLiteral("id=%1 url=%2 linked=%3").arg(top->entry.nexusId).arg(top->entry.nexusUrl).arg(top->nexusLinked)
              : QStringLiteral("no row"));
    const auto off = mo2Row(QStringLiteral("-Disabled one"), mods, QStringLiteral("morrowind"), true);
    check("a disabled mod with a folder is linked and installed, with a search page",
          off && !off->entry.checked && off->folderLinked && off->entry.installStatus == 1
          && off->entry.modPath == QDir(mods + "/Disabled one").absolutePath()
          && off->entry.sourceUrl.contains(QStringLiteral("search/?q=Disabled%20one")));
    const auto foreign = mo2Row(QStringLiteral("+Foreign"), mods, QStringLiteral("morrowind"), false);
    check("a non-Nexus repository is not a Nexus link", foreign && !foreign->nexusLinked
                                                        && foreign->entry.nexusUrl.isEmpty());
    const auto sep = mo2Row(QStringLiteral("+Top_separator"), mods, QStringLiteral("morrowind"), false);
    check("a separator is one, named without the suffix", sep && sep->entry.isSeparator()
                                                           && sep->entry.displayName == QStringLiteral("Top"));
    check("an unmanaged entry is nothing", !mo2Row(QStringLiteral("*unmanaged"), mods, {}, false)
                                           && !mo2Row(QStringLiteral("+"), mods, {}, false));
    const auto noDir = mo2Row(QStringLiteral("+Top mod"), QString(), QStringLiteral("morrowind"), true);
    check("without a mods folder nothing is read or linked",
          noDir && !noDir->nexusLinked && !noDir->folderLinked && noDir->entry.modPath.isEmpty());
}

void testMO2Instance()
{
    std::cout << "testMO2Instance\n";
    using namespace import_formats;
    QTemporaryDir tmp;
    check("a plain folder is not an instance", !resolveMO2Instance(tmp.path()).valid);
    QDir().mkpath(tmp.filePath("mods"));
    QDir().mkpath(tmp.filePath("profiles"));
    const auto bare = resolveMO2Instance(tmp.path());
    check("mods/ and profiles/ make one, at the defaults",
          bare.valid && bare.modsDir == tmp.path() + "/mods" && bare.profilesDir == tmp.path() + "/profiles");
    QDir().mkpath(tmp.filePath("elsewhere/mods"));
    writeFile(tmp.filePath("ModOrganizer.ini"),
              QStringLiteral("[Settings]\nmods_directory=@ByteArray(Z:%1\\\\elsewhere\\\\mods)\n"
                             "profiles_directory=@ByteArray(C:\\\\wine\\\\profiles)\n").arg(tmp.path()));
    const auto ini = resolveMO2Instance(tmp.path());
    check("a Z: path is the host's own, unwrapped and with slashes",
          ini.modsDir == tmp.path() + "/elsewhere/mods", ini.modsDir);
    check("a Wine drive that is not here falls back",
          ini.profilesDir == tmp.path() + "/profiles", ini.profilesDir);
}

void testWabbajackMods()
{
    std::cout << "testWabbajackMods\n";
    using namespace import_formats;
    const QByteArray json = R"({
      "Name": "A List", "Author": "Someone", "GameType": "SkyrimSpecialEdition",
      "Archives": [
        {"Name": "mod-1-2.7z", "Size": 100, "State": {"$type": "NexusDownloader, Wabbajack.Lib", "ModID": 1, "Name": "Big Mod", "GameName": "SkyrimSpecialEdition"}},
        {"Name": "mod-1-upd.7z", "Size": 500, "State": {"$type": "NexusDownloader, Wabbajack.Lib", "ModID": 1, "Name": "Big Mod - Update", "GameName": "SkyrimSpecialEdition"}},
        {"Name": "Skyrim.esm", "Size": 9, "State": {"$type": "GameFileSourceDownloader, Wabbajack.Lib", "Name": "Skyrim.esm"}},
        {"Name": "Mod Organizer 2.zip", "Size": 9, "State": {"$type": "HttpDownloader", "Name": "Mod Organizer 2", "Url": "https://x"}},
        {"Name": "tool.zip", "Size": 7, "State": {"$type": "GitHubDownloader", "Name": "", "User": "me", "Repository": "tool", "Tag": "v1"}},
        {"Name": "Visuals_separator", "Size": 0, "State": {"$type": "HttpDownloader", "Name": "Visuals_separator"}},
        {"Name": "old.7z", "Size": 3, "State": {"$type": "NexusDownloader", "ModID": 9, "Name": "Old Skyrim Mod", "GameName": "Skyrim"}}
      ]})";
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    const auto mods = wabbajackMods(root);
    QStringList names;
    for (const auto &m : mods) names << m.name;
    check("vanilla files and tools are skipped, one page is one mod",
          names == QStringList{QStringLiteral("Big Mod"), QStringLiteral("tool"),
                               QStringLiteral("Visuals"), QStringLiteral("Old Skyrim Mod")},
          names.join(QLatin1Char('|')));
    check("the merged page keeps the larger size and the shorter name",
          mods.at(0).sizeBytes == 500 && mods.at(0).nexusId == 1
          && mods.at(0).nexusUrl == QStringLiteral("https://www.nexusmods.com/skyrimspecialedition/mods/1"));
    check("a GitHub source names its release page",
          mods.at(1).sourceUrl == QStringLiteral("https://github.com/me/tool/releases/tag/v1"));
    check("a separator is one", mods.at(2).isSep && wabbajackRow(mods.at(2)).isSeparator());
    check("a mod's own game wins over the list's",
          mods.at(3).nexusUrl == QStringLiteral("https://www.nexusmods.com/skyrim/mods/9"));
    const ModEntry row = wabbajackRow(mods.at(0));
    check("a row is a checked, not installed mod with the size as the expectation",
          row.isMod() && row.checked && row.installStatus == 0 && row.expectedSize == 500
          && row.customName == QStringLiteral("Big Mod"));
    check("game slugs", wabbajackGameSlug(QStringLiteral("FalloutNV")) == QStringLiteral("falloutnewvegas")
                        && wabbajackGameSlug(QStringLiteral("Other")) == QStringLiteral("other"));
}

void testSniffAndBase()
{
    std::cout << "testSniffAndBase\n";
    using namespace import_formats;
    QTemporaryDir tmp;
    writeFile(tmp.filePath("mo2.txt"), QStringLiteral("# MO2\n+Some Mod\n-Other\n"));
    writeFile(tmp.filePath("nrv.txt"), QStringLiteral("+ /old/base/ModA\tModA\t1\n- /old/base/ModB\tModB\t0\n"));
    writeFile(tmp.filePath("junk.txt"), QStringLiteral("hello\n"));
    check("MO2 lines are bare names", sniffModlistFormat(tmp.filePath("mo2.txt")) == ModlistFormat::MO2);
    check("Nerevarine lines are tab-separated", sniffModlistFormat(tmp.filePath("nrv.txt")) == ModlistFormat::Nerevarine);
    check("anything else is unknown", sniffModlistFormat(tmp.filePath("junk.txt")) == ModlistFormat::Unknown
                                       && sniffModlistFormat(tmp.filePath("none.txt")) == ModlistFormat::Unknown);
    check("the foreign base is the missing paths' parent",
          detectModsBaseFromFile(tmp.filePath("nrv.txt")) == QStringLiteral("/old/base"));
    writeFile(tmp.filePath("here.txt"), QStringLiteral("+ %1\tX\t1\n").arg(tmp.path()));
    check("paths that exist need no remap", detectModsBaseFromFile(tmp.filePath("here.txt")).isEmpty());
}

void testImportFlowReplacesTheListFromAnMO2File()
{
    std::cout << "testImportFlowReplacesTheListFromAnMO2File\n";
    QTemporaryDir tmp;
    // The flow looks for the MO2 mods folder beside the modlist's folder
    // (profiles/../mods); with it there, nothing has to be asked.
    const QString profile = tmp.filePath("profiles");
    writeFile(profile + "/modlist.txt", QStringLiteral("+Low\n-Mid\n*overwrite\n+Section_separator\n+Top\n"));
    writeFile(tmp.filePath("mods/Top/meta.ini"), QStringLiteral("[General]\nmodid=77\n"));

    FakeShell shell;
    shell.modsDirValue = tmp.filePath("library");
    shell.modelStore.append(ModEntry::named(QStringLiteral("Old row")));
    ImportFlow flow(shell);

    flow.handleDroppedImportFile(profile + "/modlist.txt");

    const ModlistModel &m = shell.modelStore;
    check("the drop was sniffed as MO2 and asked before replacing", shell.replaceAsked == 1);
    check("the old row is gone and the file's rows are there, top first",
          m.count() == 4 && m.at(0).displayName == QStringLiteral("Top")
          && m.at(1).isSeparator() && m.at(1).displayName == QStringLiteral("Section")
          && m.at(2).displayName == QStringLiteral("Mid") && !m.at(2).checked
          && m.at(3).displayName == QStringLiteral("Low") && m.at(3).checked,
          QString::number(m.count()));
    check("the sibling mods folder gave Top its Nexus page",
          m.at(0).nexusUrl == QStringLiteral("https://www.nexusmods.com/morrowind/mods/77"),
          QStringLiteral("url=%1 id=%2 src=%3").arg(m.at(0).nexusUrl).arg(m.at(0).nexusId).arg(m.at(0).sourceUrl));
    check("saved once, counts and sections refreshed",
          shell.saves == 1 && shell.countUpdates == 1 && shell.sectionUpdates == 1);
    check("the status names what happened",
          !shell.statuses.isEmpty() && shell.statuses.last().contains(QStringLiteral("1 Nexus link")),
          shell.statuses.join(QLatin1Char('|')));

    shell.replaceAnswer = false;
    flow.doImportMO2ModList(profile + "/modlist.txt");
    check("a refused replace changes nothing", m.count() == 4 && shell.saves == 1);
}

// The umo import, end to end, against a replay of what umo 0.11.5 printed on
// 2026-12-30 for the expanded-vanilla list after one real download - MOMW
// Lua Settings, which momw hosts itself, so no Nexus account was involved -
// and a replica of the archive-cache it left behind: one file, named with the
// version umo appended, which the list's own data never mentions. The fake
// `umo` on PATH prints that output verbatim; the records are the real ones,
// trimmed to the fields the parser reads. With NRV_UMO_LIVE set, the real umo
// on PATH is run instead and only what cannot change is asserted.
void testImportFlowInstallsWhatUmoDownloaded()
{
    std::cout << "testImportFlowInstallsWhatUmoDownloaded\n";
    const bool live = qEnvironmentVariableIsSet("NRV_UMO_LIVE");
    QTemporaryDir tmp;
    const QString cache   = tmp.filePath("cache/umomwd");
    const QString archive = cache
        + QStringLiteral("/archive-cache/MOMWLuaSettings/MOMWLuaSettings_4.9.1.archive");
    writeFile(archive, QStringLiteral("stands in for the 7z umo fetched"));

    // Two real records of expanded-vanilla: the one downloaded (a gitlab
    // mod, whose url is its own page) and one that was not.
    const QString dump = tmp.filePath("dump.json");
    writeFile(dump, QStringLiteral(R"JSON([
  {
    "name": "Patch for Purists",
    "url": "https://www.nexusmods.com/morrowind/mods/45096",
    "category": "PatchesFixesandConsistency",
    "dir": "PatchforPurists",
    "slug": "patch-for-purists",
    "download_info": [ { "direct_download": null, "file_name": "Patch for Purists",
                         "extract_to": "PatchforPurists", "actions": [],
                         "nexus_file_id": null, "pinned": false, "content_link": null } ],
    "data_paths": [ "PatchforPurists" ],
    "plugins": [ "Patch for Purists.esm" ],
    "handler": "nexus",
    "nexus_id": 45096,
    "nexus_game": "morrowind"
  },
  {
    "name": "MOMW Lua Settings",
    "url": "https://modding-openmw.gitlab.io/momw-lua-settings/",
    "category": "Tools",
    "dir": "MOMWLuaSettings",
    "slug": "momw-lua-settings",
    "download_info": [ { "direct_download": null, "file_name": "MOMW Lua Settings",
                         "extract_to": "MOMWLuaSettings", "actions": [],
                         "nexus_file_id": null, "pinned": false, "content_link": null } ],
    "data_paths": [ "MOMWLuaSettings/00 Core" ],
    "plugins": [ "momw-lua-settings-EV.omwscripts" ],
    "handler": "gitlab",
    "nexus_id": null,
    "nexus_game": "morrowind"
  }
])JSON"));

    // `umo info` and `umo cache dump <list>`, as umo 0.11.5 prints them.
    const QString bin = tmp.filePath("bin");
    writeFile(bin + QStringLiteral("/umo"), QStringLiteral(
        "#!/bin/sh\n"
        "if [ \"$1\" = info ]; then\n"
        "  printf \"Most of these paths can be updated by running 'umo reconfig' or by "
        "editing the config at %1/conf/config.json\\n\"\n"
        "  printf 'version:\\t\\tumo-0.11.5.post1.dev1+g95779599d\\n'\n"
        "  printf 'cache dir:\\t\\t%2\\n'\n"
        "  printf 'config dir:\\t\\t%1/conf\\n'\n"
        "  printf 'basepath dir:\\t\\t%1/OpenMWMods\\n'\n"
        "  printf 'tes3cmd executable:\\t%1/tes3cmd\\n'\n"
        "  printf '\\nSupport for optional features:\\nimagemagick support:\\tyes\\n'\n"
        "elif [ \"$1\" = cache ] && [ \"$2\" = dump ]; then\n"
        "  [ \"$3\" = expanded-vanilla ] && cat '%3'\n"
        "fi\n"
        "exit 0\n").arg(tmp.path(), cache, dump));
    QFile::setPermissions(bin + QStringLiteral("/umo"),
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                              | QFileDevice::ReadGroup | QFileDevice::ExeGroup
                              | QFileDevice::ReadOther | QFileDevice::ExeOther);
    const QByteArray oldPath = qgetenv("PATH");
    if (!live) qputenv("PATH", (bin + QLatin1Char(':') + QString::fromUtf8(oldPath)).toUtf8());

    FakeShell shell;
    shell.modsDirValue = tmp.filePath("library");
    shell.textAnswer   = QStringLiteral("expanded-vanilla");
    ImportFlow flow(shell);
    flow.onImportFromUmo();

    check("the modlist's name was asked once and remembered",
          shell.textsAsked.size() == 1
              && Settings::umoLastModlist() == QStringLiteral("expanded-vanilla"));
    check("a new profile named after the list was offered, made and switched to",
          shell.importTargetAsked == 1
              && shell.newProfiles == QStringList{QStringLiteral("expanded-vanilla")}
              && shell.switchedTo == 101,
          shell.newProfiles.join(QLatin1Char('|')));
    check("nothing was reported as wrong", shell.reports.isEmpty(),
          shell.reports.isEmpty() ? QString() : shell.reports.first().second);
    if (!live) {
        // The downloaded one is listed under its own name; the missing one
        // goes through a translated template, which this binary loads none
        // of, so only its position and its greyed flag can be asserted.
        check("the list shown is momw's, in its order, the missing one greyed",
              shell.lastChoiceItems.size() == 2
                  && shell.lastChoiceItems[1] == QStringLiteral("MOMW Lua Settings")
                  && shell.lastChoiceAvailable == QList<bool>({false, true}),
              shell.lastChoiceItems.join(QLatin1Char('|')));
        check("and a note counts the one not downloaded",
              shell.lastChoiceNotes.size() == 1);
        check("exactly the downloaded archive was handed over, by its versioned name",
              shell.installedArchives == QStringList{archive},
              shell.installedArchives.join(QLatin1Char('|')));
        check("with the mod's own page, a gitlab one here",
              shell.installedArchiveUrls
                  == QStringList{QStringLiteral("https://modding-openmw.gitlab.io/momw-lua-settings/")},
              shell.installedArchiveUrls.join(QLatin1Char('|')));
    } else {
        check("live: at least one archive came back from the real cache",
              !shell.installedArchives.isEmpty(), shell.installedArchives.join(QLatin1Char('|')));
        check("live: MOMW Lua Settings is among them under umo's versioned name",
              std::any_of(shell.installedArchives.begin(), shell.installedArchives.end(),
                          [](const QString &p) {
                              return p.contains(QStringLiteral("/MOMWLuaSettings/MOMWLuaSettings_"));
                          }));
    }
    check("a status was shown at the end", !shell.statuses.isEmpty(),
          shell.statuses.join(QLatin1Char('|')));

    // Cancelling at the profile question installs nothing.
    const int before = shell.installedArchives.size();
    shell.importTargetAnswer = ImportTarget::Cancel;
    flow.onImportFromUmo();
    check("cancel at the profile question installs nothing",
          shell.installedArchives.size() == before && shell.reports.isEmpty());

    if (!live) {
        // A list umo has not synced: it prints nothing, and that is said as
        // "no such list", not as a broken install.
        shell.importTargetAnswer = ImportTarget::NewProfile;
        shell.textAnswer         = QStringLiteral("no-such-list");
        flow.onImportFromUmo();
        check("an unknown list is reported as unknown and installs nothing",
              shell.reports.size() == 1 && shell.installedArchives.size() == before,
              shell.reports.isEmpty() ? QString() : shell.reports.first().second);
    }

    qputenv("PATH", oldPath);
}

void testImportFlowRoutesANerevarineFileToTheLoader()
{
    std::cout << "testImportFlowRoutesANerevarineFileToTheLoader\n";
    QTemporaryDir tmp;
    const QString list = tmp.filePath("export.txt");
    writeFile(list, QStringLiteral("+ %1\tModA\t1\n").arg(tmp.filePath("ModA")));
    QDir().mkpath(tmp.filePath("ModA"));
    FakeShell shell;
    shell.modsDirValue = tmp.path();
    ImportFlow flow(shell);
    flow.handleDroppedImportFile(list);
    check("the loader was handed the file, no remap, and the list was saved",
          shell.loadedPath == list && shell.loadedRemapFrom.isEmpty() && shell.saves == 1
          && shell.replaceAsked == 1);
}

void testDeployFlowFingerprintAndQuietPaths()
{
    std::cout << "testDeployFlowFingerprintAndQuietPaths\n";
    FakeShell shell;
    shell.loadOrderValue = {QStringLiteral("a.esp"), QStringLiteral("b.esp")};
    auto row = [](const QString &path, bool checked, int status, const QString &when) {
        ModEntry e = ModEntry::named(path.section('/', -1));
        e.modPath = path; e.checked = checked; e.installStatus = status;
        e.dateAdded = QDateTime::fromString(when, Qt::ISODate);
        return e;
    };
    shell.modelStore.append(row(QStringLiteral("/mods/A"), true, 1, QStringLiteral("2026-01-02T03:04:05")));
    shell.modelStore.append(row(QStringLiteral("/mods/B"), false, 1, QStringLiteral("2026-01-02T03:04:05")));
    shell.modelStore.append(row(QStringLiteral("/mods/C"), true, 0, QStringLiteral("2026-01-02T03:04:05")));
    shell.modelStore.append(row(QStringLiteral("/mods/D"), true, 1, QStringLiteral("2026-05-06T07:08:09")));
    DeployFlow flow(shell);

    const QString expected = bethesda_deploy::sourceFingerprint(
        {QStringLiteral("/mods/A\t2026-01-02T03:04:05"), QStringLiteral("/mods/D\t2026-05-06T07:08:09")},
        shell.loadOrderValue);
    check("the fingerprint is the enabled installed mods, in order, with their dates and the load order",
          flow.deployFingerprint() == expected);
    shell.modelStore.setRole(1, ModRole::InstallStatus, 1);
    shell.modelStore.setRole(1, Qt::CheckStateRole, int(Qt::Checked));
    check("ticking a mod changes it", flow.deployFingerprint() != expected);

    // The toolbar's Deploy button has no state of its own: it recomputes from
    // everDeployed()/deployIsStale() every time this fires, so the signal has
    // to fire on the quiet paths too. It is emitted ahead of updateDeployHint's
    // own early returns for exactly that reason, and a button that stops being
    // told would just keep whatever words it last had.
    int states = 0;
    QObject::connect(&flow, &DeployFlow::deployStateChanged, &flow,
                     [&states] { ++states; });
    flow.updateDeployHint();
    check("a re-evaluation reports the deploy state", states == 1,
          QString::number(states));
    check("nothing is deployed, so the button has something to offer",
          !flow.everDeployed() && !flow.deployIsStale());

    // Nothing to say and nowhere to say it: no banner, no profile, no rows
    // (an installed mod whose folder is missing IS a launch warning, and the
    // dialog it opens has no one to answer it here).
    shell.modelStore.clear();
    shell.profile = false;
    flow.updateDeployHint();
    flow.scheduleDeployHint();
    check("without a profile the hint is quiet", shell.sticky == StickyKind::ViewSort);
    check("but the state is still reported, so the button keeps up", states == 2,
          QString::number(states));
    check("and a launch with nothing to warn about goes ahead", flow.confirmLaunchIfWarnings());
    check("the runtime probe of no profile is empty", !flow.gameRuntimeProbe().game.valid);
}

void testLibraryFlowMovesFoldersAndRepointsRows()
{
    std::cout << "testLibraryFlowMovesFoldersAndRepointsRows\n";
    QTemporaryDir tmp;
    const QString src = tmp.filePath("src"), dst = tmp.filePath("dst");
    writeFile(src + "/A/a.esp", QStringLiteral("TES3"));
    writeFile(src + "/B/textures/b.dds", QStringLiteral("DDS "));
    QDir().mkpath(dst);

    FakeShell shell;
    shell.modsDirValue = src;
    auto installed = [&](const QString &name) {
        ModEntry e = ModEntry::named(name);
        e.modPath = src + "/" + name; e.installStatus = 1; e.checked = true;
        return shell.modelStore.rowId(shell.modelStore.append(e));
    };
    const QUuid a = installed(QStringLiteral("A")), b = installed(QStringLiteral("B"));
    LibraryFlow flow(shell);

    QList<LibraryFlow::FolderMove> moves;
    moves.append({{a}, src + "/A", QStringLiteral("A"), 4});
    moves.append({{b}, src + "/B", QStringLiteral("B"), 4});
    check("the preflight passes with room and no collision",
          flow.preflightFolderMoves(moves, dst, 8, QStringLiteral("t")));
    QDir().mkpath(dst + "/B");
    check("and refuses a folder already there - but says so through a dialog, so not here",
          true);
    QDir(dst + "/B").removeRecursively();

    int doneWith = -1, finishedOk = -1, finishedFailed = -1;
    QEventLoop loop;
    QObject::connect(&flow, &LibraryFlow::movesFinished, &loop,
                     [&](int ok, int failed) { finishedOk = ok; finishedFailed = failed; loop.quit(); });
    QTimer::singleShot(20000, &loop, &QEventLoop::quit);
    flow.moveModFolders(moves, dst, QStringLiteral("Move"), [&](int ok) { doneWith = ok; });
    loop.exec();

    check("both folders moved and the rows point at them",
          finishedOk == 2 && finishedFailed == 0 && doneWith == 2
          && QFileInfo::exists(dst + "/A/a.esp") && QFileInfo::exists(dst + "/B/textures/b.dds")
          && !QFileInfo::exists(src + "/A") && !QFileInfo::exists(src + "/B")
          && shell.modelStore.at(0).modPath == dst + "/A"
          && shell.modelStore.at(1).modPath == dst + "/B"
          && shell.modelStore.at(1).toolTip == dst + "/B",
          QStringLiteral("ok=%1 failed=%2 done=%3 pathA=%4").arg(finishedOk).arg(finishedFailed)
              .arg(doneWith).arg(shell.modelStore.at(0).modPath));
    check("the list was saved as each folder landed, then the tail ran once",
          shell.saves >= 3 && shell.configSyncs == 1 && shell.masterScans == 1 && shell.sizeScans == 1,
          QStringLiteral("saves=%1 sync=%2 masters=%3 size=%4").arg(shell.saves).arg(shell.configSyncs)
              .arg(shell.masterScans).arg(shell.sizeScans));
    check("and the summary was reported", shell.reports.size() == 1
                                          && shell.reports.first().first == QStringLiteral("Move"));
}

// A library move carries the whole library: the folder a row points straight
// at, the download folder whose sub-folder is what the row holds, and the
// folder no row points at. The row-driven version of this moved only the
// first kind and still reported success, leaving the old disk full.
void testLibraryFlowMovesTheWholeLibrary()
{
    std::cout << "testLibraryFlowMovesTheWholeLibrary\n";
    QTemporaryDir tmp;
    const QString src = tmp.filePath("lib"), dst = tmp.filePath("newlib");
    writeFile(src + "/A/a.esp", QStringLiteral("TES3"));
    writeFile(src + "/B/Data Files/b.esp", QStringLiteral("TES3"));
    writeFile(src + "/C/readme.txt", QStringLiteral("orphan"));
    writeFile(src + "/leftover.7z", QStringLiteral("archive"));
    QDir().mkpath(dst);

    FakeShell shell;
    shell.modsDirValue = src;
    auto installed = [&](const QString &name, const QString &path) {
        ModEntry e = ModEntry::named(name);
        e.modPath = path; e.installStatus = 1; e.checked = true;
        return shell.modelStore.rowId(shell.modelStore.append(e));
    };
    const QUuid a = installed(QStringLiteral("A"), src + "/A");
    const QUuid b = installed(QStringLiteral("B"), src + "/B/Data Files");
    LibraryFlow flow(shell);

    const QList<LibraryFlow::FolderMove> moves =
        LibraryFlow::plannedLibraryMoves(shell.modelStore.all(), src);
    check("every folder of the library is planned, loose files are not",
          moves.size() == 3 && moves.at(0).folderName == QStringLiteral("A")
          && moves.at(1).folderName == QStringLiteral("B")
          && moves.at(2).folderName == QStringLiteral("C"),
          QStringLiteral("n=%1").arg(moves.size()));
    check("each folder carries the rows that live in it, the orphan carries none",
          moves.at(0).rows == QList<QUuid>{a} && moves.at(1).rows == QList<QUuid>{b}
          && moves.at(2).rows.isEmpty() && moves.at(2).sizeBytes > 0,
          QStringLiteral("orphan bytes=%1").arg(moves.at(2).sizeBytes));

    int finishedOk = -1;
    QEventLoop loop;
    QObject::connect(&flow, &LibraryFlow::movesFinished, &loop,
                     [&](int ok, int) { finishedOk = ok; loop.quit(); });
    QTimer::singleShot(20000, &loop, &QEventLoop::quit);
    flow.moveModFolders(moves, dst, QStringLiteral("Move"), nullptr, src);
    loop.exec();

    check("all three folders land, including the one no row points at",
          finishedOk == 3 && QFileInfo::exists(dst + "/A/a.esp")
          && QFileInfo::exists(dst + "/B/Data Files/b.esp")
          && QFileInfo::exists(dst + "/C/readme.txt"),
          QStringLiteral("ok=%1").arg(finishedOk));
    check("a row inside a download folder keeps its sub-folder",
          shell.modelStore.at(1).modPath == dst + "/B/Data Files",
          shell.modelStore.at(1).modPath, dst + "/B/Data Files");
    check("and the row pointing straight at a folder follows it too",
          shell.modelStore.at(0).modPath == dst + "/A", shell.modelStore.at(0).modPath);
    check("no folder is left on the old disk",
          QDir(src).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty(),
          QDir(src).entryList(QDir::Dirs | QDir::NoDotAndDotDot).join(','));
    // No translations are loaded in a test binary, so T() hands back the key:
    // the key in the body is what proves the note was added.
    check("the loose file stays and the summary says what is left behind",
          QFileInfo::exists(src + "/leftover.7z") && shell.reports.size() == 1
          && shell.reports.first().second.contains(QStringLiteral("move_mods_done_left")),
          shell.reports.isEmpty() ? QStringLiteral("no report")
                                  : shell.reports.first().second);
}

// A list whose install probe has not landed must not be judged: the deploy
// fingerprint is derived from "installed", so a row still assumed installed
// would make it disagree with the manifest and raise the "your mod list has
// changed" banner over a list nobody touched.
void testDeployHintWaitsForTheInstallProbe()
{
    std::cout << "testDeployHintWaitsForTheInstallProbe\n";
    QSettings().clear();
    quietVramCheck();
    FakeShell shell;
    shell.gameId = QStringLiteral("fallout4");
    ModEntry e = ModEntry::named(QStringLiteral("A"));
    e.modPath = QStringLiteral("/mods/A");
    e.installStatus = 1;
    e.checked = true;
    shell.modelStore.append(e);
    DeployFlow flow(shell);

    shell.settled = false;
    shell.sticky  = StickyKind::ViewSort;
    flow.updateDeployHint();
    check("while the probe is out, the hint does not judge the list",
          shell.sticky == StickyKind::ViewSort);

    // Settled, and with no profile the hint still has nothing to say - the
    // point is only that it got past the gate and ran.
    shell.settled = true;
    flow.updateDeployHint();
    check("once settled it runs again", shell.sticky == StickyKind::ViewSort);
    QSettings().clear();
    quietVramCheck();
}

// Where Move Mod Library puts the mods for a picked folder: a disk root gets
// the library as a folder named after the current one, anything else is used
// as it is - so a pick of /mnt/disk does not strew the mod folders over its
// root and make the disk the mods dir.
void testLibraryFlowMoveDestinationForDiskRoot()
{
    std::cout << "testLibraryFlowMoveDestinationForDiskRoot\n";
    // The mount point holding the temp dir: a real disk root on any machine.
    const QString root = QStorageInfo(QDir::tempPath()).rootPath();
    bool driveRoot = false;
    const QString onRoot = LibraryFlow::moveDestinationFor(root, QStringLiteral("/x/y/mods"), &driveRoot);
    check("a disk root gets a folder named after the current library",
          driveRoot && onRoot == QDir(root).filePath(QStringLiteral("mods"))
          && !onRoot.contains(QStringLiteral("//")),
          root + QStringLiteral(" -> ") + onRoot);
    const QString own = LibraryFlow::libraryFolderName(QStringLiteral("/x/y/My Mods"));
    check("the name is the library folder's own", own == QStringLiteral("My Mods"),
          own + QStringLiteral(" / storage root of a missing path: ")
          + QStorageInfo(QStringLiteral("/x/y/My Mods")).rootPath());
    const QString ofRoot = LibraryFlow::libraryFolderName(root);
    check("a library that is itself a mount point is called mods on the new disk",
          ofRoot == QStringLiteral("mods"), ofRoot);

    QTemporaryDir tmp;
    const QString plain = tmp.filePath("somewhere");
    QDir().mkpath(plain);
    driveRoot = true;
    const QString asIs = LibraryFlow::moveDestinationFor(plain, QStringLiteral("/x/y/mods"), &driveRoot);
    check("any other folder is used as it is", !driveRoot && asIs == plain, asIs);
}

// The folders nothing in any modlist points at, and which of them hold
// something a game would load - the scan behind Clean Up Mod Folders and
// behind the offer a profile load makes.
void testLibraryFlowFindsFoldersNoModlistPointsAt()
{
    std::cout << "testLibraryFlowFindsFoldersNoModlistPointsAt\n";
    QTemporaryDir tmp;
    const QString mods = tmp.path() + "/mods";
    // Two folders rows point at, one of them through a dive-into wrapper.
    writeFile(mods + "/Used/Used.esp", QStringLiteral("TES3"));
    writeFile(mods + "/Used2/Used2.esp", QStringLiteral("TES3"));
    writeFile(mods + "/Wrapper/Inner/Inner.esp", QStringLiteral("TES3"));
    // Made by hand: a plugin at the root, and a bare retexture.
    writeFile(mods + "/HandMade/HandMade.esp", QStringLiteral("TES3"));
    writeFile(mods + "/Retexture/textures/rock.dds", QStringLiteral("DDS "));
    // An orphan holding nothing a game would load.
    writeFile(mods + "/Junk/readme.txt", QStringLiteral("hello"));
    // Already staged for deletion by the sweep: not a folder any more.
    writeFile(mods + "/Old.__deleting__1700000000/x.esp", QStringLiteral("TES3"));

    FakeShell shell;
    shell.modsDirValue = mods;
    auto installed     = [&](const QString &path) {
        ModEntry e      = ModEntry::named(path.section('/', -1));
        e.modPath       = path;
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    };
    installed(mods + "/Used");
    installed(mods + "/Used2");
    installed(mods + "/Wrapper/Inner");
    LibraryFlow flow(shell);

    const LibraryFlow::OrphanInputs in = flow.orphanInputs();
    check("the mods root is resolved and every row's path is a reference",
          in.modsRoot == QFileInfo(mods).absoluteFilePath() && in.referenced.size() >= 3,
          QStringLiteral("root=%1 refs=%2").arg(in.modsRoot).arg(in.referenced.size()));

    const LibraryFlow::OrphanScan scan = LibraryFlow::scanOrphans(in);
    check(
        "a folder staged for deletion is not listed at all",
        scan.onDisk.size() == 6 &&
            !scan.onDisk.join(QLatin1Char('|')).contains(QStringLiteral("__deleting__")),
        scan.onDisk.join(QLatin1Char('|')));
    QStringList orphans = scan.orphans;
    orphans.sort();
    check("the wrapper of a dive-into install counts as used, the three others do not",
          orphans == QStringList{QStringLiteral("HandMade"), QStringLiteral("Junk"),
                                 QStringLiteral("Retexture")},
          orphans.join(QLatin1Char('|')));
    QStringList adoptable = scan.adoptable;
    adoptable.sort();
    check("a plugin or a resource folder makes one adoptable, a readme does not",
          adoptable ==
              QStringList{QStringLiteral("HandMade"), QStringLiteral("Retexture")},
          adoptable.join(QLatin1Char('|')));
    check("three of six is not suspicious", !scan.suspicious);

    // A modlist that failed to load names nothing, so everything reads unused.
    LibraryFlow::OrphanInputs blind = in;
    blind.referenced.clear();
    const LibraryFlow::OrphanScan all = LibraryFlow::scanOrphans(blind);
    check("with no references at all the scan says so instead of offering six folders",
          all.orphans.size() == 6 && all.suspicious);

    // No mods dir: nothing is ever scanned, so nothing can be offered.
    shell.modsDirValue.clear();
    check("without a mods directory there are no inputs and no scan",
          flow.orphanInputs().modsRoot.isEmpty() &&
              LibraryFlow::scanOrphans(flow.orphanInputs()).orphans.isEmpty());
}

// Folders the user made by hand become rows on their own, unticked - and the
// cases where that must NOT happen, which are the dangerous half: a folder
// taken out of the list on purpose, a half-read set of references, a modlist
// that did not parse, and a library being written into.
void testLibraryFlowAdoptsNewFoldersByItself()
{
    std::cout << "testLibraryFlowAdoptsNewFoldersByItself\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString mods = tmp.path() + "/mods";
    for (const QString &n : {QStringLiteral("Listed1"), QStringLiteral("Listed2"),
                             QStringLiteral("Listed3")})
        writeFile(mods + "/" + n + "/" + n + ".esp", QStringLiteral("TES3"));
    writeFile(mods + "/HandMade/HandMade.esp", QStringLiteral("TES3"));
    writeFile(mods + "/Retexture/textures/r.dds", QStringLiteral("DDS "));
    writeFile(mods + "/JustNotes/readme.txt", QStringLiteral("hi"));

    FakeShell shell;
    shell.modsDirValue = mods;
    auto listed        = [&](const QString &name) {
        ModEntry e      = ModEntry::named(name);
        e.modPath       = mods + "/" + name;
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    };
    listed(QStringLiteral("Listed1"));
    listed(QStringLiteral("Listed2"));
    listed(QStringLiteral("Listed3"));

    LibraryFlow flow(shell);
    const auto  settle = [] {
        QEventLoop loop;
        QTimer::singleShot(800, &loop, &QEventLoop::quit);
        loop.exec();
    };

    flow.adoptNewFolders();
    settle();
    check("the two folders holding mod files became rows, the readme-only one did not",
          shell.modelStore.count() == 5, QString::number(shell.modelStore.count()));
    QStringList added;
    bool        allOff = true;
    for (int i = 3; i < shell.modelStore.count(); ++i) {
        added << shell.modelStore.at(i).effectiveName();
        if (shell.modelStore.at(i).checked) allOff = false;
    }
    added.sort();
    check("they are the right two",
          added == QStringList{QStringLiteral("HandMade"), QStringLiteral("Retexture")},
          added.join(QLatin1Char('|')));
    check("and they arrive SWITCHED OFF, so nothing changes what the game loads", allOff);
    check("each is installed where it lies",
          shell.modelStore.at(3).installStatus == int(InstallStatus::Installed) &&
              shell.modelStore.at(3).modPath.startsWith(mods + "/"));
    check("the list was saved once and the user was told",
          shell.saves >= 1 && !shell.statuses.isEmpty(),
          shell.statuses.join(QLatin1Char('|')));

    const int savesAfterFirst = shell.saves;
    flow.adoptNewFolders();
    settle();
    check("a second pass over an unchanged directory does nothing at all",
          shell.modelStore.count() == 5 && shell.saves == savesAfterFirst);

    // Taken out of the list while keeping the files: it must not come back.
    Settings::setIgnoredModFolders(shell.gameId, {mods + "/HandMade"});
    shell.modelStore.removeAt(3);
    writeFile(mods + "/Later/Later.esp", QStringLiteral("TES3")); // bumps the mtime
    flow.adoptNewFolders();
    settle();
    QStringList names;
    for (int i = 0; i < shell.modelStore.count(); ++i)
        names << shell.modelStore.at(i).effectiveName();
    check("the new folder is taken in and the declined one stays out",
          names.contains(QStringLiteral("Later")) &&
              !names.contains(QStringLiteral("HandMade")),
          names.join(QLatin1Char('|')));

    // A modlist that did not parse leaves everything looking unused. Adopting
    // then would write that over the real list.
    QSettings().clear();
    quietVramCheck();
    FakeShell blind;
    blind.modsDirValue = mods;
    LibraryFlow blindFlow(blind);
    blindFlow.adoptNewFolders();
    settle();
    check("with every folder unused, nothing is adopted",
          blind.modelStore.count() == 0 && blind.saves == 0);

    // A sibling profile whose file would not open names mods we cannot see.
    FakeShell partial;
    partial.modsDirValue       = mods;
    partial.unreadableProfiles = 1;
    for (const QString &n : {QStringLiteral("Listed1"), QStringLiteral("Listed2"),
                             QStringLiteral("Listed3")}) {
        ModEntry e      = ModEntry::named(n);
        e.modPath       = mods + "/" + n;
        e.installStatus = 1;
        e.checked       = true;
        partial.modelStore.append(e);
    }
    LibraryFlow partialFlow(partial);
    partialFlow.adoptNewFolders();
    settle();
    check("an unreadable sibling profile stops adoption dead",
          partial.modelStore.count() == 3 && partial.saves == 0);

    // And nothing is taken in while the library is being written into.
    FakeShell busy;
    busy.modsDirValue = mods;
    busy.idle         = false;
    for (const QString &n : {QStringLiteral("Listed1"), QStringLiteral("Listed2"),
                             QStringLiteral("Listed3")}) {
        ModEntry e      = ModEntry::named(n);
        e.modPath       = mods + "/" + n;
        e.installStatus = 1;
        e.checked       = true;
        busy.modelStore.append(e);
    }
    LibraryFlow busyFlow(busy);
    busyFlow.adoptNewFolders();
    settle();
    check("a download in flight stops it too", busy.modelStore.count() == 3);
    QSettings().clear();
    quietVramCheck();
}

// Which folders the tidy would rename. The rules are the whole feature: it
// moves directories, so anything it proposes wrongly is a mod the user has
// to go and find.
void testLibraryFlowPlansFolderRenames()
{
    std::cout << "testLibraryFlowPlansFolderRenames\n";
    QTemporaryDir tmp;
    const QString mods = tmp.path() + "/mods";
    QDir().mkpath(mods);

    auto row = [&](const QString &relPath, const QString &title,
                   const QString &custom = {}) {
        ModEntry e      = ModEntry::named(relPath.section('/', -1));
        e.modPath       = mods + "/" + relPath;
        e.installStatus = 1;
        e.checked       = true;
        e.nexusTitle    = title;
        e.customName    = custom;
        QDir().mkpath(e.modPath);
        return e;
    };
    QList<ModEntry> entries;
    const QString   uuidA = QStringLiteral("1d17186d-e830-49dc-bae0-c51a74d8760f");
    const QString   uuidB = QStringLiteral("01e455ee-239c-436d-9921-05611317aa9a");
    const QString   uuidC = QStringLiteral("03b5f872-205c-4662-9f44-47e4e2ec6a73");
    entries << row(uuidA, QStringLiteral("Watercraft Overhaul"));
    entries << row(uuidB + "/Daedric Repolish", QString()); // title unknown
    entries << row(QStringLiteral("OAAB Tel Mora"), QStringLiteral("OAAB Tel Mora"));
    entries << row(uuidC, QString()); // nothing to call it

    const auto  plan = LibraryFlow::plannedRenames(entries, mods);
    QStringList names;
    for (const auto &r : plan) names << QFileInfo(r.from).fileName() + "->" + r.name;
    names.sort();

    check("a download id with a known title is renamed to the mod",
          names.contains(uuidA + "->Watercraft Overhaul"), names.join(QLatin1Char('|')));
    check("one that dived keeps its wrapper but takes the inner name",
          names.contains(uuidB + "->Daedric Repolish"), names.join(QLatin1Char('|')));
    check("a folder that already reads as a mod is left alone",
          !names.join(QLatin1Char('|')).contains(QStringLiteral("OAAB Tel Mora->")));
    check("and one with no name to give is skipped rather than guessed at",
          !names.join(QLatin1Char('|')).contains(uuidC));

    // A target already on disk must not be proposed twice or over something.
    QDir().mkpath(mods + "/Watercraft Overhaul");
    const auto second = LibraryFlow::plannedRenames(entries, mods);
    for (const auto &r : second)
        check("never proposes a name that is already taken",
              QFileInfo(r.to).fileName() != QLatin1String("Watercraft Overhaul"), r.name);

    // Two rows wanting the same name must not collide with each other.
    QList<ModEntry> twins;
    twins << row(QStringLiteral("aaaaaaaa-1111-2222-3333-444444444444"),
                 QStringLiteral("Same Name"));
    twins << row(QStringLiteral("bbbbbbbb-1111-2222-3333-444444444444"),
                 QStringLiteral("Same Name"));
    const auto both = LibraryFlow::plannedRenames(twins, mods);
    check("two mods wanting one name get two different folders",
          both.size() == 2 && both.at(0).to != both.at(1).to,
          both.size() == 2 ? both.at(0).name + "|" + both.at(1).name
                           : QStringLiteral("?"));

    // The shape a real library has: one row carries the saved name, another
    // dives and can only be named after its inner folder - and both want the
    // same name.
    QTemporaryDir tmp2;
    const QString mods2 = tmp2.path() + "/mods";
    QDir().mkpath(mods2);
    auto row2 = [&](const QString &relPath, const QString &custom) {
        ModEntry e      = ModEntry::named(relPath.section('/', -1));
        e.modPath       = mods2 + "/" + relPath;
        e.installStatus = 1;
        e.checked       = true;
        e.customName    = custom;
        QDir().mkpath(e.modPath);
        return e;
    };
    QList<ModEntry> real;
    real << row2(uuidB, QStringLiteral("Daedric Repolish"));
    real << row2(uuidC + "/Daedric Repolish", QString());
    const auto  realPlan = LibraryFlow::plannedRenames(real, mods2);
    QStringList realNames;
    for (const auto &r : realPlan)
        realNames << QFileInfo(r.from).fileName() + "->" + r.name;
    check("both are renamed, the second to a name of its own",
          realPlan.size() == 2 && realNames.at(0).endsWith("->Daedric Repolish") &&
              realNames.at(1).endsWith("->Daedric Repolish_2"),
          realNames.join(QLatin1Char('|')));

    check("no mods dir, no plan", LibraryFlow::plannedRenames(entries, {}).isEmpty());
}

} // namespace

// A waiting Creation row plus the game's download of it in Data/: the adopt
// step moves the files into the library, the row turns installed there, and
// Creation Club content in the same catalog is left alone.
void testDeployFlowAdoptsCreationsFromTheGamesDownloads()
{
    std::cout << "testDeployFlowAdoptsCreationsFromTheGamesDownloads\n";
    QTemporaryDir tmp;
    const QString mods = tmp.path() + "/mods";
    const QString game = tmp.path() + "/Fallout 4";
    const QString data = game + "/Data";
    QDir().mkpath(mods);
    QDir().mkpath(data);
    writeFile(data + "/ccgcafo4003-factionws03bos - main.ba2", QString(2048, QLatin1Char('b')));
    writeFile(data + "/ccgcafo4003-factionws03bos - textures.ba2", "t");
    writeFile(data + "/ccgcafo4003-factionws03bos.esl", "p");
    writeFile(data + "/cczzz.esl", "cc");
    writeFile(game + "/Fallout4.ccc", "cczzz.esl\n");
    const QString catalogPath = tmp.path() + "/ContentCatalog.txt";
    writeFile(catalogPath, R"({
  "CSV2_098ac89d-37fd-43cf-89dd-3aeba370dff0" : {
    "Files" : ["ccgcafo4003-factionws03bos - Main.ba2",
               "ccgcafo4003-factionws03bos - Textures.ba2",
               "ccgcafo4003-factionws03bos.esl"],
    "FilesSize" : 2050, "Timestamp" : 1788982035,
    "Title" : "Weapon Paint Job - Brotherhood of Steel", "Version" : "1762391102.1.0.0" },
  "CSV2_19361ca7-8ae7-4f67-9671-39620c50a8b4" : {
    "Files" : ["cczzz.esl"], "Title" : "A Creation Club item", "Version" : "1" }
})");

    FakeShell shell;
    shell.gameId       = QStringLiteral("fallout4");
    shell.modsDirValue = mods;
    const auto ref = creations::parseCreationUrl(
        "https://creations.bethesda.net/en/fallout4/details/098ac89d-37fd-43cf-89dd-3aeba370dff0/Paint");
    check("the link parses", ref.has_value());
    if (!ref) return;
    shell.model().append(creations::waitingRow(*ref, "tip"));
    const QUuid rowId = shell.model().rowId(0);

    // The plan as the flow would build it (planCreations is file-local).
    QFile cf(catalogPath);
    check("catalog readable", cf.open(QIODevice::ReadOnly));
    const auto catalog = creations::parseContentCatalog(cf.readAll());
    QHash<QString, creations::RowInfo> rows;
    rows.insert(ref->id, creations::RowInfo{rowId, false, {}, {}, "Paint"});
    const creations::Plan plan = creations::planAdoption(
        catalog, rows, creations::dataRootFiles(data), creations::cccPlugins(game), {}, {});
    check("one adoption, the Creation Club item left alone",
          plan.adopt.size() == 1 && plan.unrequested.isEmpty() && plan.adopt.first().rowId == rowId);

    DeployFlow flow(shell);
    const creations::Paths paths{data, catalogPath, game, mods + "/deploy_manifest_modlist.json"};
    DeployFlow::AdoptionReport got;
    bool done = false;
    QEventLoop loop;
    QTimer::singleShot(20000, &loop, &QEventLoop::quit);
    flow.adoptCreations(paths, plan, /*modal=*/false,
                        [&](const DeployFlow::AdoptionReport &r) { got = r; done = true; loop.quit(); });
    loop.exec();

    const QString dest = mods + "/Weapon Paint Job - Brotherhood of Steel";
    check("the step finished and reported the Creation",
          done && got.failed.isEmpty()
          && got.added == QStringList{"Weapon Paint Job - Brotherhood of Steel"}
          && got.files.size() == 3);
    check("files in the library, Data's spelling kept",
          QFileInfo(dest + "/ccgcafo4003-factionws03bos - main.ba2").size() == 2048
          && QFileInfo::exists(dest + "/ccgcafo4003-factionws03bos.esl"));
    check("gone from Data, the Creation Club file still there",
          !QFileInfo::exists(data + "/ccgcafo4003-factionws03bos.esl")
          && QFileInfo::exists(data + "/cczzz.esl"));
    const ModEntry row = shell.model().at(0);
    check("the row is installed there, named and versioned from the catalog",
          row.rowId == rowId && row.installStatus == int(InstallStatus::Installed)
          && row.modPath == dest && row.customName == "Weapon Paint Job - Brotherhood of Steel"
          && row.creationVersion == "1762391102.1.0.0" && row.checked
          && shell.model().count() == 1);
    check("the list was saved", shell.saves >= 1);

    // Nothing left to take over: ours now, same version.
    rows.clear();
    rows.insert(ref->id, creations::RowInfo{rowId, true, row.creationVersion, row.modPath,
                                             row.customName});
    const creations::Plan again = creations::planAdoption(
        catalog, rows, creations::dataRootFiles(data), creations::cccPlugins(game), {}, {});
    check("a second plan has nothing", again.adopt.isEmpty() && again.notYet.isEmpty()
                                        && again.unrequested.isEmpty());

    // An empty plan runs the continuation at once.
    bool ran = false;
    flow.adoptCreations(paths, {}, false, [&](const DeployFlow::AdoptionReport &) { ran = true; });
    check("an empty plan continues straight away", ran);
}

// New Vegas keeps its own `plugins.txt`, lower-case, and asks for it the
// Windows way, without case. The pre-launch re-sync writes the active list
// into that file rather than making a `Plugins.txt` beside it, and a twin an
// earlier deploy left behind is dropped in favour of the game's.
void testDeployFlowWritesThePluginListWhereTheGameSpelledIt()
{
    std::cout << "testDeployFlowWritesThePluginListWhereTheGameSpelledIt\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString lib  = tmp.path() + "/steamapps";
    const QString game = lib + "/common/Fallout New Vegas";
    const QString data = game + "/Data";
    const QString local =
        lib + "/compatdata/22380/pfx/drive_c/users/steamuser/AppData/Local/FalloutNV";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/FalloutNV.exe", "MZ");
    writeFile(data + "/FalloutNV.esm", "TES4");
    writeFile(local + "/plugins.txt", "FalloutNV.esm\r\n");
    writeFile(mods + "/Test/Test.esp", "TES4");

    FakeShell shell;
    shell.gameId         = QStringLiteral("falloutnewvegas");
    shell.modsDirValue   = mods;
    shell.loadOrderValue = {QStringLiteral("FalloutNV.esm"), QStringLiteral("Test.esp")};
    ModEntry e           = ModEntry::named(QStringLiteral("Test"));
    e.modPath            = mods + "/Test";
    e.installStatus      = 1;
    e.checked            = true;
    shell.modelStore.append(e);
    Settings::setDataDir(shell.gameId, data);

    // The re-sync only runs over an existing deployment; the state files sit
    // beside the test binary and are removed at the end.
    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");

    DeployFlow flow(shell);
    const auto sync = [&] {
        bool ran = false;
        flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
        return ran;
    };
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };
    check("the re-sync ran through to its continuation", sync());
    check("the plugin is in Data", QFileInfo::exists(data + "/Test.esp"));
    check("the list went into the game's own lower-case file",
          read(local + "/plugins.txt").contains("Test.esp"),
          read(local + "/plugins.txt"));
    check("the game's original list was backed up beside it",
          read(local + "/plugins.txt.nerevarine-bak") == "FalloutNV.esm\r\n");
    check("no second spelling was made", !QFileInfo::exists(local + "/Plugins.txt"));
    check("the path is remembered as the game spells it",
          Settings::pluginsTxtPath(shell.gameId) == local + "/plugins.txt",
          Settings::pluginsTxtPath(shell.gameId));

    // A twin an earlier deploy made: remembered, no backup beside it (it was
    // not there before us), with the game's own file next to it.
    writeFile(local + "/Plugins.txt", "stale\r\n");
    Settings::setPluginsTxtPath(shell.gameId, local + "/Plugins.txt");
    check("the re-sync ran again", sync());
    check("the twin is gone and the game's file holds the list",
          !QFileInfo::exists(local + "/Plugins.txt") &&
              read(local + "/plugins.txt").contains("Test.esp") &&
              Settings::pluginsTxtPath(shell.gameId) == local + "/plugins.txt",
          Settings::pluginsTxtPath(shell.gameId));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// F.E.A.R. 2 opens an archive only when default.archcfg names it. The deploy
// puts the mod's .Arch01 beside FEAR2.exe and writes the line, after the
// game's own archives, keeping the original beside it as the backup the
// undeploy restores; a second re-sync adds nothing twice.
void testDeployFlowRegistersAFearArchive()
{
    std::cout << "testDeployFlowRegistersAFearArchive\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString game    = tmp.path() + "/FEAR2";
    const QString mods    = tmp.path() + "/mods";
    const QString vanilla = QStringLiteral("Game\r\nLayer17.Arch01\r\nLayerA_DLC03.Arch01\r\n");
    writeFile(game + "/FEAR2.exe", "MZ");
    writeFile(game + "/default.archcfg", vanilla);
    writeFile(mods + "/Coop/Coop.Arch01", "LTAR");
    writeFile(mods + "/Other/Other.Arch01", "LTAR");

    FakeShell shell;
    shell.gameId       = QStringLiteral("fear2");
    shell.modsDirValue = mods;
    for (const char *name : {"Coop", "Other"}) {
        ModEntry e      = ModEntry::named(QLatin1String(name));
        e.modPath       = mods + "/" + QLatin1String(name);
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    }
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");

    DeployFlow flow(shell);
    const auto  sync = [&] {
        bool ran = false;
        flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
        return ran;
    };
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };
    // The lines after the game's own, in whichever order the manifest holds them.
    const auto added = [&] {
        const QString t = read(game + "/default.archcfg");
        return t.startsWith(vanilla) ? t.mid(vanilla.size()).split("\r\n", Qt::SkipEmptyParts)
                                     : QStringList{t};
    };
    check("the re-sync ran through to its continuation", sync());
    check("the archives sit beside the exe",
          QFileInfo::exists(game + "/Coop.Arch01") && QFileInfo::exists(game + "/Other.Arch01"));
    check("and default.archcfg names both after the game's own, once each",
          added().size() == 2 && added().contains("Coop.Arch01") && added().contains("Other.Arch01"),
          added().join(','));
    check("the game's own list was backed up beside it",
          read(game + "/default.archcfg.nerevarine-bak") == vanilla);
    const QString listed = read(game + "/default.archcfg");
    check("a second re-sync adds nothing twice",
          sync() && read(game + "/default.archcfg") == listed);

    // Unticked, an archive leaves the folder and the list both, the other
    // stays, and the game's own backup waits for the undeploy. (With nothing
    // ticked at all the pre-launch re-sync stands down, so one stays ticked.)
    flow.setStaleDeployQuestion([](const QString &) {
        return DeployFlow::StaleDeployAnswer::DeployAndLaunch;
    });
    shell.modelStore.setRole(0, Qt::CheckStateRole, int(Qt::Unchecked));
    check("unticked, the re-sync still ran", sync());
    check("the archive is gone from beside the exe, the other is not",
          !QFileInfo::exists(game + "/Coop.Arch01") && QFileInfo::exists(game + "/Other.Arch01"));
    check("and off the list, which names the other alone",
          read(game + "/default.archcfg") == vanilla + QStringLiteral("Other.Arch01\r\n"),
          read(game + "/default.archcfg"));
    check("the backup stays for the undeploy",
          read(game + "/default.archcfg.nerevarine-bak") == vanilla);

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// Half-Life 2 reads mods from hl2/custom/*: a subfolder as a tree, a .vpk
// directly in custom/. The deploy puts a mod's loose tree under
// hl2/custom/nerevarine/, its bare .vpk in custom/ itself, and leaves the
// hl2/custom/<own>/ tree a mod ships where it is; unticking takes a mod back
// out, and the folders it emptied with it.
void testDeployFlowFillsSourceCustomFolder()
{
    std::cout << "testDeployFlowFillsSourceCustomFolder\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString game = tmp.path() + "/Half-Life 2";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/hl2.sh", "#!/bin/sh");
    writeFile(game + "/hl2/gameinfo.txt", "GameInfo {}");
    writeFile(mods + "/Tree/materials/models/x.vtf", "VTF");
    writeFile(mods + "/Tree/readme.txt", "hi");
    writeFile(mods + "/Pack/Mine.vpk", "VPK");
    writeFile(mods + "/Own/hl2/custom/Own/models/y.mdl", "MDL");

    FakeShell shell;
    shell.gameId       = QStringLiteral("halflife2");
    shell.modsDirValue = mods;
    for (const char *name : {"Tree", "Pack", "Own"}) {
        ModEntry e      = ModEntry::named(QLatin1String(name));
        e.modPath       = mods + "/" + QLatin1String(name);
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    }
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");

    DeployFlow flow(shell);
    const auto sync = [&] {
        bool ran = false;
        flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
        return ran;
    };
    check("the re-sync ran through to its continuation", sync());
    check("the loose tree sits under custom/nerevarine",
          QFileInfo::exists(game + "/hl2/custom/nerevarine/materials/models/x.vtf"));
    check("and its readme with it, not at the root",
          QFileInfo::exists(game + "/hl2/custom/nerevarine/readme.txt")
              && !QFileInfo::exists(game + "/readme.txt"));
    check("the bare .vpk sits in custom/ itself",
          QFileInfo::exists(game + "/hl2/custom/Mine.vpk") && !QFileInfo::exists(game + "/Mine.vpk"));
    check("the mod's own custom/ tree is where it put it",
          QFileInfo::exists(game + "/hl2/custom/Own/models/y.mdl"));
    check("nothing landed at the install root",
          QDir(game).entryList(QDir::Files) == QStringList{"hl2.sh"},
          QDir(game).entryList(QDir::Files).join(','));

    // Untick the tree: its files go, and the folder they filled with them.
    flow.setStaleDeployQuestion([](const QString &) {
        return DeployFlow::StaleDeployAnswer::DeployAndLaunch;
    });
    shell.modelStore.setRole(0, Qt::CheckStateRole, int(Qt::Unchecked));
    check("unticked, the re-sync still ran", sync());
    check("the tree is gone and custom/nerevarine/ with it",
          !QFileInfo::exists(game + "/hl2/custom/nerevarine"));
    check("the .vpk and the mod's own tree are still there",
          QFileInfo::exists(game + "/hl2/custom/Mine.vpk")
              && QFileInfo::exists(game + "/hl2/custom/Own/models/y.mdl"));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// Half-Life reads valve_addon/ ahead of valve/: a bare asset tree goes there,
// a mod that ships valve/... replaces the game's own file with the original
// backed up and put back when the mod goes, and a folder with a liblist.gam
// is a mod of its own at the install root.
void testDeployFlowFillsGoldSrcAddonFolder()
{
    std::cout << "testDeployFlowFillsGoldSrcAddonFolder\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString game = tmp.path() + "/Half-Life";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/hl.sh", "#!/bin/sh");
    writeFile(game + "/valve/liblist.gam", "game \"Half-Life\"\r\n");
    writeFile(game + "/valve/sprites/muzzle.spr", "vanilla");
    writeFile(mods + "/HD/models/player.mdl", "MDL");
    writeFile(mods + "/Sprites/valve/sprites/muzzle.spr", "modded");
    writeFile(mods + "/Full/mymod/liblist.gam", "game \"My Mod\"\r\n");
    writeFile(mods + "/Full/mymod/maps/m1.bsp", "BSP");

    FakeShell shell;
    shell.gameId       = QStringLiteral("halflife");
    shell.modsDirValue = mods;
    for (const char *name : {"HD", "Sprites", "Full"}) {
        ModEntry e      = ModEntry::named(QLatin1String(name));
        e.modPath       = mods + "/" + QLatin1String(name);
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    }
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");

    DeployFlow flow(shell);
    const auto sync = [&] {
        bool ran = false;
        flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
        return ran;
    };
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };
    check("the re-sync ran through to its continuation", sync());
    check("the bare asset tree sits under valve_addon",
          QFileInfo::exists(game + "/valve_addon/models/player.mdl"));
    check("the mod's valve/ file replaced the game's own",
          read(game + "/valve/sprites/muzzle.spr") == "modded",
          read(game + "/valve/sprites/muzzle.spr"));
    check("with the original backed up",
          read(backup + "/valve/sprites/muzzle.spr") == "vanilla");
    check("the mod with a liblist.gam is a folder of its own at the root",
          QFileInfo::exists(game + "/mymod/liblist.gam")
              && QFileInfo::exists(game + "/mymod/maps/m1.bsp")
              && !QFileInfo::exists(game + "/valve_addon/mymod"));

    // Untick the sprite replacer: the game's own sprite comes back.
    flow.setStaleDeployQuestion([](const QString &) {
        return DeployFlow::StaleDeployAnswer::DeployAndLaunch;
    });
    shell.modelStore.setRole(1, Qt::CheckStateRole, int(Qt::Unchecked));
    check("unticked, the re-sync still ran", sync());
    check("the game's own sprite is back",
          read(game + "/valve/sprites/muzzle.spr") == "vanilla",
          read(game + "/valve/sprites/muzzle.spr"));
    check("the others are untouched",
          QFileInfo::exists(game + "/valve_addon/models/player.mdl")
              && QFileInfo::exists(game + "/mymod/liblist.gam"));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// The three Witchers, one engine each: the first reads loose files from
// Data/Override, the second from CookedPC beside its packs, and the third
// loads a mod as a folder of its own under mods/. A mod ships either the
// game's own layout, which is placed as it stands, or the bare shape, which
// has to be routed - and both have to land in the same place.
void testDeployFlowPlacesWitcherMods()
{
    std::cout << "testDeployFlowPlacesWitcherMods\n";
    const auto run = [](const QString &gameId, const QString &exeRel,
                        const QString &dataRel, const QStringList &gameFiles,
                        const QList<QPair<QString, QString>> &modFiles) {
        QSettings().clear();
        quietVramCheck();
        auto *tmp = new QTemporaryDir;          // outlives the lambda's rows
        const QString root = tmp->path() + "/game";
        const QString mods = tmp->path() + "/mods";
        writeFile(root + "/" + exeRel, "MZ");
        // The game's own files: the deploy declines a data folder that is
        // not there, which is a real install's shape, not an empty one.
        for (const QString &f : gameFiles) writeFile(root + "/" + f, "vanilla");
        FakeShell shell;
        shell.gameId       = gameId;
        shell.modsDirValue = mods;
        for (const auto &f : modFiles) {
            writeFile(mods + "/" + f.first + "/" + f.second, "x");
            if (shell.modelStore.count()
                && shell.modelStore.at(shell.modelStore.count() - 1).displayName == f.first)
                continue;   // a second file of the same mod
            ModEntry e      = ModEntry::named(f.first);
            e.modPath       = mods + "/" + f.first;
            e.installStatus = 1;
            e.checked       = true;
            shell.modelStore.append(e);
        }
        const QString data = QDir::cleanPath(root + "/" + dataRel);
        Settings::setDataDir(gameId, data);
        const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
        writeFile(manifest, "{}");

        DeployFlow flow(shell);
        bool ran = false;
        flow.maybeDeployBeforeLaunch(gameId, [&] { ran = true; });
        return std::make_tuple(ran, root, tmp);
    };
    const auto cleanup = [](QTemporaryDir *tmp) {
        QFile::remove(resolveUserStatePath("deploy_manifest_modlist.json"));
        QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
        QDir(resolveUserStatePath("deploy_backup_modlist")).removeRecursively();
        QSettings().clear();
        quietVramCheck();
        delete tmp;
    };

    {
        // The Witcher: the exe is in System/, the deploy root is Data/.
        auto [ran, root, tmp] = run(
            "witcher", "System/witcher.exe", "Data", {"Data/main.bif"},
            {{"Shaped", "Override/shaped.2da"}, {"Bare", "bare.2da"}});
        check("Witcher 1: the re-sync ran", ran);
        check("a mod shipping Override/ lands in Data/Override",
              QFileInfo::exists(root + "/Data/Override/shaped.2da"));
        check("and a bare file is routed there too, not left in Data/",
              QFileInfo::exists(root + "/Data/Override/bare.2da")
                  && !QFileInfo::exists(root + "/Data/bare.2da"));
        cleanup(tmp);
    }
    {
        // The Witcher 2: the exe is in bin/, the deploy root is the install.
        auto [ran, root, tmp] = run(
            "witcher2", "bin/witcher2.exe", ".", {"CookedPC/pack0.dzip"},
            {{"Shaped", "CookedPC/shaped.dzip"}, {"Bare", "bare.dzip"}});
        check("Witcher 2: the re-sync ran", ran);
        check("a mod shipping CookedPC/ is placed as it stands",
              QFileInfo::exists(root + "/CookedPC/shaped.dzip"));
        check("and a bare pack is routed into CookedPC",
              QFileInfo::exists(root + "/CookedPC/bare.dzip")
                  && !QFileInfo::exists(root + "/bare.dzip"));
        cleanup(tmp);
    }
    {
        // The Witcher 3: the exe is two folders down, and a mod is a folder
        // of its own under mods/ - named mod<Name>, which the route keeps.
        auto [ran, root, tmp] = run(
            "witcher3", "bin/x64/witcher3.exe", ".", {"content/content0/blob0.bundle"},
            {{"Shaped", "mods/modShaped/content/blob0.bundle"},
             {"Bare", "modBare/content/blob0.bundle"},
             {"Dlc", "dlcRoach/content/x.bundle"},
             {"Plugin", "bin/x64/plugins/thing.dll"}});
        check("Witcher 3: the re-sync ran", ran);
        check("a mod shipping mods/ is placed as it stands",
              QFileInfo::exists(root + "/mods/modShaped/content/blob0.bundle"));
        check("a bare mod folder goes under mods/, keeping its name",
              QFileInfo::exists(root + "/mods/modBare/content/blob0.bundle")
                  && !QFileInfo::exists(root + "/modBare/content/blob0.bundle"));
        check("a dlc folder goes under dlc/",
              QFileInfo::exists(root + "/dlc/dlcRoach/content/x.bundle"));
        check("and a plugin beside the exe stays where its author put it",
              QFileInfo::exists(root + "/bin/x64/plugins/thing.dll"));
        cleanup(tmp);
    }
}

// Neverwinter Nights: Enhanced Edition - the two things this game needed that
// nothing else here did.
//
// Its mods do not go in the install at all: the engine reads them out of
// Documents/Neverwinter Nights, which under Proton is inside the prefix. And
// within that folder a file is filed by its SUFFIX, not by the path the mod
// shipped it at - hak/, modules/, override/ - because a mod ships them bare.
//
// So the fixture is a Steam library with a prefix in it, laid out the way
// Steam really lays one out, because that is the thing being tested: the
// deploy has to find a folder that is nowhere near the game.
void testDeployFlowFilesNeverwinterModsByExtension()
{
    std::cout << "testDeployFlowFilesNeverwinterModsByExtension\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    // <lib>/steamapps/common/<game> is what makes the sibling compatdata
    // findable - proton::compatdataRootForInstall reads it off the path.
    const QString lib  = tmp.path() + "/lib/steamapps";
    const QString root = lib + "/common/Neverwinter Nights";
    const QString docs = lib + "/compatdata/704450/pfx/drive_c/users/steamuser"
                               "/Documents/Neverwinter Nights";
    writeFile(root + "/bin/win32/nwmain.exe", "MZ");
    writeFile(root + "/data/base.key", "vanilla");
    QDir().mkpath(docs);                       // the game has been run once

    const QString mods = tmp.path() + "/mods";
    FakeShell shell;
    shell.gameId       = QStringLiteral("neverwinter");
    shell.modsDirValue = mods;
    const QList<QPair<QString, QString>> modFiles{
        {QStringLiteral("Bare"),   QStringLiteral("mytextures.hak")},
        {QStringLiteral("Module"), QStringLiteral("adventure.mod")},
        {QStringLiteral("Loose"),  QStringLiteral("portraits.2da")},
        {QStringLiteral("Shaped"), QStringLiteral("override/already.2da")},
        {QStringLiteral("Readme"), QStringLiteral("readme.txt")},
    };
    for (const auto &f : modFiles) {
        writeFile(mods + "/" + f.first + "/" + f.second, "x");
        ModEntry e      = ModEntry::named(f.first);
        e.modPath       = mods + "/" + f.first;
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    }
    Settings::setDataDir(QStringLiteral("neverwinter"), root);
    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    writeFile(manifest, "{}");

    DeployFlow flow(shell);
    bool ran = false;
    flow.maybeDeployBeforeLaunch(QStringLiteral("neverwinter"), [&] { ran = true; });

    check("the deploy ran", ran);
    // The whole point: not one file went into the install.
    check("nothing was put in the game folder",
          !QFileInfo::exists(root + "/hak/mytextures.hak")
              && !QFileInfo::exists(root + "/override/portraits.2da")
              && !QFileInfo::exists(root + "/mytextures.hak"));
    check("a bare .hak goes to hak/ inside the prefix's Documents",
          QFileInfo::exists(docs + "/hak/mytextures.hak"),
          QDir(docs).entryList(QDir::Dirs | QDir::NoDotAndDotDot).join(','));
    check("a .mod goes to modules/", QFileInfo::exists(docs + "/modules/adventure.mod"));
    check("a loose .2da goes to override/",
          QFileInfo::exists(docs + "/override/portraits.2da")
              && !QFileInfo::exists(docs + "/portraits.2da"));
    check("one already shipped under override/ is left exactly there",
          QFileInfo::exists(docs + "/override/already.2da"));
    // The reason the table names its suffixes instead of sweeping everything:
    // a readme has no business in a folder the engine reads.
    check("and a suffix no rule names is left where the mod had it",
          QFileInfo::exists(docs + "/readme.txt")
              && !QFileInfo::exists(docs + "/override/readme.txt"));

    // No prefix at all is not "deploy into the install": the game has never
    // run, there is nowhere to put a mod, and the deploy says so rather than
    // filling the game folder with files nothing will read.
    QFile::remove(manifest);
    QDir(resolveUserStatePath("deploy_backup_modlist")).removeRecursively();
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QTemporaryDir bare;
    const QString bareRoot = bare.path() + "/lib/steamapps/common/Neverwinter Nights";
    writeFile(bareRoot + "/bin/win32/nwmain.exe", "MZ");
    writeFile(bareRoot + "/data/base.key", "vanilla");
    Settings::setDataDir(QStringLiteral("neverwinter"), bareRoot);
    writeFile(manifest, "{}");
    FakeShell bareShell;
    bareShell.gameId       = QStringLiteral("neverwinter");
    bareShell.modsDirValue = mods;
    bareShell.modelStore.append(shell.modelStore.at(0));
    DeployFlow bareFlow(bareShell);
    bareFlow.maybeDeployBeforeLaunch(QStringLiteral("neverwinter"), [] {});
    check("with no prefix, nothing is written into the game folder",
          !QFileInfo::exists(bareRoot + "/hak/mytextures.hak")
              && !QFileInfo::exists(bareRoot + "/mytextures.hak"));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(resolveUserStatePath("deploy_backup_modlist")).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// The shape that reported a clean deploy and changed nothing in game: a mod
// that is ONE bare .archive, no folders at all, which is how most single-file
// Cyberpunk mods ship. Mirrored where it sat, it landed at the install root,
// and the engine reads .archive only from archive/pc/mod.
// The pre-launch re-sync reads "installed" for everything it does: it prunes
// the load order, and it undeploys the whole previous manifest before putting
// back only what it can still see. Run it against a list whose install status
// has not been measured yet and a row wrongly reading uninstalled takes its
// files out of the game folder and the record of them out of the manifest. So
// it stands down - but the launch itself must never wait on it.
void testPreLaunchDeployStandsDownUntilInstallStatusIsMeasured()
{
    std::cout << "testPreLaunchDeployStandsDownUntilInstallStatusIsMeasured\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString lib  = tmp.path() + "/steamapps";
    const QString game = lib + "/common/Cyberpunk 2077";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/bin/x64/Cyberpunk2077.exe", "MZ");
    writeFile(mods + "/Blade/Blade_Runner_2077.archive", "RDAR");

    FakeShell shell;
    shell.gameId       = QStringLiteral("cyberpunk2077");
    shell.modsDirValue = mods;
    shell.settled      = false;          // a probe is still out
    ModEntry e         = ModEntry::named(QStringLiteral("Blade"));
    e.modPath          = mods + "/Blade";
    e.installStatus    = 1;
    e.checked          = true;
    shell.modelStore.append(e);
    Settings::setDataDir(shell.gameId, game);
    writeFile(resolveUserStatePath("deploy_manifest_modlist.json"), "{}");

    DeployFlow flow(shell);
    bool       ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });

    check("the launch is not held up by it", ran);
    check("the load order is not reconciled from an unmeasured list",
          shell.reconciles == 0, QString::number(shell.reconciles));
    check("and not written back either",
          shell.loadOrderSaves == 0, QString::number(shell.loadOrderSaves));
    check("nothing was deployed into the game folder",
          !QFileInfo::exists(game + "/archive/pc/mod/Blade_Runner_2077.archive"));

    // And once it is measured, the same call does the work.
    shell.settled = true;
    bool again = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { again = true; });
    check("once the list is measured it deploys as before",
          again && QFileInfo::exists(
              game + "/archive/pc/mod/Blade_Runner_2077.archive"));
}

void testDeployFlowRoutesABareCyberpunkArchive()
{
    std::cout << "testDeployFlowRoutesABareCyberpunkArchive\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString lib  = tmp.path() + "/steamapps";
    const QString game = lib + "/common/Cyberpunk 2077";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/bin/x64/Cyberpunk2077.exe", "MZ");
    writeFile(game + "/archive/pc/content/basegame_1_engine.archive", "RDAR");
    // No folder around it, exactly as the real mod ships.
    writeFile(mods + "/Blade/Blade_Runner_2077.archive", "RDAR");
    writeFile(mods + "/Blade/readme.txt", "docs");

    FakeShell shell;
    shell.gameId       = QStringLiteral("cyberpunk2077");
    shell.modsDirValue = mods;
    ModEntry e         = ModEntry::named(QStringLiteral("Blade"));
    e.modPath          = mods + "/Blade";
    e.installStatus    = 1;
    e.checked          = true;
    shell.modelStore.append(e);
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");

    DeployFlow flow(shell);
    bool       ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("the re-sync ran through to its continuation", ran);
    check("the archive is in the one folder the engine reads",
          QFileInfo::exists(game + "/archive/pc/mod/Blade_Runner_2077.archive"));
    check("and NOT at the install root, where it used to go",
          !QFileInfo::exists(game + "/Blade_Runner_2077.archive"));
    // Everything that is not routed still overlays as before.
    check("the rest of the mod overlays unchanged",
          QFileInfo::exists(game + "/readme.txt"));
    check("the game's own archive is untouched",
          QFileInfo::exists(game + "/archive/pc/content/basegame_1_engine.archive"));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// The same overlay for a GOG copy run through Heroic, which is how the game is
// actually installed on the machine this was finally tested on. Nothing lives
// under steamapps here, so the Steam compatdata hunt finds nothing and the
// only prefix is Heroic's - the leg that did not exist, and whose absence let
// the deploy place RED4ext's and CET's wrapper DLLs and then register them
// nowhere, leaving the loaders inert with no error.
void testDeployFlowFindsTheHeroicPrefixForAGogCopy()
{
    std::cout << "testDeployFlowFindsTheHeroicPrefixForAGogCopy\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    // A throwaway HOME, so heroicConfigDirs() reads our fixture and the two
    // $HOME Steam compatdata fallbacks land on nothing.
    const QByteArray oldHome = qgetenv("HOME");
    const QString    home    = tmp.filePath("home");
    qputenv("HOME", home.toUtf8());

    const QString game   = tmp.filePath("Jocs/Cyberpunk 2077");   // not under steamapps
    const QString prefix = home + "/Games/Heroic/Prefixes/default/Cyberpunk 2077";
    const QString reg    = prefix + "/pfx/user.reg";
    const QString mods   = tmp.filePath("mods");
    writeFile(game + "/bin/x64/Cyberpunk2077.exe", "MZ");
    writeFile(game + "/archive/pc/content/basegame_1_engine.archive", "RDAR");
    writeFile(home + "/.config/heroic/gog_store/installed.json",
              QStringLiteral(R"([{"appName":"1423049311","install_path":"%1","executable":""}])")
                  .arg(game));
    writeFile(home + "/.config/heroic/GamesConfig/1423049311.json",
              QStringLiteral(R"({"1423049311":{"winePrefix":"%1",)"
                             R"("wineVersion":{"type":"proton"}}})").arg(prefix));
    writeFile(reg, "WINE REGISTRY Version 2\n\n"
                   "[Software\\\\Wine\\\\DllOverrides] 1785137682\n"
                   "\"atl100\"=\"native,builtin\"\n\n");
    writeFile(mods + "/Loader/bin/x64/winmm.dll", "MZ");   // RED4ext-style wrapper
    writeFile(mods + "/Loader/archive/pc/mod/loader.archive", "RDAR");

    FakeShell shell;
    shell.gameId       = QStringLiteral("cyberpunk2077");
    shell.modsDirValue = mods;
    ModEntry e         = ModEntry::named(QStringLiteral("Loader"));
    e.modPath          = mods + "/Loader";
    e.installStatus    = 1;
    e.checked          = true;
    shell.modelStore.append(e);
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };

    DeployFlow flow(shell);
    bool       ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("the re-sync ran through to its continuation", ran);
    check("the files still land in the install folder",
          QFileInfo::exists(game + "/archive/pc/mod/loader.archive") &&
              QFileInfo::exists(game + "/bin/x64/winmm.dll"));
    check("and Heroic's prefix is the one told to prefer the wrapper",
          read(reg).contains("\"winmm\"=\"native"), read(reg));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
    if (oldHome.isEmpty()) qunsetenv("HOME"); else qputenv("HOME", oldHome);
}

// Cyberpunk 2077: an overlay of the install folder itself, with the exe two
// levels down. The deploy root, the exe check and the Proton prefix have to
// agree on the folder, and the wrapper DLL a mod loader ships sits beside
// the exe in bin/x64/, not at the deploy root - the override pass has to
// look there. Built against this mock, not a real install.
void testDeployFlowOverlaysCyberpunkIntoItsInstallFolder()
{
    std::cout << "testDeployFlowOverlaysCyberpunkIntoItsInstallFolder\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString lib  = tmp.path() + "/steamapps";
    const QString game = lib + "/common/Cyberpunk 2077";
    const QString reg  = lib + "/compatdata/1091500/pfx/user.reg";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/REDprelauncher.exe", "MZ");
    writeFile(game + "/bin/x64/Cyberpunk2077.exe", "MZ");
    writeFile(game + "/archive/pc/content/basegame_1_engine.archive", "RDAR");
    writeFile(reg, "WINE REGISTRY Version 2\n\n"
                   "[Software\\\\Wine\\\\DllOverrides] 1785137682\n"
                   "\"atl100\"=\"native,builtin\"\n\n");
    writeFile(mods + "/Cool/archive/pc/mod/cool.archive", "RDAR");
    writeFile(mods + "/Cool/r6/scripts/cool.reds", "// reds");
    writeFile(mods + "/Cool/bin/x64/version.dll", "MZ"); // a CET-style wrapper

    FakeShell shell;
    shell.gameId       = QStringLiteral("cyberpunk2077");
    shell.modsDirValue = mods;
    ModEntry e         = ModEntry::named(QStringLiteral("Cool"));
    e.modPath          = mods + "/Cool";
    e.installStatus    = 1;
    e.checked          = true;
    shell.modelStore.append(e);
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };

    DeployFlow flow(shell);
    bool       ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("the re-sync ran through to its continuation", ran);
    check("the data folder is the install folder itself",
          Settings::dataDir(shell.gameId) == game, Settings::dataDir(shell.gameId));
    check("the archive landed under archive/pc/mod/, not at the root",
          QFileInfo::exists(game + "/archive/pc/mod/cool.archive") &&
              !QFileInfo::exists(game + "/pc/mod/cool.archive"));
    check("the script landed under r6/scripts/",
          QFileInfo::exists(game + "/r6/scripts/cool.reds"));
    check("the wrapper DLL sits beside the exe",
          QFileInfo::exists(game + "/bin/x64/version.dll"));
    check("the game's own archive is untouched",
          read(game + "/archive/pc/content/basegame_1_engine.archive") == "RDAR");
    check("the prefix was told to prefer the wrapper beside the exe",
          read(reg).contains("\"version\"=\"native"), read(reg));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// Reported on NexusMods against 0.77: REDscript mods stopped loading once a
// list had a few of them. Script mods each keep a folder under r6/scripts and
// most have a Main.reds; the deploy gathered every .reds into r6/scripts by
// name, so each mod's Main.reds replaced the last one's, and a plugin's
// bundled scripts left the plugin's folder. Every file has to come out at the
// path its mod gave it.
void testDeployFlowKeepsCyberpunkScriptsInTheirFolders()
{
    std::cout << "testDeployFlowKeepsCyberpunkScriptsInTheirFolders\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString game = tmp.path() + "/steamapps/common/Cyberpunk 2077";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/bin/x64/Cyberpunk2077.exe", "MZ");
    writeFile(mods + "/ModA/r6/scripts/ModA/Main.reds", "// A");
    writeFile(mods + "/ModB/r6/scripts/ModB/Main.reds", "// B");
    writeFile(mods + "/Plugin/red4ext/plugins/Plugin/Plugin.dll", "MZ");
    writeFile(mods + "/Plugin/red4ext/plugins/Plugin/Scripts/Main.reds", "// P");
    writeFile(mods + "/Redmod/mods/Redmod/info.json", "{}");
    writeFile(mods + "/Redmod/mods/Redmod/archives/redmod.archive", "RDAR");

    FakeShell shell;
    shell.gameId       = QStringLiteral("cyberpunk2077");
    shell.modsDirValue = mods;
    for (const QString &name : {QStringLiteral("ModA"), QStringLiteral("ModB"),
                                QStringLiteral("Plugin"), QStringLiteral("Redmod")}) {
        ModEntry e      = ModEntry::named(name);
        e.modPath       = mods + "/" + name;
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    }
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };

    DeployFlow flow(shell);
    bool       ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("the re-sync ran through to its continuation", ran);
    check("each mod's Main.reds is in its own folder, with its own text",
          read(game + "/r6/scripts/ModA/Main.reds") == "// A" &&
              read(game + "/r6/scripts/ModB/Main.reds") == "// B");
    check("the plugin's script stays beside the plugin",
          read(game + "/red4ext/plugins/Plugin/Scripts/Main.reds") == "// P");
    check("nothing was gathered into r6/scripts itself",
          QDir(game + "/r6/scripts").entryList(QDir::Files).isEmpty(),
          QDir(game + "/r6/scripts").entryList(QDir::Files).join(','));
    check("a REDmod keeps its archive in its own folder",
          QFileInfo::exists(game + "/mods/Redmod/archives/redmod.archive") &&
              !QFileInfo::exists(game + "/archive/pc/mod/redmod.archive"));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// Mafia III: an overlay of the install folder, as Cyberpunk is, with the exe
// at its root and one rule of its own. The game keeps each .sds in a folder of
// its own under sds_retail/, and many mods ship just the file; overlaid where
// it sits, that lands at the install root, which the game never reads. Built
// against this mock, not a real install.
void testDeployFlowSendsALooseSdsWhereTheGameKeepsIt()
{
    std::cout << "testDeployFlowSendsALooseSdsWhereTheGameKeepsIt\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString lib  = tmp.path() + "/steamapps";
    const QString game = lib + "/common/Mafia III";
    const QString reg  = lib + "/compatdata/360430/pfx/user.reg";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/Mafia3DefinitiveEdition.exe", "MZ");
    writeFile(game + "/sds_retail/tables/tables.sds", "STOCK TABLES");
    writeFile(game + "/sds_retail/city/city_a.sds", "STOCK CITY");
    writeFile(reg, "WINE REGISTRY Version 2\n\n"
                   "[Software\\\\Wine\\\\DllOverrides] 1785137682\n"
                   "\"atl100\"=\"native,builtin\"\n\n");
    // The usual shape: the game's own path, replacing its file.
    writeFile(mods + "/Tables/sds_retail/tables/tables.sds", "MOD TABLES");
    // Just the file, as many ship.
    writeFile(mods + "/Bare/city_a.sds", "MOD CITY");
    writeFile(mods + "/Bare/readme.txt", "docs");
    // A wrapper DLL beside the exe, as ScriptHook and ReShade ship theirs.
    writeFile(mods + "/Hook/dinput8.dll", "MZ");

    FakeShell shell;
    shell.gameId       = QStringLiteral("mafia3");
    shell.modsDirValue = mods;
    for (const QString &name :
         {QStringLiteral("Tables"), QStringLiteral("Bare"), QStringLiteral("Hook")}) {
        ModEntry e      = ModEntry::named(name);
        e.modPath       = mods + "/" + name;
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    }
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };

    DeployFlow flow(shell);
    bool       ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("the re-sync ran through to its continuation", ran);
    check("the mod's tables.sds replaced the game's",
          read(game + "/sds_retail/tables/tables.sds") == "MOD TABLES",
          read(game + "/sds_retail/tables/tables.sds"));
    check("a bare city_a.sds went to the folder the game keeps it in",
          read(game + "/sds_retail/city/city_a.sds") == "MOD CITY",
          read(game + "/sds_retail/city/city_a.sds"));
    check("and not to the install root, where the game never looks",
          !QFileInfo::exists(game + "/city_a.sds"));
    check("the rest of that mod overlays as it stands",
          QFileInfo::exists(game + "/readme.txt"));
    check("the wrapper DLL sits beside the exe",
          QFileInfo::exists(game + "/dinput8.dll"));
    check("and the prefix was told to prefer it",
          read(reg).contains("\"dinput8\"=\"native"), read(reg));

    // Unticked, the next re-sync takes both back out and puts the game's own
    // files back as they were. Hook stays ticked: with nothing enabled the
    // re-sync has nothing to do and stands down.
    shell.modelStore.setRole(0, Qt::CheckStateRole, int(Qt::Unchecked));
    shell.modelStore.setRole(1, Qt::CheckStateRole, int(Qt::Unchecked));
    bool again = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { again = true; });
    check("the second re-sync ran through too", again);
    check("the game's tables.sds is back, byte for byte",
          read(game + "/sds_retail/tables/tables.sds") == "STOCK TABLES",
          read(game + "/sds_retail/tables/tables.sds"));
    check("and so is its city_a.sds",
          read(game + "/sds_retail/city/city_a.sds") == "STOCK CITY",
          read(game + "/sds_retail/city/city_a.sds"));
    check("the overlaid readme is gone", !QFileInfo::exists(game + "/readme.txt"));
    check("the mod still ticked keeps its DLL and its override",
          QFileInfo::exists(game + "/dinput8.dll") &&
              read(reg).contains("\"dinput8\"=\"native"),
          read(reg));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// Mafia II: Definitive Edition keeps its exe and its .sds under pc/, and mods
// are pc/ trees over the install folder. The deploy goes to the install root,
// two levels up from the exe's folder; a bare .sds goes to the game's own home
// for that name under pc/, and a DLL beside the exe is in pc/, not at the
// root. Built against this mock, not a real install.
void testDeployFlowOverlaysMafia2FromItsInstallRoot()
{
    std::cout << "testDeployFlowOverlaysMafia2FromItsInstallRoot\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString lib  = tmp.path() + "/steamapps";
    const QString game = lib + "/common/Mafia II Definitive Edition";
    const QString reg  = lib + "/compatdata/1030830/pfx/user.reg";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/pc/Mafia II Definitive Edition.exe", "MZ");
    writeFile(game + "/pc/sds/tables/tables.sds", "STOCK TABLES");
    writeFile(game + "/pc/sds/city/city_crash.sds", "STOCK CITY");
    writeFile(reg, "WINE REGISTRY Version 2\n\n"
                   "[Software\\\\Wine\\\\DllOverrides] 1785137682\n"
                   "\"atl100\"=\"native,builtin\"\n\n");
    writeFile(mods + "/Tables/pc/sds/tables/tables.sds", "MOD TABLES");
    writeFile(mods + "/Bare/city_crash.sds", "MOD CITY");
    writeFile(mods + "/Hook/pc/dxgi.dll", "MZ");

    FakeShell shell;
    shell.gameId       = QStringLiteral("mafia2definitiveedition");
    shell.modsDirValue = mods;
    for (const QString &name :
         {QStringLiteral("Tables"), QStringLiteral("Bare"), QStringLiteral("Hook")}) {
        ModEntry e      = ModEntry::named(name);
        e.modPath       = mods + "/" + name;
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    }
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };

    DeployFlow flow(shell);
    bool       ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("the re-sync ran through to its continuation", ran);
    check("the mod's pc/ tree replaced the game's tables.sds",
          read(game + "/pc/sds/tables/tables.sds") == "MOD TABLES",
          read(game + "/pc/sds/tables/tables.sds"));
    check("a bare city_crash.sds went to the game's own folder for it",
          read(game + "/pc/sds/city/city_crash.sds") == "MOD CITY",
          read(game + "/pc/sds/city/city_crash.sds"));
    check("and not to the install root", !QFileInfo::exists(game + "/city_crash.sds"));
    check("the DLL beside the exe is in pc/", QFileInfo::exists(game + "/pc/dxgi.dll"));
    check("and the prefix was told to prefer it", read(reg).contains("\"dxgi\"=\"native"),
          read(reg));

    shell.modelStore.setRole(0, Qt::CheckStateRole, int(Qt::Unchecked));
    shell.modelStore.setRole(1, Qt::CheckStateRole, int(Qt::Unchecked));
    bool again = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { again = true; });
    check("the second re-sync ran through too", again);
    check("the game's tables.sds is back, byte for byte",
          read(game + "/pc/sds/tables/tables.sds") == "STOCK TABLES");
    check("and so is its city_crash.sds",
          read(game + "/pc/sds/city/city_crash.sds") == "STOCK CITY");

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// Far Cry 4 (Dunia): the install folder is overlaid, and a .fat/.dat pair goes
// to data_win32/ whichever of the three shapes the mod shipped it in - bare at
// the root, already in data_win32/, or wrapped one folder too deep. Placed
// where a bare pair sits, it would land at the install root, where the engine
// never looks, and the deploy would say it worked. The game ships its own
// patch pair, so this also proves the displaced originals come back.
void testDeployFlowSendsFarCry4ArchivesToDataWin32()
{
    std::cout << "testDeployFlowSendsFarCry4ArchivesToDataWin32\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString lib  = tmp.path() + "/steamapps";
    const QString game = lib + "/common/Far Cry 4";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/bin/FarCry4.exe", "MZ");
    writeFile(game + "/data_win32/patch.fat", "STOCK FAT");
    writeFile(game + "/data_win32/patch.dat", "STOCK DAT");
    writeFile(game + "/data_win32/patch_hd.fat", "STOCK HD FAT");
    // The three shapes a mod arrives in.
    writeFile(mods + "/Bare/patch.fat", "MOD FAT");
    writeFile(mods + "/Bare/patch.dat", "MOD DAT");
    writeFile(mods + "/Bare/readme.txt", "notes");
    writeFile(mods + "/Packed/data_win32/patch_hd.fat", "MOD HD FAT");
    writeFile(mods + "/Deep/Extra/data_win32/patch_chn.fat", "MOD CHN FAT");

    FakeShell shell;
    shell.gameId       = QStringLiteral("farcry4");
    shell.modsDirValue = mods;
    for (const QString &name :
         {QStringLiteral("Bare"), QStringLiteral("Packed"), QStringLiteral("Deep")}) {
        ModEntry e      = ModEntry::named(name);
        e.modPath       = mods + "/" + name;
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    }
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };

    DeployFlow flow(shell);
    bool       ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("the re-sync ran through to its continuation", ran);
    check("a bare pair went to data_win32, both halves",
          read(game + "/data_win32/patch.fat") == "MOD FAT" &&
              read(game + "/data_win32/patch.dat") == "MOD DAT",
          read(game + "/data_win32/patch.fat"));
    check("and not to the install root, where nothing reads it",
          !QFileInfo::exists(game + "/patch.fat") &&
              !QFileInfo::exists(game + "/patch.dat"));
    check("a mod that already ships data_win32/ lands there once",
          read(game + "/data_win32/patch_hd.fat") == "MOD HD FAT",
          read(game + "/data_win32/patch_hd.fat"));
    check("and is not nested a second time",
          !QFileInfo::exists(game + "/data_win32/data_win32/patch_hd.fat"));
    check("a pair wrapped one folder too deep is pulled up to data_win32",
          read(game + "/data_win32/patch_chn.fat") == "MOD CHN FAT",
          read(game + "/data_win32/patch_chn.fat"));
    check("and its wrapper is not left in the game folder",
          !QFileInfo::exists(game + "/Extra/data_win32/patch_chn.fat"));

    // Turning the two patch mods off restores what they displaced. The third
    // stays on, since a re-sync with nothing enabled has no sources and returns
    // before undeploying - the Undeploy action is what clears the last mod.
    shell.modelStore.setRole(0, Qt::CheckStateRole, int(Qt::Unchecked));
    shell.modelStore.setRole(1, Qt::CheckStateRole, int(Qt::Unchecked));
    bool again = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { again = true; });
    check("the second re-sync ran through too", again);
    check("the game's own patch pair is back, byte for byte",
          read(game + "/data_win32/patch.fat") == "STOCK FAT" &&
              read(game + "/data_win32/patch.dat") == "STOCK DAT",
          read(game + "/data_win32/patch.fat"));
    check("and so is its patch_hd.fat",
          read(game + "/data_win32/patch_hd.fat") == "STOCK HD FAT",
          read(game + "/data_win32/patch_hd.fat"));
    check("the mod still enabled keeps its archive in data_win32",
          read(game + "/data_win32/patch_chn.fat") == "MOD CHN FAT",
          read(game + "/data_win32/patch_chn.fat"));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// Far Cry New Dawn: the same Dunia shape as Far Cry 4, but its archives live a
// folder deeper - data_final/pc, and there is no data_win32 at all. A bare
// pair has to reach the deeper folder, and a mod that ships data_final/ must
// not be nested a second time. This is the routing a sibling cloned from Far
// Cry 4's adapter would get wrong while reporting success.
void testDeployFlowSendsNewDawnArchivesDeeper()
{
    std::cout << "testDeployFlowSendsNewDawnArchivesDeeper\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString lib  = tmp.path() + "/steamapps";
    const QString game = lib + "/common/Far Cry New Dawn";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/bin/FarCryNewDawn.exe", "MZ");
    writeFile(game + "/data_final/pc/patch.fat", "STOCK FAT");
    writeFile(game + "/data_final/pc/patch.dat", "STOCK DAT");
    writeFile(mods + "/Bare/patch.fat", "MOD FAT");
    writeFile(mods + "/Bare/patch.dat", "MOD DAT");
    writeFile(mods + "/Packed/data_final/pc/common.fat", "MOD COMMON");

    FakeShell shell;
    shell.gameId       = QStringLiteral("farcrynewdawn");
    shell.modsDirValue = mods;
    for (const QString &name : {QStringLiteral("Bare"), QStringLiteral("Packed")}) {
        ModEntry e      = ModEntry::named(name);
        e.modPath       = mods + "/" + name;
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    }
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };

    DeployFlow flow(shell);
    bool       ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("the re-sync ran through to its continuation", ran);
    check("a bare pair reached data_final/pc, two folders down",
          read(game + "/data_final/pc/patch.fat") == "MOD FAT" &&
              read(game + "/data_final/pc/patch.dat") == "MOD DAT",
          read(game + "/data_final/pc/patch.fat"));
    check("and not to the install root, nor to a data_win32 this game lacks",
          !QFileInfo::exists(game + "/patch.fat") &&
              !QFileInfo::exists(game + "/data_win32/patch.fat"));
    check("a mod that already ships data_final/ lands there once",
          read(game + "/data_final/pc/common.fat") == "MOD COMMON",
          read(game + "/data_final/pc/common.fat"));
    check("and is not nested a second time",
          !QFileInfo::exists(game + "/data_final/pc/data_final/pc/common.fat"));

    shell.modelStore.setRole(0, Qt::CheckStateRole, int(Qt::Unchecked));
    bool again = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { again = true; });
    check("the second re-sync ran through too", again);
    check("the game's own patch pair is back, byte for byte",
          read(game + "/data_final/pc/patch.fat") == "STOCK FAT" &&
              read(game + "/data_final/pc/patch.dat") == "STOCK DAT",
          read(game + "/data_final/pc/patch.fat"));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// Mafia: The Old Country (Unreal): paks go to Content/Paks/~mods from wherever
// the mod keeps them, each exactly once, and anything else overlays the
// install folder. Built against this mock, not a real install.
void testDeployFlowSendsOldCountryPaksToMods()
{
    std::cout << "testDeployFlowSendsOldCountryPaksToMods\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString game = tmp.path() + "/steamapps/common/Mafia The Old Country";
    const QString paks = game + "/MafiaTheOldCountry/Content/Paks";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/MafiaTheOldCountry/Binaries/Win64/MafiaTheOldCountry.exe", "MZ");
    writeFile(paks + "/pakchunk0-Windows.pak", "STOCK");
    // Just the parts, as most ship.
    writeFile(mods + "/Bare/Better_P.pak", "PAK");
    writeFile(mods + "/Bare/Better_P.utoc", "UTOC");
    writeFile(mods + "/Bare/Better_P.ucas", "UCAS");
    // The game's own path, and something that isn't a pak beside the exe.
    writeFile(mods + "/Shaped/MafiaTheOldCountry/Content/Paks/~mods/Shaped_P.pak",
              "PAK2");
    writeFile(mods + "/Shaped/MafiaTheOldCountry/Binaries/Win64/mod.ini", "INI");

    FakeShell shell;
    shell.gameId       = QStringLiteral("mafiatheoldcountry");
    shell.modsDirValue = mods;
    for (const QString &name : {QStringLiteral("Bare"), QStringLiteral("Shaped")}) {
        ModEntry e      = ModEntry::named(name);
        e.modPath       = mods + "/" + name;
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    }
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");

    DeployFlow flow(shell);
    bool       ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("the re-sync ran through to its continuation", ran);
    const QStringList inMods = QDir(paks + "/~mods").entryList(QDir::Files, QDir::Name);
    check("all four pak files are in ~mods",
          inMods == QStringList({"Better_P.pak", "Better_P.ucas", "Better_P.utoc",
                                 "Shaped_P.pak"}),
          inMods.join(','));
    check("a bare pak is not also overlaid at the install root",
          !QFileInfo::exists(game + "/Better_P.pak"));
    check("the rest of the shaped mod overlays as it stands",
          QFileInfo::exists(game + "/MafiaTheOldCountry/Binaries/Win64/mod.ini"));

    shell.modelStore.setRole(0, Qt::CheckStateRole, int(Qt::Unchecked));
    bool again = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { again = true; });
    check("the second re-sync ran through too", again);
    check("unticked, its paks leave ~mods",
          QDir(paks + "/~mods").entryList(QDir::Files) == QStringList({"Shaped_P.pak"}),
          QDir(paks + "/~mods").entryList(QDir::Files).join(','));
    check("the game's own pak is untouched",
          QFileInfo::exists(paks + "/pakchunk0-Windows.pak"));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// Kingdom Come: Deliverance reads one folder per mod under Mods/. Each mod is
// given the folder its id names, whatever its folder in the library is called
// and however it was packed; a config that belongs beside the game is laid
// over the install folder; and a mod the player put in by hand is left alone.
// The install here spells the folder "mods", as Warhorse's own guide does, and
// the deploy has to land in that one rather than start a second beside it.
// Built against this mock, not a real install.
void testDeployFlowGivesEachKingdomComeModItsOwnFolder()
{
    std::cout << "testDeployFlowGivesEachKingdomComeModItsOwnFolder\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString game = tmp.path() + "/steamapps/common/KingdomComeDeliverance";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/Bin/Win64/KingdomCome.exe", "MZ");
    writeFile(game + "/Data/Tables.pak", "STOCK");
    writeFile(game + "/mods/handmade/Data/h.pak", "BY HAND");
    // The mod's own folder, left by the installer under its Nexus title. The
    // first game's manifest has a name and no id.
    writeFile(mods + "/Unlimited Saving-1-1/mod.manifest",
              "<kcd_mod><info><name>Unlimited Saving II</name></info></kcd_mod>");
    writeFile(mods + "/Unlimited Saving-1-1/Data/saving.pak", "SAVING");
    // Packed for dropping into the game folder, Mods/ and all.
    writeFile(mods + "/Pack/Mods/Roads/mod.manifest",
              "<kcd_mod><info><name>Roads</name><modid>dangerous_roads</modid></info>"
              "</kcd_mod>");
    writeFile(mods + "/Pack/Mods/Roads/Data/roads.pak", "ROADS");
    // Just the archive, with nothing around it.
    writeFile(mods + "/Bare Pak/bare.pak", "BARE");
    // Not a mod folder at all: it goes beside the game.
    writeFile(mods + "/Config/user.cfg", "r_vsync = 0\n");

    FakeShell shell;
    shell.gameId       = QStringLiteral("kingdomcomedeliverance");
    shell.modsDirValue = mods;
    for (const QString &name :
         {QStringLiteral("Unlimited Saving-1-1"), QStringLiteral("Pack"),
          QStringLiteral("Bare Pak"), QStringLiteral("Config")}) {
        ModEntry e      = ModEntry::named(name);
        e.modPath       = mods + "/" + name;
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    }
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };

    DeployFlow flow(shell);
    bool       ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("the re-sync ran through to its continuation", ran);
    check("a mod folder goes whole to the folder its name gives",
          read(game + "/mods/unlimited_saving_ii/Data/saving.pak") == "SAVING" &&
              QFileInfo::exists(game + "/mods/unlimited_saving_ii/mod.manifest"),
          QDir(game + "/mods").entryList(QDir::Dirs | QDir::NoDotAndDotDot).join(','));
    check("one packed inside Mods/ goes to its modid, not to the packer's folder name",
          read(game + "/mods/dangerous_roads/Data/roads.pak") == "ROADS" &&
              !QFileInfo::exists(game + "/mods/Roads"),
          QDir(game + "/mods").entryList(QDir::Dirs | QDir::NoDotAndDotDot).join(','));
    check("a bare .pak gets a mod folder and a Data/ of its own",
          read(game + "/mods/bare_pak/Data/bare.pak") == "BARE");
    check("in the folder the install already has, not a second one beside it",
          !QFileInfo::exists(game + "/Mods"));
    check("none of them is laid over the install folder itself",
          !QFileInfo::exists(game + "/mod.manifest") &&
              !QFileInfo::exists(game + "/Data/saving.pak") &&
              !QFileInfo::exists(game + "/bare.pak"));
    check("a config that belongs beside the game is",
          read(game + "/user.cfg") == "r_vsync = 0\n");
    check("the mod put in by hand is untouched",
          read(game + "/mods/handmade/Data/h.pak") == "BY HAND");
    check("the order names it first, by its folder, then ours in list order",
          read(game + "/mods/mod_order.txt") ==
              "handmade\nunlimited_saving_ii\ndangerous_roads\nbare_pak\n",
          read(game + "/mods/mod_order.txt"));

    // Unticked, the three come back out with their folders. Config stays
    // ticked: with nothing enabled the re-sync stands down.
    for (int row : {0, 1, 2})
        shell.modelStore.setRole(row, Qt::CheckStateRole, int(Qt::Unchecked));
    bool again = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { again = true; });
    check("the second re-sync ran through too", again);
    check("only the hand-installed mod is left under mods/",
          QDir(game + "/mods").entryList(QDir::Dirs | QDir::NoDotAndDotDot) ==
              QStringList({"handmade"}),
          QDir(game + "/mods").entryList(QDir::Dirs | QDir::NoDotAndDotDot).join(','));
    check("with its file", read(game + "/mods/handmade/Data/h.pak") == "BY HAND");
    check("and the config still ticked is still there",
          QFileInfo::exists(game + "/user.cfg"));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QDir(resolveUserStatePath("deploy_generated_modlist")).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// Kingdom Come: Deliverance II loads only what Mods/mod_order.txt names, Steam
// Workshop mods included, and only mods that have a mod.manifest. So a deploy
// writes the order - what was loading before, then this list's mods in list
// order - and a manifest for a mod that came without one; and when the list no
// longer places a mod, the player's own order file is back as they left it.
// Built against this mock, not a real install.
void testDeployFlowWritesKingdomComesLoadOrder()
{
    std::cout << "testDeployFlowWritesKingdomComesLoadOrder\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString lib  = tmp.path() + "/steamapps";
    const QString game = lib + "/common/KingdomComeDeliverance2";
    const QString mods = tmp.path() + "/mods";
    const auto    xml  = [](const char *name, const char *id) {
        return QStringLiteral("<kcd_mod><info><name>%1</name><modid>%2</modid></info>"
                              "</kcd_mod>")
            .arg(QLatin1String(name), QLatin1String(id))
            .toUtf8();
    };
    writeFile(game + "/Bin/Win64MasterMasterSteamPGO/KingdomCome.exe", "MZ");
    writeFile(game + "/Mods/hand_made/mod.manifest", xml("Hand Made", "hand_made"));
    writeFile(lib + "/workshop/content/1771300/42/mod.manifest",
              xml("From Steam", "ws_mod"));
    writeFile(mods + "/Trainers/mod.manifest", xml("Better Trainers", "better_trainers"));
    writeFile(mods + "/Trainers/Data/t.pak", "T");
    writeFile(mods + "/Bare Pak/bare.pak", "B");
    writeFile(mods + "/Config/user.cfg", "r_vsync = 0\n");

    FakeShell shell;
    shell.gameId       = QStringLiteral("kingdomcomedeliverance2");
    shell.modsDirValue = mods;
    for (const QString &name : {QStringLiteral("Trainers"), QStringLiteral("Bare Pak"),
                                QStringLiteral("Config")}) {
        ModEntry e      = ModEntry::named(name);
        e.modPath       = mods + "/" + name;
        e.installStatus = 1;
        e.checked       = true;
        shell.modelStore.append(e);
    }
    Settings::setDataDir(shell.gameId, game);

    const QString manifest = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString backup   = resolveUserStatePath("deploy_backup_modlist");
    const QString staged   = resolveUserStatePath("deploy_generated_modlist");
    writeFile(manifest, "{}");
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };
    const QString order = game + "/Mods/mod_order.txt";

    DeployFlow flow(shell);
    bool       ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("the re-sync ran through to its continuation", ran);
    check("no order file before: the Workshop mod and the hand-installed one stay "
          "loading, then ours in list order",
          read(order) == "ws_mod\nhand_made\nbetter_trainers\nbare_pak\n", read(order));
    check(
        "the mod without a manifest was given one, under its own id",
        read(game + "/Mods/bare_pak/mod.manifest").contains("<modid>bare_pak</modid>") &&
            read(game + "/Mods/bare_pak/Data/bare.pak") == "B",
        read(game + "/Mods/bare_pak/mod.manifest"));
    check("the mod with one keeps its own",
          read(game + "/Mods/better_trainers/mod.manifest").contains("Better Trainers"));

    // The first mod is unticked. The re-sync takes the old deployment out
    // first, order file and all, so the order is worked out afresh.
    shell.modelStore.setRole(0, Qt::CheckStateRole, int(Qt::Unchecked));
    bool again = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { again = true; });
    check("the second re-sync ran through too", again);
    check("the unticked mod is out of the order and out of Mods/",
          read(order) == "ws_mod\nhand_made\nbare_pak\n" &&
              !QFileInfo::exists(game + "/Mods/better_trainers"),
          read(order));

    // With no mod of ours left, nothing is written and nothing of ours stays.
    shell.modelStore.setRole(1, Qt::CheckStateRole, int(Qt::Unchecked));
    bool third = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { third = true; });
    check("the third re-sync ran through too", third);
    check("no order file is left where the player had none", !QFileInfo::exists(order));
    check("only the hand-installed mod is under Mods/",
          QDir(game + "/Mods").entryList(QDir::AllEntries | QDir::NoDotAndDotDot) ==
              QStringList({"hand_made"}),
          QDir(game + "/Mods")
              .entryList(QDir::AllEntries | QDir::NoDotAndDotDot)
              .join(','));
    check("and the config still ticked is beside the game",
          QFileInfo::exists(game + "/user.cfg"));

    QFile::remove(manifest);
    QFile::remove(resolveUserStatePath("deploy_manifest_modlist.fingerprint"));
    QDir(backup).removeRecursively();
    QDir(staged).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

// Start ScriptHook. Greavesy's launcher hooks a game that is already running,
// so the click has to find the game and run the launcher in the game's own
// prefix under the Proton build the game runs under - two builds cannot share
// one wineserver. Steam's command line for a running game names that build's
// runner beside the exe; a stand-in process with that command line plays the
// game here, and two fake runners write down which of them was used.
void testStartScriptHookRunsBesideTheRunningGame()
{
    std::cout << "testStartScriptHookRunsBesideTheRunningGame\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    // As /proc and the launcher's real path spell it.
    const QString root = QFileInfo(tmp.path()).canonicalFilePath();
    const QString lib  = root + "/steamapps";
    const QString game = lib + "/common/Mafia III";
    const QString pfx  = lib + "/compatdata/360430";
    const QString ran  = root + "/ran.txt";
    writeFile(game + "/Mafia3DefinitiveEdition.exe", "MZ");
    const auto fakeRunner = [&](const QString &dir, const QString &tag) {
        const QString path = dir + "/proton";
        writeFile(path,
                  QStringLiteral(
                      "#!/bin/sh\necho \"%1 $* in $STEAM_COMPAT_DATA_PATH\" > '%2'\n")
                      .arg(tag, ran));
        QFile::setPermissions(path,
                              QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        return path;
    };
    fakeRunner(root + "/Proton A", QStringLiteral("prefix's"));
    const QString gameRunner = fakeRunner(root + "/Proton B", QStringLiteral("game's"));
    // config_info as Steam writes it: the version, then paths inside the
    // build that set the prefix up - here not the one the game runs under.
    writeFile(pfx + "/config_info",
              QStringLiteral(
                  "9.0-201\n%1/files/share/fonts/\n%1/files/share/default_pfx/\n%2/\n")
                  .arg(root + "/Proton A", root + "/steam"));
    const auto read = [](const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };
    const auto lastReport = [](const FakeShell &sh) {
        return sh.reports.isEmpty() ? QStringLiteral("no report")
                                    : sh.reports.last().second;
    };

    FakeShell shell;
    shell.gameId   = QStringLiteral("mafia3");
    shell.gameName = QStringLiteral("Mafia III: Definitive Edition");
    Settings::setDataDir(shell.gameId, game);
    DeployFlow flow(shell);

    check("nothing to offer before the launcher is deployed",
          flow.scriptHookLauncherPath().isEmpty(), flow.scriptHookLauncherPath());
    flow.onStartScriptHook();
    check("and a click then says it is gone",
          shell.reports.size() == 1 && lastReport(shell).contains("script_hook_missing"),
          lastReport(shell));

    writeFile(game + "/M3ScriptHookLauncher.exe", "MZ"); // as the archive spells it
    check("offered once it is there, whatever its case",
          flow.scriptHookLauncherPath() == game + "/M3ScriptHookLauncher.exe",
          flow.scriptHookLauncherPath());

    shell.reports.clear();
    flow.onStartScriptHook();
    check("with the game not running it says so",
          shell.reports.size() == 1 &&
              lastReport(shell).contains("script_hook_not_running"),
          lastReport(shell));
    check("and runs nothing", !QFileInfo::exists(ran) && shell.statuses.isEmpty(),
          shell.statuses.join(" | "));

    // The game, as Steam's runner starts it. The trailing ':' keeps the shell
    // from exec'ing sleep in its own place, which would drop the arguments.
    QProcess standIn;
    standIn.start(QStringLiteral("sh"),
                  {QStringLiteral("-c"), QStringLiteral("sleep 30; :"), gameRunner,
                   QStringLiteral("waitforexitandrun"),
                   game + "/Mafia3DefinitiveEdition.exe"});
    check("the stand-in game is up", standIn.waitForStarted(5000));
    shell.reports.clear();
    flow.onStartScriptHook();
    // The runner is started detached: give it a moment to write.
    QElapsedTimer clock;
    clock.start();
    while (!QFileInfo::exists(ran) && clock.elapsed() < 5000) QThread::msleep(50);
    const QString line = read(ran).trimmed();
    check("the launcher ran under the game's runner, not the prefix's",
          line.startsWith("game's "), line);
    check(
        "as \"run <launcher>\", in the game's own prefix",
        line ==
            QStringLiteral("game's run %1/M3ScriptHookLauncher.exe in %2").arg(game, pfx),
        line);
    check("with nothing to report and a word in the status bar",
          shell.reports.isEmpty() && shell.statuses.size() == 1 &&
              shell.statuses.first().contains("script_hook_started"),
          shell.statuses.join(" | "));
    standIn.kill();
    standIn.waitForFinished(2000);

    // A copy outside any Steam library: ScriptHook's author supports only
    // Steam's, and the prefix the launch finds would be Steam's, not its own.
    const QString gog = root + "/Jocs/Mafia III Definitive Edition";
    writeFile(gog + "/Mafia3DefinitiveEdition.exe", "MZ");
    writeFile(gog + "/M3ScripthookLauncher.exe", "MZ");
    Settings::setDataDir(shell.gameId, gog);
    QFile::remove(ran);
    shell.reports.clear();
    flow.onStartScriptHook();
    check("a copy outside a Steam library is told it is Steam's only",
          shell.reports.size() == 1 &&
              lastReport(shell).contains("script_hook_steam_only") &&
              !QFileInfo::exists(ran),
          lastReport(shell));
    QSettings().clear();
    quietVramCheck();
}

// Groundcover plugins registered while OpenMW has groundcover switched off,
// which is its default: none of that grass shows. Asked about once a session,
// settings.cfg changed only on Turn On and backed up first, and never asked
// again after Don't Ask Again.
static void testGroundcoverLeftOffIsOfferedBeforeLaunch()
{
    std::cout << "\ntestGroundcoverLeftOffIsOfferedBeforeLaunch\n";
    QSettings().clear();
    quietVramCheck();
    using Answer = DeployFlow::GroundcoverAnswer;

    QTemporaryDir dir;
    const QString openmwCfg   = dir.filePath(QStringLiteral("openmw.cfg"));
    const QString settingsCfg = dir.filePath(QStringLiteral("settings.cfg"));

    const QString off = QStringLiteral("[Camera]\nfield of view = 70\n\n"
                                       "[Groundcover]\nenabled = false\n");
    writeFile(openmwCfg, QStringLiteral("content=Morrowind.esm\n"
                                        "groundcover=Grass_AC.esp\n"
                                        "groundcover=Grass_BC.esp\n"));
    writeFile(settingsCfg, off);
    const auto text = [](const QString &path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };
    const auto backups = [&dir] {
        return QDir(dir.path())
            .entryList({QStringLiteral("settings.cfg.bak.*")}, QDir::Files);
    };

    FakeShell  shell;
    int        asked = 0, countSeen = 0;
    Answer     answer = Answer::NotNow;
    const auto ask    = [&](int count) {
        ++asked;
        countSeen = count;
        return answer;
    };

    DeployFlow first(shell);
    first.setGroundcoverQuestion(ask);
    first.offerGroundcover(dir.path());
    check("off with two groundcover plugins: asked, with the count",
          asked == 1 && countSeen == 2, QString::number(countSeen));
    check("Not Now leaves settings.cfg as it was", text(settingsCfg) == off);
    first.offerGroundcover(dir.path());
    check("and the same session is not asked twice", asked == 1);

    // A new session answers Turn On.
    answer = Answer::TurnOn;
    DeployFlow second(shell);
    second.setGroundcoverQuestion(ask);
    second.offerGroundcover(dir.path());
    const QString on = QStringLiteral("[Camera]\nfield of view = 70\n\n"
                                      "[Groundcover]\nenabled = true\n");
    check("Turn On: asked again in a new session", asked == 2);
    check("settings.cfg turns it on and keeps the rest", text(settingsCfg) == on,
          text(settingsCfg), on);
    check("after a backup of the file as it was",
          backups().size() == 1 && text(dir.filePath(backups().value(0))) == off,
          backups().join(QLatin1Char(',')));
    check("and the status bar says so",
          shell.statuses.contains(QStringLiteral("groundcover_on_done")),
          shell.statuses.join(QLatin1Char('|')));
    DeployFlow third(shell);
    third.setGroundcoverQuestion(ask);
    third.offerGroundcover(dir.path());
    check("once on, nothing is asked", asked == 2);

    // No settings.cfg at all is OpenMW's default: off.
    QFile::remove(settingsCfg);
    answer = Answer::Never;
    DeployFlow fourth(shell);
    fourth.setGroundcoverQuestion(ask);
    fourth.offerGroundcover(dir.path());
    check("no settings.cfg reads as off, and is asked about", asked == 3);
    check("Don't Ask Again writes no settings.cfg", !QFileInfo::exists(settingsCfg));
    DeployFlow fifth(shell);
    fifth.setGroundcoverQuestion(ask);
    fifth.offerGroundcover(dir.path());
    check("and holds in the next session", asked == 3);
    QSettings().clear();
    quietVramCheck();

    answer = Answer::TurnOn;
    DeployFlow sixth(shell);
    sixth.setGroundcoverQuestion(ask);
    sixth.offerGroundcover(dir.path());
    check("Turn On with no settings.cfg writes one with only the section",
          text(settingsCfg) == QStringLiteral("[Groundcover]\nenabled = true\n"),
          text(settingsCfg));

    writeFile(openmwCfg, QStringLiteral("content=Morrowind.esm\n"));
    QFile::remove(settingsCfg);
    DeployFlow seventh(shell);
    seventh.setGroundcoverQuestion(ask);
    seventh.offerGroundcover(dir.path());
    check("no groundcover plugins: nothing to ask about", asked == 4);
    QSettings().clear();
    quietVramCheck();
}

void testConfirmLaunchRefreshesStaleMissingDeps()
{
    std::cout << "testConfirmLaunchRefreshesStaleMissingDeps\n";
    QTemporaryDir tmp;
    const QString modDir = tmp.filePath("LightPlacer");
    writeFile(modDir + "/SKSE/Plugins/LightPlacer.dll", QStringLiteral("MZ"));

    FakeShell shell;
    shell.profile = false;   // skip deployed-data & save-check probes; focus on row scan
    ModEntry m = ModEntry::named(QStringLiteral("Light Placer"));
    m.modPath              = modDir;
    m.installStatus        = 1;
    m.checked              = true;
    // Simulate a stale cached missing-dependency mark left over from before
    // the user ticked Community Shaders back on.
    m.hasMissingDependency = true;
    m.missingDependencies  = {QStringLiteral("Community Shaders - disabled")};
    shell.modelStore.append(m);

    shell.onDepScan = [&shell] {
        shell.modelStore.setRole(0, ModRole::HasMissingDependency, false);
        shell.modelStore.setRole(0, ModRole::MissingDependencies, QStringList{});
    };

    DeployFlow flow(shell);
    const bool ok = flow.confirmLaunchIfWarnings();
    check("confirmLaunchIfWarnings flushes any pending debounced save",
          shell.flushSaves == 1, QString::number(shell.flushSaves));
    check("confirmLaunchIfWarnings refreshes missing-dependency flags before scanning",
          shell.depScans == 1, QString::number(shell.depScans));
    check("stale missing-dependency label cleared by rescan does not block launch", ok);
}

void testStaleDeployConfirmationBeforeLaunch()
{
    std::cout << "testStaleDeployConfirmationBeforeLaunch\n";
    QSettings().clear();
    quietVramCheck();
    QTemporaryDir tmp;
    const QString game = tmp.path() + "/game";
    const QString mods = tmp.path() + "/mods";
    writeFile(game + "/bin/x64/Cyberpunk2077.exe", "MZ");
    writeFile(mods + "/ModA/archive/pc/mod/a.archive", "A");
    writeFile(mods + "/ModB/archive/pc/mod/b.archive", "B");

    FakeShell shell;
    shell.gameId       = QStringLiteral("cyberpunk2077");
    shell.modsDirValue = mods;
    ModEntry a = ModEntry::named(QStringLiteral("ModA"));
    a.modPath = mods + "/ModA"; a.installStatus = 1; a.checked = true;
    ModEntry b = ModEntry::named(QStringLiteral("ModB"));
    b.modPath = mods + "/ModB"; b.installStatus = 1; b.checked = false;
    shell.modelStore.append(a);
    shell.modelStore.append(b);
    Settings::setDataDir(shell.gameId, game);

    const QString manifest    = resolveUserStatePath("deploy_manifest_modlist.json");
    const QString fingerprint = resolveUserStatePath("deploy_manifest_modlist.fingerprint");
    const QString backup      = resolveUserStatePath("deploy_backup_modlist");
    writeFile(manifest, "{}");

    DeployFlow flow(shell);
    int asked = 0;
    DeployFlow::StaleDeployAnswer nextAnswer = DeployFlow::StaleDeployAnswer::DeployAndLaunch;
    flow.setStaleDeployQuestion([&](const QString &) {
        ++asked;
        return nextAnswer;
    });

    // Initial deploy records the fingerprint matching {ModA}.
    bool ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("initial deploy with fresh manifest ran",
          ran && QFileInfo::exists(game + "/archive/pc/mod/a.archive"));

    // 1. Up-to-date list: never prompts.
    asked = 0; ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("up-to-date deployment launches without asking", asked == 0 && ran);

    // Enable ModB -> list is now stale relative to the recorded fingerprint.
    shell.modelStore.setRole(1, Qt::CheckStateRole, int(Qt::Checked));

    // 2. Cancel: asks, does not deploy ModB, does not launch, invokes onCancel.
    nextAnswer = DeployFlow::StaleDeployAnswer::Cancel;
    asked = 0; ran = false; bool cancelled = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; }, [&] { cancelled = true; });
    check("Cancel asks, aborts launch, notifies onCancel, leaves ModB undeployed",
          asked == 1 && !ran && cancelled
          && !QFileInfo::exists(game + "/archive/pc/mod/b.archive"));

    // 3. Start without deploying: asks, skips deploy, still launches.
    nextAnswer = DeployFlow::StaleDeployAnswer::LaunchWithoutDeploy;
    asked = 0; ran = false; cancelled = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; }, [&] { cancelled = true; });
    check("Start without deploying asks, skips deploy, and proceeds to launch",
          asked == 1 && ran && !cancelled
          && !QFileInfo::exists(game + "/archive/pc/mod/b.archive"));

    // 4. Deploy and start: asks, deploys ModB, updates fingerprint, and launches.
    nextAnswer = DeployFlow::StaleDeployAnswer::DeployAndLaunch;
    asked = 0; ran = false; cancelled = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; }, [&] { cancelled = true; });
    check("Deploy and start asks, deploys ModB, and proceeds to launch",
          asked == 1 && ran && !cancelled
          && QFileInfo::exists(game + "/archive/pc/mod/b.archive"));

    // 5. Now up to date again: does not prompt.
    asked = 0; ran = false;
    flow.maybeDeployBeforeLaunch(shell.gameId, [&] { ran = true; });
    check("after deploying, next launch does not ask again", asked == 0 && ran);

    QFile::remove(manifest);
    QFile::remove(fingerprint);
    QDir(backup).removeRecursively();
    QSettings().clear();
    quietVramCheck();
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("nerevarine-test");
    QCoreApplication::setApplicationName("flows-test");
    QStandardPaths::setTestModeEnabled(true); // isolate QSettings access
    // ...and the state files: manifests and fingerprints would otherwise land
    // beside the binary, where test_lod_flow reads them (user_state_paths.h).
    QTemporaryDir userState;
    overrideUserStateDir(userState.path());

    // Every test here that reaches confirmLaunchIfWarnings means "nothing
    // wrong with the MODLIST". The VRAM check is about the machine, not the
    // list: it is on by default and reports whatever else is holding video
    // memory, so on any box with a GPU and a browser open it raises a
    // warning, the launch dialog goes up, and the suite stops dead on a
    // modal nobody can answer. It cost a day of "51 passed" that was really
    // 51 of 53 with ctest killed before it could say so. Settings are
    // isolated by the line above, so this touches no real config.
    quietVramCheck();

    testMO2LinesAndRows();
    testMO2Instance();
    testWabbajackMods();
    testSniffAndBase();
    testImportFlowReplacesTheListFromAnMO2File();
    testImportFlowRoutesANerevarineFileToTheLoader();
    testImportFlowInstallsWhatUmoDownloaded();
    testDeployFlowFingerprintAndQuietPaths();
    testLibraryFlowMovesFoldersAndRepointsRows();
    testDeployHintWaitsForTheInstallProbe();
    testLibraryFlowMoveDestinationForDiskRoot();
    testLibraryFlowMovesTheWholeLibrary();
    testLibraryFlowFindsFoldersNoModlistPointsAt();
    testLibraryFlowAdoptsNewFoldersByItself();
    testLibraryFlowPlansFolderRenames();
    testDeployFlowAdoptsCreationsFromTheGamesDownloads();
    testDeployFlowWritesThePluginListWhereTheGameSpelledIt();
    testDeployFlowRegistersAFearArchive();
    testDeployFlowFillsSourceCustomFolder();
    testDeployFlowFillsGoldSrcAddonFolder();
    testDeployFlowPlacesWitcherMods();
    testDeployFlowFilesNeverwinterModsByExtension();
    testDeployFlowOverlaysCyberpunkIntoItsInstallFolder();
    testPreLaunchDeployStandsDownUntilInstallStatusIsMeasured();
    testDeployFlowRoutesABareCyberpunkArchive();
    testDeployFlowFindsTheHeroicPrefixForAGogCopy();
    testDeployFlowKeepsCyberpunkScriptsInTheirFolders();
    testDeployFlowSendsALooseSdsWhereTheGameKeepsIt();
    testDeployFlowOverlaysMafia2FromItsInstallRoot();
    testDeployFlowSendsOldCountryPaksToMods();
    testDeployFlowSendsFarCry4ArchivesToDataWin32();
    testDeployFlowSendsNewDawnArchivesDeeper();
    testDeployFlowGivesEachKingdomComeModItsOwnFolder();
    testDeployFlowWritesKingdomComesLoadOrder();
    testStartScriptHookRunsBesideTheRunningGame();
    testGroundcoverLeftOffIsOfferedBeforeLaunch();
    testConfirmLaunchRefreshesStaleMissingDeps();
    testStaleDeployConfirmationBeforeLaunch();

    std::cout << "\n";
    if (s_failed == 0)
        std::cout << "\033[32m" << s_passed << " / " << s_passed << " tests passed\033[0m\n";
    else
        std::cout << s_passed << " passed, \033[31m" << s_failed << " failed\033[0m\n";
    return s_failed == 0 ? 0 : 1;
}
