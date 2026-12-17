// LodFlow over a FakeShell: a tool's output folder made a row, and a tool run
// driven end to end with a shell script standing in for proton.
//
// The folder shapes are the ones the user made by hand on 2026-12-16:
// TexGen_Output appearing in the mod library while the tool ran, then a row
// for it, ticked, at the bottom. The verdict shapes are TexGen's log line and
// its textures/ output.

#include "lod_flow.h"

#include "deploy_flow.h"
#include "lod_preflight.h"
#include "plugin_bytes.h"
#include "settings.h"
#include "user_state_paths.h"
#include "tool_presets.h"
#include "translator.h"
#include "wine_path.h"

#include "fake_shell.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <functional>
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

QString readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

ModEntry modRow(const QString &path, bool checked)
{
    ModEntry e      = ModEntry::named(QFileInfo(path).fileName());
    e.modPath       = path;
    e.installStatus = 1;
    e.checked       = checked;
    return e;
}

// A stand-in for proton: records its arguments and environment, then acts
// like TexGen would in one of three moods. It finds the output folder in the
// -o:Z:\... switch, as the real tool does.
enum class Mood { Finishes, NoLogLine, Fails };
QString fakeProton(const QString &dir, const QString &ranFile, Mood mood)
{
    const QString path = dir + QStringLiteral("/proton");
    QString       body =
        QStringLiteral("#!/bin/sh\n"
                       "echo \"$* | $STEAM_COMPAT_DATA_PATH | $SteamAppId\" >> '%1'\n"
                       "exedir=$(dirname \"$2\")\n"
                       "out=\n"
                       "for a in \"$@\"; do case \"$a\" in -o:Z:*) out=$(printf '%s' "
                       "\"$a\" | sed 's/^-o:Z://; s#\\\\#/#g') ;; esac; done\n")
            .arg(ranFile);
    switch (mood) {
    case Mood::Finishes:
        body +=
            QStringLiteral("mkdir -p \"$out/textures/terrain/lodgen\" \"$exedir/Logs\"\n"
                           "printf 'TexGen 3.0 Alpha-222 x64 - Skyrim Special Edition "
                           "(SSE) starting session 2026-12-16 11:29:17\\n"
                           "[01:59] TexGen completed successfully\\n' >> "
                           "\"$exedir/Logs/TexGen_SSE_log.txt\"\n"
                           "exit 0\n");
        break;
    case Mood::NoLogLine:
        body += QStringLiteral("mkdir -p \"$out/textures\"\nexit 0\n");
        break;
    case Mood::Fails:
        body += QStringLiteral("exit 1\n");
        break;
    }
    writeFile(path, body, /*executable=*/true);
    return path;
}

struct Rig {
    QTemporaryDir  tmp;
    QString        root, mods, tools, ran;
    FakeShell      shell;
    DeployFlow     deploy{shell};
    LodFlow        flow{shell, deploy};
    int            started = 0, finished = 0;
    QStringList    uncertainAsked, deployAsked;
    LodFlow::YesNo uncertainAnswer = LodFlow::YesNo::No;
    LodFlow::YesNo deployAnswer    = LodFlow::YesNo::No;

    explicit Rig(Mood mood)
    {
        root  = QFileInfo(tmp.path()).canonicalFilePath();
        mods  = root + QStringLiteral("/mods");
        tools = root + QStringLiteral("/DynDOLOD");
        ran   = root + QStringLiteral("/ran.txt");
        QDir().mkpath(mods);
        QDir().mkpath(tools);
        shell.gameId       = QStringLiteral("skyrimanniversaryedition");
        shell.modsDirValue = mods;
        QObject::connect(&flow, &LodFlow::toolStarted,
                         [this](const QString &) { ++started; });
        QObject::connect(&flow, &LodFlow::toolFinished, [this] { ++finished; });
        flow.setUncertainQuestion([this](const QString &label) {
            uncertainAsked << label;
            return uncertainAnswer;
        });
        flow.setDeployQuestion([this](const QString &folder) {
            deployAsked << folder;
            return deployAnswer;
        });
        prefix.appId        = QStringLiteral("489830");
        prefix.compatdata   = root + QStringLiteral("/compatdata/489830");
        prefix.runner       = fakeProton(root, ran, mood);
        prefix.steamClient  = root + QStringLiteral("/steam");
        prefix.runnerExists = true;
    }

    proton_tools::Prefix prefix;

    LodFlow::Context context() const
    {
        LodFlow::Context c;
        c.gameId           = shell.gameId;
        c.dataDir          = root + QStringLiteral("/Data");
        c.modsDir          = mods;
        c.prefix           = prefix;
        c.paths.dataDir    = c.dataDir;
        c.paths.modsDir    = mods;
        c.paths.toolDir    = tools;
        c.paths.scratchDir = root + QStringLiteral("/scratch");
        return c;
    }

    LodFlow::Run texgenRun() const
    {
        const tool_presets::Preset *texgen =
            tool_presets::find(tool_presets::Kind::TexGen);
        LodFlow::Run run;
        run.preset    = texgen;
        run.label     = QStringLiteral("TexGen");
        run.exePath   = tools + QStringLiteral("/TexGenx64.exe");
        run.args      = tool_presets::arguments(*texgen, shell.gameId, context().paths);
        run.outputDir = tool_presets::outputDir(*texgen, context().paths);
        run.logPath   = tool_presets::logPath(*texgen, context().paths, shell.gameId);
        return run;
    }

    int rowsFor(const QString &path) const
    {
        int n = 0;
        for (const ModEntry &e : shell.modelStore.all())
            if (QDir::cleanPath(e.modPath) == QDir::cleanPath(path)) ++n;
        return n;
    }
    const ModEntry &last() const
    {
        return shell.modelStore.at(shell.modelStore.count() - 1);
    }
};

void testRegisterOutput()
{
    std::cout
        << "\n[lod_flow: a tool's output folder becomes a ticked row at the bottom]\n";
    Rig           rig(Mood::Finishes);
    const QString out = rig.mods + QStringLiteral("/TexGen_Output");

    check("a folder that is not there makes no row",
          !rig.flow.registerOutput(out) && rig.shell.modelStore.count() == 0);

    rig.shell.modelStore.append(modRow(rig.mods + QStringLiteral("/A"), true));
    rig.shell.modelStore.append(modRow(rig.mods + QStringLiteral("/B"), true));
    QDir().mkpath(out);
    check("a new folder is installed as a row",
          rig.flow.registerOutput(out) && rig.shell.installedFolders == QStringList{out});
    check("it is the last row and ticked",
          rig.last().modPath == out && rig.last().checked);
    check("exactly one row for it", rig.rowsFor(out) == 1);

    // The user already had a row for it, unticked, in the middle.
    Rig           rig2(Mood::Finishes);
    const QString out2 = rig2.mods + QStringLiteral("/DynDOLOD_Output");
    QDir().mkpath(out2);
    rig2.shell.modelStore.append(modRow(rig2.mods + QStringLiteral("/A"), true));
    rig2.shell.modelStore.append(modRow(out2, false));
    rig2.shell.modelStore.append(modRow(rig2.mods + QStringLiteral("/B"), true));
    const int savesBefore = rig2.shell.saves;
    check("an existing row is reused",
          rig2.flow.registerOutput(out2) && rig2.shell.installedFolders.isEmpty());
    check("ticked and moved to the bottom",
          rig2.last().modPath == out2 && rig2.last().checked);
    check("still one row, the list saved",
          rig2.rowsFor(out2) == 1 && rig2.shell.saves > savesBefore);
    check("the other rows kept their order",
          rig2.shell.modelStore.at(0).modPath.endsWith(QStringLiteral("/A")) &&
              rig2.shell.modelStore.at(1).modPath.endsWith(QStringLiteral("/B")));

    // Adoption got there first: the same folder with a trailing slash spelling.
    Rig           rig3(Mood::Finishes);
    const QString out3 = rig3.mods + QStringLiteral("/TexGen_Output");
    QDir().mkpath(out3);
    rig3.shell.modelStore.append(modRow(rig3.mods + QStringLiteral("/A"), true));
    rig3.shell.modelStore.append(modRow(out3 + QLatin1Char('/'), false));
    check("a differently spelled path is the same row", rig3.flow.registerOutput(out3) &&
                                                            rig3.rowsFor(out3) == 1 &&
                                                            rig3.last().checked);
}

void testRunTool()
{
    std::cout << "\n[lod_flow: a run through the fake proton]\n";
    Rig                       rig(Mood::Finishes);
    const LodFlow::Run        run = rig.texgenRun();
    const tool_runner::Result r   = rig.flow.runTool(rig.context(), run);

    check("started and finished once each", rig.started == 1 && rig.finished == 1);
    check("the verdict is Success", r.judgement.verdict == tool_presets::Verdict::Success,
          r.judgement.reason);
    const QString recorded = readFile(rig.ran);
    check("proton was told to run the exe with the preset's switches",
          recorded.startsWith(QStringLiteral("run ") + run.exePath +
                              QStringLiteral(" -sse -d:Z:")),
          recorded);
    check("with the prefix in its environment",
          recorded.contains(QStringLiteral("| ") + rig.prefix.compatdata +
                            QStringLiteral(" | 489830")),
          recorded);
    check("the output folder was found",
          r.outputsPresent.contains(QStringLiteral("textures")) &&
              r.outputsPresent.contains(QStringLiteral("textures/terrain/lodgen")));
    check("the log was read",
          r.logText.contains(QStringLiteral("TexGen completed successfully")));
    check("the output lands in the mod library",
          QDir(rig.mods + QStringLiteral("/TexGen_Output/textures")).exists());

    // A log from an earlier session is moved aside before the run, so its
    // completion line cannot be mistaken for this run's.
    Rig stale(Mood::NoLogLine);
    writeFile(stale.tools + QStringLiteral("/Logs/TexGen_SSE_log.txt"),
              QStringLiteral("TexGen starting session 2026-12-15\n[01:59] TexGen "
                             "completed successfully\n"));
    const tool_runner::Result r2 = stale.flow.runTool(stale.context(), stale.texgenRun());
    check("an old completion line does not count",
          r2.judgement.verdict == tool_presets::Verdict::Uncertain, r2.judgement.reason);
    check("the old log was moved aside",
          QFileInfo::exists(stale.tools +
                            QStringLiteral("/Logs/TexGen_SSE_log.txt.previous")));
}

void testFollowUp()
{
    std::cout << "\n[lod_flow: what follows a run]\n";
    {
        // The deploy question is answered No: a Yes would run the real
        // deploy over this shell, which is DeployFlow's own test's business.
        Rig rig(Mood::Finishes);
        rig.flow.runAndFollowUp(rig.context(), rig.texgenRun());
        check("success: the output folder is a ticked row at the bottom",
              rig.shell.modelStore.count() == 1 && rig.last().checked &&
                  rig.last().modPath.endsWith(QStringLiteral("/TexGen_Output")));
        check("and a deploy was offered, naming the folder",
              rig.deployAsked == QStringList{QStringLiteral("TexGen_Output")});
        check("no report for a success", rig.shell.reports.isEmpty());
    }
    {
        Rig rig(Mood::Fails);
        rig.flow.runAndFollowUp(rig.context(), rig.texgenRun());
        check("failure: no row",
              rig.shell.modelStore.count() == 0 && rig.shell.installedFolders.isEmpty());
        check("failure: a report with the tool's name",
              rig.shell.reports.size() == 1 &&
                  rig.shell.reports.first().first ==
                      T(Tk::tools_failed_title).arg(QStringLiteral("TexGen")),
              rig.shell.reports.isEmpty() ? QString() : rig.shell.reports.first().first);
        check("nothing was asked",
              rig.deployAsked.isEmpty() && rig.uncertainAsked.isEmpty());
    }
    {
        Rig rig(Mood::NoLogLine);
        rig.uncertainAnswer = LodFlow::YesNo::No;
        rig.flow.runAndFollowUp(rig.context(), rig.texgenRun());
        check("uncertain: the question is asked",
              rig.uncertainAsked == QStringList{QStringLiteral("TexGen")});
        check("answered No: a failure report and no row",
              rig.shell.reports.size() == 1 && rig.shell.modelStore.count() == 0);
    }
    {
        Rig rig(Mood::NoLogLine);
        rig.uncertainAnswer = LodFlow::YesNo::Yes;
        rig.flow.runAndFollowUp(rig.context(), rig.texgenRun());
        check("answered Yes: registered as a success",
              rig.shell.modelStore.count() == 1 && rig.last().checked &&
                  rig.deployAsked.size() == 1);
    }
    {
        // Registration declined: the output is still judged, but a success is
        // just a status line.
        Rig          rig(Mood::Finishes);
        LodFlow::Run run   = rig.texgenRun();
        run.registerOutput = false;
        rig.flow.runAndFollowUp(rig.context(), run);
        check("registration declined: nothing registered, nothing asked",
              rig.shell.modelStore.count() == 0 && rig.deployAsked.isEmpty() &&
                  !rig.shell.statuses.isEmpty());
    }
}

void testHelpers()
{
    std::cout << "\n[lod_flow: the small helpers]\n";
    QTemporaryDir tmp;
    writeFile(tmp.filePath(QStringLiteral("dyndolod/texgenx64.exe")),
              QStringLiteral("MZ"));
    writeFile(tmp.filePath(QStringLiteral("dyndolod/DynDOLODx64.exe")),
              QStringLiteral("MZ"));
    const QString found = LodFlow::firstExistingExe(
        tmp.filePath(QStringLiteral("dyndolod")),
        {QStringLiteral("TexGenx64.exe"), QStringLiteral("TexGen.exe")});
    check("the exe is found however it is cased",
          found.endsWith(QStringLiteral("/texgenx64.exe")), found);
    check("nothing is found in an empty folder",
          LodFlow::firstExistingExe(QString(), {QStringLiteral("x.exe")}).isEmpty() &&
              LodFlow::firstExistingExe(tmp.filePath(QStringLiteral("none")),
                                        {QStringLiteral("x.exe")})
                  .isEmpty());
    check("TexGen and DynDOLOD share one remembered folder",
          LodFlow::toolDirKey(*tool_presets::find(tool_presets::Kind::TexGen)) ==
                  QStringLiteral("dyndolod") &&
              LodFlow::toolDirKey(*tool_presets::find(tool_presets::Kind::DynDOLOD)) ==
                  QStringLiteral("dyndolod") &&
              LodFlow::toolDirKey(*tool_presets::find(
                  tool_presets::Kind::XEditQuickAutoClean)) == QStringLiteral("xedit"));
}


// A TES4 plugin with master Skyrim.esm and `dirty` deleted REFRs overriding
// it (index 00) in an exterior cell: the shape DynDOLOD stops on.
QByteArray syntheticPlugin(int dirty)
{
    auto put32 = [](QByteArray &b, quint32 v) {
        b.append(char(v & 0xff));
        b.append(char((v >> 8) & 0xff));
        b.append(char((v >> 16) & 0xff));
        b.append(char((v >> 24) & 0xff));
    };
    auto group = [&](const char *label, quint32 type, const QByteArray &children) {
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
        put32(body, 0x2000 + quint32(i));
        body.append(QByteArray(8, '\0'));
    }
    QByteArray cellRec;
    cellRec.append("CELL", 4);
    put32(cellRec, 0);
    put32(cellRec, 0);
    put32(cellRec, 0x8F29);
    cellRec.append(QByteArray(8, '\0'));
    QByteArray wrec;
    wrec.append("WRLD", 4);
    put32(wrec, 0);
    put32(wrec, 0);
    put32(wrec, 0x3C);
    wrec.append(QByteArray(8, '\0'));
    const QByteArray cell = cellRec + group("\0\0\0\0", 6, group("\0\0\0\0", 9, body));
    const QByteArray top  = group(
        "WRLD", 0,
        wrec + group("\0\0\0\0", 1, group("\0\0\0\0", 4, group("\0\0\0\0", 5, cell))));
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

// Spin the event loop until `done` or the time is up.
bool waitFor(const std::function<bool()> &done, int ms = 8000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    return done();
}

// The pre-flight's world: a game with its four masters, a library with the
// two DynDOLOD mods, a tool folder, and the flow's questions answered here.
struct PreRig {
    QTemporaryDir                  tmp;
    QString                        root, game, data, mods, tools, resources, dllNg;
    FakeShell                      shell;
    DeployFlow                     deploy{shell};
    LodFlow                        flow{shell, deploy};
    QList<lod_preflight::Findings> asked;
    QStringList                    rendered;
    std::function<LodFlow::PreflightAnswer(int)> answer; // by question number
    int                                          passed = 0;

    PreRig(bool dirtyUpdate, bool dllNgAbove)
    {
        root      = QFileInfo(tmp.path()).canonicalFilePath();
        game      = root + QStringLiteral("/steamapps/common/Skyrim Special Edition");
        data      = game + QStringLiteral("/Data");
        mods      = root + QStringLiteral("/mods");
        tools     = root + QStringLiteral("/DynDOLOD");
        resources = mods + QStringLiteral("/DynDOLOD Resources SE 3");
        dllNg     = mods + QStringLiteral("/DynDOLOD DLL NG and Scripts 3");
        QDir().mkpath(data);
        writeFile(game + QStringLiteral("/SkyrimSE.exe"), QStringLiteral("MZ"));
        for (const char *m :
             {"Update.esm", "Dawnguard.esm", "HearthFires.esm", "Dragonborn.esm"}) {
            QFile f(data + QLatin1Char('/') + QLatin1String(m));
            if (f.open(QIODevice::WriteOnly))
                f.write(syntheticPlugin(
                    dirtyUpdate && QLatin1String(m) == QLatin1String("Update.esm") ? 2
                                                                                   : 0));
        }
        writeFile(resources + QStringLiteral("/Meshes/DynDOLOD/lod/version.ini"),
                  QStringLiteral("x"));
        writeFile(resources + QStringLiteral("/Scripts/SHESON_DynDOLOD_Master.pex"),
                  QStringLiteral("x"));
        writeFile(dllNg + QStringLiteral("/SKSE/Plugins/DynDOLOD.DLL"),
                  QStringLiteral("MZ"));
        writeFile(dllNg + QStringLiteral("/Scripts/SHESON_DynDOLOD_Master.pex"),
                  QStringLiteral("x"));
        writeFile(tools + QStringLiteral("/TexGenx64.exe"), QStringLiteral("MZ"));
        writeFile(tools + QStringLiteral("/DynDOLODx64.exe"), QStringLiteral("MZ"));

        shell.gameId       = QStringLiteral("skyrimanniversaryedition");
        shell.modsDirValue = mods;
        if (dllNgAbove) {
            shell.modelStore.append(modRow(dllNg, true));
            shell.modelStore.append(modRow(resources, true));
        } else {
            shell.modelStore.append(modRow(resources, true));
            shell.modelStore.append(modRow(dllNg, true));
        }
        QSettings().clear();
        Settings::setDataDir(shell.gameId, data);
        Settings::setToolDir(shell.gameId, QStringLiteral("dyndolod"), tools);

        proton_tools::Prefix prefix;
        prefix.appId        = QStringLiteral("489830");
        prefix.compatdata   = root + QStringLiteral("/compatdata/489830");
        prefix.runner       = root + QStringLiteral("/proton");
        prefix.steamClient  = root + QStringLiteral("/steam");
        prefix.runnerExists = true;
        flow.setPrefixResolver(
            [prefix](const QString &, const QString &) { return prefix; });
        flow.setGameRunningProbe([](const QString &) { return false; });
        flow.setPreflightQuestion(
            [this](const lod_preflight::Findings &f, const QString &text) {
                asked << f;
                rendered << text;
                return answer ? answer(asked.size()) : LodFlow::PreflightAnswer::Cancel;
            });
        QObject::connect(&flow, &LodFlow::preflightPassed, [this] { ++passed; });
    }
    ~PreRig() { QSettings().clear(); }

    // Deployed once: a manifest beside the test binary, removed afterwards.
    QString markDeployed()
    {
        const QString manifest =
            resolveUserStatePath(QStringLiteral("deploy_manifest_modlist.json"));
        writeFile(manifest, QStringLiteral("{}"));
        return manifest;
    }
};

const lod_preflight::Finding *findKind(const lod_preflight::Findings &f,
                                       lod_preflight::Kind            k)
{
    for (const lod_preflight::Finding &fi : f.items)
        if (fi.kind == k) return &fi;
    return nullptr;
}

void testPreflight()
{
    std::cout << "\n[lod_flow: the pre-flight, its report and its fixes]\n";
    using lod_preflight::Kind;
    {
        PreRig rig(/*dirtyUpdate=*/true, /*dllNgAbove=*/true);
        rig.shell.loadOrderValue = {QStringLiteral("Ulvenwald.esp"),
                                    QStringLiteral("Nature of the Wild Lands.esp")};
        rig.answer               = [](int n) {
            return n == 1 ? LodFlow::PreflightAnswer::Fix
                                        : LodFlow::PreflightAnswer::Cancel;
        };
        rig.flow.onGenerateLods();
        check("the report came, twice (once after the fix)",
              waitFor([&] { return rig.asked.size() == 2; }),
              QString::number(rig.asked.size()));
        if (rig.asked.size() < 2) return;
        const lod_preflight::Findings &first = rig.asked.at(0);
        check("DLL NG above Resources is the first fixable blocker",
              first.firstFixable() &&
                  first.firstFixable()->kind == Kind::DllNgScriptsLose &&
                  first.firstFixable()->targetPath == rig.resources);
        check("Update.esm's deleted references were found",
              findKind(first, Kind::DeletedReferences) &&
                  findKind(first, Kind::DeletedReferences)
                      ->detail.first()
                      .startsWith(QStringLiteral("Update.esm\t2\t2\t")));
        check("never deployed, and the two tree overhauls, are reported",
              findKind(first, Kind::NeverDeployed) &&
                  findKind(first, Kind::TreeOverhaulsClash));
        const bool translated = T(Tk::lod_pf_scanned).contains(QLatin1Char('%'));
        check("the rendered report names the scanned masters",
              translated
                  ? rig.rendered.first().contains(QStringLiteral("Update.esm")) &&
                        rig.rendered.first().contains(QStringLiteral("Dragonborn.esm"))
                  : rig.rendered.first().contains(QStringLiteral("lod_pf_scanned")),
              rig.rendered.first());
        check("the fix moved DLL NG below Resources",
              rig.shell.modelStore.at(0).modPath == rig.resources &&
                  rig.shell.modelStore.at(1).modPath == rig.dllNg);
        check("the second report no longer has that finding",
              !findKind(rig.asked.at(1), Kind::DllNgScriptsLose) &&
                  findKind(rig.asked.at(1), Kind::DeletedReferences));
        check("cancelled: nothing passed", rig.passed == 0);
    }
    {
        PreRig        rig(/*dirtyUpdate=*/false, /*dllNgAbove=*/false);
        const QString manifest = rig.markDeployed();
        rig.answer             = [](int) { return LodFlow::PreflightAnswer::Continue; };
        rig.flow.onGenerateLods();
        check("a clean setup reports once",
              waitFor([&] { return rig.asked.size() == 1; }));
        if (!rig.asked.isEmpty()) {
            check("with no findings", rig.asked.first().empty(), rig.rendered.first());
            check("and the all-clear in the text",
                  rig.rendered.first().contains(T(Tk::lod_preflight_clean)));
        }
        check("Continue passes the pre-flight",
              rig.passed == 1 && !rig.shell.statuses.isEmpty());
        QFile::remove(manifest);
    }
    {
        // No tool folder set: the picker is asked and its answer remembered.
        PreRig        rig(false, false);
        const QString manifest = rig.markDeployed();
        Settings::setToolDir(rig.shell.gameId, QStringLiteral("dyndolod"), QString());
        QStringList picks;
        rig.flow.setToolFolderPicker([&](const QString &current) {
            picks << current;
            return rig.tools;
        });
        rig.answer = [](int n) {
            return n == 1 ? LodFlow::PreflightAnswer::Fix
                          : LodFlow::PreflightAnswer::Continue;
        };
        rig.flow.onGenerateLods();
        check("asked twice: before and after the folder was picked",
              waitFor([&] { return rig.asked.size() == 2; }));
        if (rig.asked.size() == 2) {
            check("the first report wants the folder",
                  rig.asked.first().firstFixable() &&
                      rig.asked.first().firstFixable()->kind == Kind::ToolFolderMissing);
            check("the picker was asked once, from nothing",
                  picks == QStringList{QString()});
            check("the folder is remembered",
                  Settings::toolDir(rig.shell.gameId, QStringLiteral("dyndolod")) ==
                      rig.tools);
            check("the second report is clean and passes",
                  rig.asked.at(1).empty() && rig.passed == 1);
        }
        QFile::remove(manifest);
    }
}
} // namespace

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("nerevarine-test");
    QCoreApplication::setApplicationName("lod-flow-test");
    QStandardPaths::setTestModeEnabled(true);
    // English when the translations are where a build puts them (one
    // directory up from the tests); the report checks allow for bare keys.
    Translator::init(QStringLiteral("english"));

    testRegisterOutput();
    testRunTool();
    testFollowUp();
    testHelpers();
    testPreflight();
    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
