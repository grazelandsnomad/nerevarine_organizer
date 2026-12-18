// Running a Windows tool in the game's Proton prefix: the Z:\ spelling of a
// Linux path, the prefix and runner read off compatdata, the command, and the
// presets for TexGen, DynDOLOD, xLODGen and xEdit QuickAutoClean with the
// verdicts read off their logs.
//
// The shapes pinned here are the ones that ran on 2026-12-16 against Skyrim
// AE on /mnt/nvme_4TB, and the log fragments are copied from that day's
// DynDOLOD_SSE_log.txt and TexGen_SSE_log.txt.

#include "proton_tools.h"
#include "tool_presets.h"
#include "wine_path.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

namespace {

void writeFile(const QString &path, const QString &text, bool executable = false)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
    f.write(text.toUtf8());
    f.close();
    if (executable)
        QFile::setPermissions(path,
                              QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}

QString joined(const QStringList &l)
{
    return l.join(QStringLiteral(" | "));
}

const QString kData = QStringLiteral(
    "/mnt/nvme_4TB/SteamLibrary/steamapps/common/Skyrim Special Edition/Data");
const QString kDataZ = QStringLiteral(
    "Z:\\mnt\\nvme_4TB\\SteamLibrary\\steamapps\\common\\Skyrim Special Edition\\Data\\");
const QString kAE = QStringLiteral("skyrimanniversaryedition");

void testWinePaths()
{
    std::cout << "\n[wine_path: a Linux path as the tool sees it]\n";
    using namespace wine_path;

    check("a directory with spaces, one trailing backslash, no quotes",
          toWindows(kData, true) == kDataZ, toWindows(kData, true), kDataZ);
    check("without the trailing backslash on request",
          toWindows(kData, false) == kDataZ.chopped(1), toWindows(kData, false));
    check("an input already ending in '/' still gets exactly one backslash",
          toWindows(QStringLiteral("/mnt/x/mods/TexGen_Output/"), true) ==
              QStringLiteral("Z:\\mnt\\x\\mods\\TexGen_Output\\"),
          toWindows(QStringLiteral("/mnt/x/mods/TexGen_Output/"), true));
    check("doubled and dot segments are collapsed",
          toWindows(QStringLiteral("//mnt//x/./mods"), true) ==
              QStringLiteral("Z:\\mnt\\x\\mods\\"),
          toWindows(QStringLiteral("//mnt//x/./mods"), true));
    check("the root is Z:\\",
          toWindows(QStringLiteral("/"), true) == QStringLiteral("Z:\\"),
          toWindows(QStringLiteral("/"), true));
    check("a relative path has no Windows spelling",
          toWindows(QStringLiteral("mods/x"), true).isEmpty());
    check("an empty path gives nothing", toWindows(QString(), true).isEmpty());
    check("nothing is ever quoted", !toWindows(kData, true).contains(QLatin1Char('"')));

    check("dirSwitch is the switch, a colon and the directory with its backslash",
          dirSwitch(QStringLiteral("-o"),
                    QStringLiteral("/mnt/nvme_4TB/mods/DynDOLOD_Output")) ==
              QStringLiteral("-o:Z:\\mnt\\nvme_4TB\\mods\\DynDOLOD_Output\\"),
          dirSwitch(QStringLiteral("-o"),
                    QStringLiteral("/mnt/nvme_4TB/mods/DynDOLOD_Output")));
    check("dirSwitch of nothing is nothing",
          dirSwitch(QStringLiteral("-d"), QString()).isEmpty());

    check("a Z: path out of a log comes back to Linux",
          toLinux(
              QStringLiteral("Z:\\mnt\\nvme_4TB\\mods\\DynDOLOD_Output\\DynDOLOD.esm")) ==
              QStringLiteral("/mnt/nvme_4TB/mods/DynDOLOD_Output/DynDOLOD.esm"),
          toLinux(
              QStringLiteral("Z:\\mnt\\nvme_4TB\\mods\\DynDOLOD_Output\\DynDOLOD.esm")));
    check("a lower-case drive and forward slashes are read too",
          toLinux(QStringLiteral("z:/mnt/x/")) == QStringLiteral("/mnt/x"),
          toLinux(QStringLiteral("z:/mnt/x/")));
    check("C: is inside the prefix, not on this side",
          toLinux(QStringLiteral("C:\\users\\steamuser")).isEmpty());
    check("a bare file name is not a path",
          toLinux(QStringLiteral("DynDOLOD.esm")).isEmpty());
    check("there and back", toLinux(toWindows(kData, false)) == kData,
          toLinux(toWindows(kData, false)), kData);
}

void testPrefixResolution()
{
    std::cout << "\n[proton_tools: the prefix and runner out of compatdata]\n";
    using namespace proton_tools;

    QTemporaryDir tmp;
    const QString root   = QFileInfo(tmp.path()).canonicalFilePath();
    const QString lib    = root + QStringLiteral("/steamapps");
    const QString game   = lib + QStringLiteral("/common/Skyrim Special Edition");
    const QString data   = game + QStringLiteral("/Data");
    const QString pfx    = lib + QStringLiteral("/compatdata/489830");
    const QString proton = root + QStringLiteral("/Proton - Experimental");
    QDir().mkpath(data);
    QDir().mkpath(pfx);
    writeFile(proton + QStringLiteral("/proton"), QStringLiteral("#!/bin/sh\nexit 0\n"),
              true);
    // config_info as Steam writes it: version, two paths inside the build,
    // the client path, then more the app does not read.
    writeFile(
        pfx + QStringLiteral("/config_info"),
        QStringLiteral(
            "11.0-100\n%1/files/share/fonts/\n%1/files/lib/\n%2/steam\n1794535548.0\n")
            .arg(proton, root));

    Prefix p = resolvePrefix(QStringLiteral("489830"), data, {});
    check("anchored on Data/: found in the same library", p.valid(), p.problem);
    check("compatdata is the app's folder", p.compatdata == pfx, p.compatdata, pfx);
    check("the runner is the Proton root's script",
          p.runner == proton + QStringLiteral("/proton"), p.runner);
    check("the Steam client path is line 4",
          p.steamClient == root + QStringLiteral("/steam"), p.steamClient);
    check("the app id is carried", p.appId == QStringLiteral("489830"));

    p = resolvePrefix(QStringLiteral("489830"), game + QStringLiteral("/SkyrimSE.exe"),
                      {});
    check("anchored on the exe: the same answer", p.valid() && p.compatdata == pfx,
          p.problem);

    p = resolvePrefix(QStringLiteral("489830"),
                      QStringLiteral("/home/x/Baixades/DynDOLOD"), {root});
    check("a tool outside any library finds the prefix through the fallback list",
          p.valid() && p.compatdata == pfx, p.problem);

    p = resolvePrefix(QStringLiteral("489830"),
                      QStringLiteral("/home/x/Baixades/DynDOLOD"), {});
    check("and without one it says so",
          !p.valid() && p.problem == QStringLiteral("no-compatdata"), p.problem);

    p = resolvePrefix(QString(), data, {});
    check("no app id is refused", !p.valid() && p.problem == QStringLiteral("no-appid"),
          p.problem);

    p = resolvePrefix(QStringLiteral("12345"), data, {});
    check("an app with no prefix in the library",
          !p.valid() && p.problem == QStringLiteral("no-compatdata"), p.problem);

    QDir().mkpath(lib + QStringLiteral("/compatdata/111"));
    p = resolvePrefix(QStringLiteral("111"), data, {});
    check("a prefix without config_info",
          !p.valid() && p.problem == QStringLiteral("no-config-info"), p.problem);

    writeFile(lib + QStringLiteral("/compatdata/222/config_info"),
              QStringLiteral("9.0\n/x/files/a/\n"));
    p = resolvePrefix(QStringLiteral("222"), data, {});
    check("a short config_info",
          !p.valid() && p.problem == QStringLiteral("config-info-short"), p.problem);

    writeFile(
        lib + QStringLiteral("/compatdata/333/config_info"),
        QStringLiteral("9.0\n/nowhere/fonts/\n/nowhere/lib/\n%1/steam\n").arg(root));
    p = resolvePrefix(QStringLiteral("333"), data, {});
    check("a marker without /files/ names no runner",
          !p.valid() && p.problem == QStringLiteral("no-proton-root"), p.problem);

    writeFile(
        lib + QStringLiteral("/compatdata/444/config_info"),
        QStringLiteral(
            "9.0\n%1/Proton B/files/share/fonts/\n%1/Proton B/files/lib/\n%1/steam\n")
            .arg(root));
    p = resolvePrefix(QStringLiteral("444"), data, {});
    check("a recorded runner that is gone is invalid",
          !p.valid() && p.problem == QStringLiteral("no-runner"), p.problem);
    check("but the paths are still reported for a caller with its own runner",
          p.compatdata == lib + QStringLiteral("/compatdata/444") &&
              p.runner == root + QStringLiteral("/Proton B/proton") &&
              p.steamClient == root + QStringLiteral("/steam"),
          p.runner);
}

void testCommands()
{
    std::cout << "\n[proton_tools: the command for a tool]\n";
    using namespace proton_tools;

    Prefix p;
    p.appId        = QStringLiteral("489830");
    p.compatdata   = QStringLiteral("/lib/steamapps/compatdata/489830");
    p.runner       = QStringLiteral("/pr/proton");
    p.steamClient  = QStringLiteral("/home/x/.local/share/Steam");
    p.runnerExists = true;

    const Command c = build(p, QStringLiteral("/tools/DynDOLOD/TexGenx64.exe"),
                            {QStringLiteral("-sse"), QStringLiteral("-d:Z:\\x\\Data\\")});
    check("the runner is the program",
          c.valid() && c.program == QStringLiteral("/pr/proton"), c.program);
    check("run, the exe, then the exe's arguments",
          c.args == QStringList{QStringLiteral("run"),
                                QStringLiteral("/tools/DynDOLOD/TexGenx64.exe"),
                                QStringLiteral("-sse"),
                                QStringLiteral("-d:Z:\\x\\Data\\")},
          joined(c.args));
    check("working dir is the exe's folder",
          c.workingDir == QStringLiteral("/tools/DynDOLOD"), c.workingDir);
    const QList<QPair<QString, QString>> wantEnv = {
        {QStringLiteral("STEAM_COMPAT_DATA_PATH"), p.compatdata},
        {QStringLiteral("STEAM_COMPAT_CLIENT_INSTALL_PATH"), p.steamClient},
        {QStringLiteral("SteamAppId"), p.appId},
        {QStringLiteral("SteamGameId"), p.appId},
        {QStringLiteral("PROTON_USE_XALIA"), QStringLiteral("0")}};
    check("the environment variables, in that order - Xalia off, it has no "
          "business in a tool run",
          c.env == wantEnv);

    Prefix bad       = p;
    bad.runnerExists = false;
    check("an invalid prefix gives no command",
          !build(bad, QStringLiteral("/t/x.exe"), {}).valid());
    check("no exe gives no command", !build(p, QString(), {}).valid());

    const Command n = buildNative(QStringLiteral("/t/x.exe"), {QStringLiteral("-a")});
    check("native: the exe itself, its arguments, no environment",
          n.program == QStringLiteral("/t/x.exe") &&
              n.args == QStringList{QStringLiteral("-a")} && n.env.isEmpty() &&
              n.workingDir == QStringLiteral("/t"));
    check("native: no exe, no command", !buildNative(QString(), {}).valid());
}

void testPresets()
{
    std::cout << "\n[tool_presets: the switches that ran on 2026-12-16]\n";
    using namespace tool_presets;

    const Preset *texgen = find(Kind::TexGen);
    const Preset *dyn    = find(Kind::DynDOLOD);
    const Preset *xlod   = find(Kind::XLodGen);
    const Preset *qac    = find(Kind::XEditQuickAutoClean);
    check("the four presets exist", texgen && dyn && xlod && qac);
    if (!texgen || !dyn || !xlod || !qac) return;
    check("keys name them", texgen->key == QStringLiteral("texgen") &&
                                findByKey(QStringLiteral("dyndolod")) == dyn);
    check("a custom tool has no preset",
          find(Kind::Custom) == nullptr && findByKey(QStringLiteral("none")) == nullptr);

    check("Skyrim SE and AE are -sse",
          gameSwitch(QStringLiteral("skyrimspecialedition")) == QStringLiteral("-sse") &&
              gameSwitch(kAE) == QStringLiteral("-sse"));
    check("the 2011 game is -tes5",
          gameSwitch(QStringLiteral("skyrim")) == QStringLiteral("-tes5"));
    check("Fallout 4 is -fo4, Enderal SE -enderalse, Oblivion -tes4",
          gameSwitch(QStringLiteral("fallout4")) == QStringLiteral("-fo4") &&
              gameSwitch(QStringLiteral("enderalspecialedition")) ==
                  QStringLiteral("-enderalse") &&
              gameSwitch(QStringLiteral("oblivion")) == QStringLiteral("-tes4"));
    check("Morrowind has no switch", gameSwitch(QStringLiteral("morrowind")).isEmpty());
    check("the log tag and xEdit's mode name follow",
          gameTag(kAE) == QStringLiteral("SSE") &&
              xeditName(kAE) == QStringLiteral("SSEEdit") &&
              xeditName(QStringLiteral("fallout4")) == QStringLiteral("FO4Edit"));

    check("DynDOLOD does not know Oblivion; xEdit does",
          !supports(*texgen, QStringLiteral("oblivion")) &&
              !supports(*dyn, QStringLiteral("oblivion")) &&
              supports(*qac, QStringLiteral("oblivion")) &&
              supports(*xlod, QStringLiteral("oblivion")));
    check("nothing knows Morrowind", !supports(*texgen, QStringLiteral("morrowind")) &&
                                         !supports(*qac, QStringLiteral("morrowind")));

    check("TexGen's exe, preferred first",
          exeCandidatesFor(*texgen, kAE) ==
              QStringList{QStringLiteral("TexGenx64.exe"), QStringLiteral("TexGen.exe")});
    check("xEdit for Skyrim: 32-bit xTESEdit before anything 64-bit",
          exeCandidatesFor(*qac, kAE) == QStringList{QStringLiteral("xTESEdit.exe"),
                                                     QStringLiteral("SSEEdit.exe"),
                                                     QStringLiteral("xTESEdit64.exe"),
                                                     QStringLiteral("SSEEdit64.exe")},
          joined(exeCandidatesFor(*qac, kAE)));
    check("xEdit for Fallout 4 is the xFOEdit family",
          exeCandidatesFor(*qac, QStringLiteral("fallout4")).first() ==
              QStringLiteral("xFOEdit.exe"));
    check("xEdit for Starfield is xSFEdit",
          exeCandidatesFor(*qac, QStringLiteral("starfield")).first() ==
              QStringLiteral("xSFEdit.exe"));

    Paths paths;
    paths.dataDir    = kData;
    paths.modsDir    = QStringLiteral("/mnt/nvme_4TB/mods");
    paths.toolDir    = QStringLiteral("/home/j/Baixades/DynDOLOD");
    paths.scratchDir = QStringLiteral("/home/j/.cache/nerevarine/xedit");

    check("TexGen: -sse, the Data folder, the output folder",
          arguments(*texgen, kAE, paths) ==
              QStringList{QStringLiteral("-sse"), QStringLiteral("-d:") + kDataZ,
                          QStringLiteral("-o:Z:\\mnt\\nvme_4TB\\mods\\TexGen_Output\\")},
          joined(arguments(*texgen, kAE, paths)));
    check("DynDOLOD: the same with its own output folder",
          arguments(*dyn, kAE, paths).last() ==
              QStringLiteral("-o:Z:\\mnt\\nvme_4TB\\mods\\DynDOLOD_Output\\"),
          joined(arguments(*dyn, kAE, paths)));
    check("xLODGen: the switch and the output folder",
          arguments(*xlod, kAE, paths) ==
              QStringList{QStringLiteral("-sse"),
                          QStringLiteral("-o:Z:\\mnt\\nvme_4TB\\mods\\xLODGen_Output\\")},
          joined(arguments(*xlod, kAE, paths)));
    check("QuickAutoClean: backups and cache outside Data/, each with its backslash, "
          "then the plugin",
          arguments(*qac, kAE, paths, QStringLiteral("Update.esm")) ==
              QStringList{
                  QStringLiteral("-sse"), QStringLiteral("-quickautoclean"),
                  QStringLiteral("-IKnowWhatImDoing"), QStringLiteral("-d:") + kDataZ,
                  QStringLiteral("-B:Z:\\home\\j\\.cache\\nerevarine\\xedit\\backup\\"),
                  QStringLiteral("-C:Z:\\home\\j\\.cache\\nerevarine\\xedit\\cache\\"),
                  QStringLiteral("Update.esm")},
          joined(arguments(*qac, kAE, paths, QStringLiteral("Update.esm"))));
    check("an unsupported game gets no arguments",
          arguments(*texgen, QStringLiteral("morrowind"), paths).isEmpty() &&
              arguments(*texgen, QStringLiteral("oblivion"), paths).isEmpty());

    check("the output folder sits in the mod library",
          outputDir(*texgen, paths) ==
                  QStringLiteral("/mnt/nvme_4TB/mods/TexGen_Output") &&
              outputDir(*qac, paths).isEmpty());
    check("TexGen's log",
          logPath(*texgen, paths, kAE) ==
              QStringLiteral("/home/j/Baixades/DynDOLOD/Logs/TexGen_SSE_log.txt"),
          logPath(*texgen, paths, kAE));
    check("DynDOLOD's log",
          logPath(*dyn, paths, kAE) ==
              QStringLiteral("/home/j/Baixades/DynDOLOD/Logs/DynDOLOD_SSE_log.txt"),
          logPath(*dyn, paths, kAE));
    check("xEdit's log is named after the mode, beside the exe",
          logPath(*qac, paths, kAE) ==
              QStringLiteral("/home/j/Baixades/DynDOLOD/SSEEdit_log.txt"),
          logPath(*qac, paths, kAE));
    check("xLODGen's log is not pinned down", logPath(*xlod, paths, kAE).isEmpty());

    check("the Skyrim masters DynDOLOD stops on",
          officialMastersToScan(kAE) == QStringList{QStringLiteral("Update.esm"),
                                                    QStringLiteral("Dawnguard.esm"),
                                                    QStringLiteral("HearthFires.esm"),
                                                    QStringLiteral("Dragonborn.esm")});
    check("the base master whose references are the large ones",
          baseMaster(kAE) == QStringLiteral("Skyrim.esm") &&
              baseMaster(QStringLiteral("enderalspecialedition")) ==
                  QStringLiteral("Skyrim.esm") &&
              baseMaster(QStringLiteral("fallout4")) == QStringLiteral("Fallout4.esm") &&
              baseMaster(QStringLiteral("morrowind")).isEmpty());
    check("Fallout 4's DLC, and nothing for Morrowind",
          officialMastersToScan(QStringLiteral("fallout4"))
                  .contains(QStringLiteral("DLCCoast.esm")) &&
              officialMastersToScan(QStringLiteral("morrowind")).isEmpty());
}

void testVerdicts()
{
    std::cout << "\n[tool_presets: what the log says happened]\n";
    using namespace tool_presets;
    const Preset &texgen = *find(Kind::TexGen);
    const Preset &dyn    = *find(Kind::DynDOLOD);
    const Preset &qac    = *find(Kind::XEditQuickAutoClean);

    const QString texOk =
        QStringLiteral("TexGen 3.0 Alpha-222 x64 - Skyrim Special Edition (SSE) "
                       "(56EC702A) starting session 2026-12-16 11:29:17\n"
                       "[00:00] xEdit Background Loader: starting...\n"
                       "[01:59] TexGen completed successfully\n"
                       "[01:59] Exit TexGen, zip and exit, check log or restart?\n");
    Judgement j = judge(texgen, texOk, {QStringLiteral("textures")}, 0, false, false);
    check("TexGen: completion line and output -> Success", j.verdict == Verdict::Success,
          j.reason);
    j = judge(texgen, texOk, {QStringLiteral("Textures")}, 0, false, false);
    check("output names compare without case", j.verdict == Verdict::Success, j.reason);
    j = judge(texgen, texOk, {}, 0, false, false);
    check("completion line but no output -> Failed naming the output",
          j.verdict == Verdict::Failed &&
              j.evidence == QStringList{QStringLiteral("textures")},
          j.reason);
    j = judge(texgen, texOk, {QStringLiteral("textures")}, 0, false, true);
    check("cancelled outranks everything", j.verdict == Verdict::Cancelled);

    // 2026-12-18: TexGen made its output folder, wrote not one line of log
    // and exited 1 - the prefix failed, not the tool - and the report read
    // "exited with 1 without completing", which sounds like a tool that ran
    // and gave up.
    j = judge(texgen, QString(), {QStringLiteral("textures")}, 1, false, false);
    check("a bad exit with no log of its own -> Failed, and the reason says where "
          "to look",
          j.verdict == Verdict::Failed &&
              j.reason.contains(QStringLiteral("no log of its own")),
          j.reason);
    j = judge(texgen, QString(), {QStringLiteral("textures")}, 0, false, false);
    check("exit 0 with output and no log is still the question, not a failure",
          j.verdict == Verdict::Uncertain, j.reason);
    j = judge(texgen, QString(), {}, 0, true, false);
    check("a crash is still a crash, not a missing log",
          j.reason == QStringLiteral("the tool crashed"), j.reason);

    // DynDOLOD generated everything and then failed every plugin save, which
    // is what closing its window during the save looks like (2026-12-18). The
    // wording carries no colon after "Error", so it needs its own marker.
    const QString aborted =
        QStringLiteral("DynDOLOD starting session\n"
                       "[24:11] LODGenx64Win10.exe generated object LOD for Tamriel "
                       "successfully\n"
                       "[2:04:10] Saving: DynDOLOD.esm\n"
                       "[2:04:11] Error saving DynDOLOD.esm: Operation aborted\n"
                       "[2:04:12] Errors have occured. At least one file was not "
                       "saved.\n");
    j = judge(dyn, aborted, {QStringLiteral("meshes")}, 0, false, false);
    check("an aborted save is a failure that quotes itself",
          j.verdict == Verdict::Failed &&
              j.evidence.join(QLatin1Char('|'))
                  .contains(QStringLiteral("Error saving DynDOLOD.esm")),
          j.reason + QStringLiteral(" / ") + j.evidence.join(QLatin1Char('|')));

    const QString twoSessions =
        texOk + QStringLiteral("TexGen 3.0 Alpha-222 x64 - Skyrim Special Edition (SSE) "
                               "(56EC702A) starting session 2026-12-16 11:40:00\n"
                               "[00:00] xEdit Background Loader: starting...\n");
    j = judge(texgen, twoSessions, {QStringLiteral("textures")}, 0, false, false);
    check("only the last session counts: an earlier completion is not this run's",
          j.verdict == Verdict::Uncertain, j.reason);
    check(
        "lastSession starts at the last 'starting session' line",
        lastSession(twoSessions).startsWith(QStringLiteral("TexGen 3.0")) &&
            !lastSession(twoSessions).contains(QStringLiteral("completed successfully")));
    check("a text with no session marker is taken whole",
          lastSession(QStringLiteral("a\nb\n")) == QStringLiteral("a\nb\n"));

    // DynDOLOD's successful session, which still logs record-level errors.
    const QString dynOk = QStringLiteral(
        "DynDOLOD 3.0 Alpha-222 x64 - Skyrim Special Edition (SSE) (AEA1C76C) starting "
        "session 2026-12-16 13:02:14\n"
        "Large reference bugs workarounds: enabled (DynDOLOD.DLL: NG, Scripts: NG, "
        "Deleted references: no)\n"
        "[08:59] Error: Can not resolve cell for ccbgssse005-goldbrand.esl "
        "ccBGSSSE005_Blocker [REFR:020153A7]\n"
        "[29:17] Save DynDOLOD plugins, save plugins and zip output, exit DynDOLOD "
        "without saving, check the log?\n"
        "[54:02] User says \"Save and Exit\"\n"
        "[54:02] Saving Z:\\mnt\\nvme_4TB\\mods\\DynDOLOD_Output\\DynDOLOD.esm\n"
        "[54:05] Saving Z:\\mnt\\nvme_4TB\\mods\\DynDOLOD_Output\\DynDOLOD.esp\n"
        "[54:06] Saving Z:\\mnt\\nvme_4TB\\mods\\DynDOLOD_Output\\Occlusion.esp\n");
    const QStringList dynOut = {QStringLiteral("DynDOLOD.esm"),
                                QStringLiteral("DynDOLOD.esp"),
                                QStringLiteral("Occlusion.esp"), QStringLiteral("meshes"),
                                QStringLiteral("textures")};
    j                        = judge(dyn, dynOk, dynOut, 0, false, false);
    check("DynDOLOD: the Saving lines outrank a timestamped Error line",
          j.verdict == Verdict::Success, j.reason);
    j = judge(dyn, dynOk,
              {QStringLiteral("DynDOLOD.esm"), QStringLiteral("DynDOLOD.esp"),
               QStringLiteral("meshes")},
              0, false, false);
    check("Occlusion.esp is optional", j.verdict == Verdict::Success, j.reason);
    j = judge(dyn, dynOk, dynOut, 1, false, false);
    check("a non-zero exit does not undo a completed run", j.verdict == Verdict::Success,
          j.reason);

    // The session that stopped DynDOLOD, with the per-record notes above it.
    const QString dynHalt = QStringLiteral(
        "DynDOLOD 3.0 Alpha-222 x64 - Skyrim Special Edition (SSE) (AEA1C76C) starting "
        "session 2026-12-16 11:37:48\n"
        "<Error: Deleted reference Update.esm [REFR:000C8701] (in "
        "FrostflowLighthouseExterior01 [CELL:00008F29])>\n"
        "<Error: Deleted reference Dawnguard.esm [REFR:000EF171] (in BthalftExterior01 "
        "[CELL:00009857])>\n"
        "Large reference bugs workarounds: disabled (DynDOLOD.DLL: NG, Scripts: NG, "
        "Deleted references: yes)\n"
        "Error: Deleted large references found. The following plugins need to be cleaned "
        "with xEdit QuickAutoClean: Update.esm, Dawnguard.esm\n");
    j = judge(dyn, dynHalt, {}, 0, false, false);
    check("the halting error is the failure", j.verdict == Verdict::Failed, j.reason);
    check("and the evidence is that line, not the per-record notes",
          j.evidence.size() == 1 && j.evidence.first().startsWith(QStringLiteral(
                                        "Error: Deleted large references found")),
          joined(j.evidence));

    const QString dynNotes =
        QStringLiteral("DynDOLOD starting session 2026-12-16 11:37:48\n"
                       "<Error: Deleted reference Update.esm [REFR:000C8701]>\n");
    j = judge(dyn, dynNotes, dynOut, 0, false, false);
    check("notes alone, output present, exit 0 -> Uncertain (the caller asks)",
          j.verdict == Verdict::Uncertain, j.reason);
    j = judge(dyn, dynNotes, dynOut, 3, false, false);
    check("notes alone, output present, exit 3 -> Failed", j.verdict == Verdict::Failed,
          j.reason);
    j = judge(dyn, dynNotes, {}, 0, false, false);
    check("no completion and no output -> Failed naming what is missing",
          j.verdict == Verdict::Failed &&
              j.evidence.contains(QStringLiteral("DynDOLOD.esm")),
          j.reason);
    j = judge(dyn, QString(), {}, 0, true, false);
    check("a crash with nothing else is the reason",
          j.verdict == Verdict::Failed && j.reason.contains(QStringLiteral("crash")),
          j.reason);

    const QString qacOk = QStringLiteral("SSEEdit 4.0.4 (Quick Auto Clean) (103758D4) "
                                         "starting session 2026-12-16 11:44:56\n"
                                         "[00:00] Quick Clean mode finished.\n"
                                         "[00:05] Background Loader: finished\n");
    j                   = judge(qac, qacOk, {}, 0, false, false);
    check("QuickAutoClean: 'Quick Clean mode finished' is completion",
          j.verdict == Verdict::Success, j.reason);
    j = judge(qac,
              QStringLiteral(
                  "SSEEdit starting session\n[00:00] Background Loader: starting...\n"),
              {}, 0, false, false);
    check("QuickAutoClean without it is Uncertain (the plugin gets rescanned anyway)",
          j.verdict == Verdict::Uncertain, j.reason);

    Preset custom;
    custom.kind = Kind::Custom;
    j           = judge(custom, QString(), {}, 0, false, false);
    check("a custom exe is judged by its exit code: 0", j.verdict == Verdict::Success,
          j.reason);
    j = judge(custom, QString(), {}, 2, false, false);
    check("a custom exe is judged by its exit code: 2", j.verdict == Verdict::Failed,
          j.reason);

    check(
        "a marker with '*' matches in order, without case",
        lineMatches(QStringLiteral("[54:02] Saving Z:\\x\\DynDOLOD_Output\\DynDOLOD.esm"),
                    QStringLiteral("saving *\\dyndolod.esm")) &&
            !lineMatches(
                QStringLiteral("[54:02] Saving Z:\\x\\DynDOLOD_Output\\DynDOLOD.esm"),
                QStringLiteral("Saving *\\DynDOLOD.esp")));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testWinePaths();
    testPrefixResolution();
    testCommands();
    testPresets();
    testVerdicts();
    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
