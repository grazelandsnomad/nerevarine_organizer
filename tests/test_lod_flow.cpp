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
#include "plugin_deleted.h"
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
#include <QDateTime>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <algorithm>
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
                       "printf '%s\\n' \"$* | $STEAM_COMPAT_DATA_PATH | $SteamAppId\" >> '%1'\n"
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
          rig.flow.registerOutput(out) == LodFlow::Registered::Missing &&
              rig.shell.modelStore.count() == 0);

    rig.shell.modelStore.append(modRow(rig.mods + QStringLiteral("/A"), true));
    rig.shell.modelStore.append(modRow(rig.mods + QStringLiteral("/B"), true));
    QDir().mkpath(out);
    check("a new folder is installed as a row",
          rig.flow.registerOutput(out) == LodFlow::Registered::Added &&
              rig.shell.installedFolders == QStringList{out});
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
          rig2.flow.registerOutput(out2) == LodFlow::Registered::Reused &&
              rig2.shell.installedFolders.isEmpty());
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
    check("a differently spelled path is the same row",
          rig3.flow.registerOutput(out3) == LodFlow::Registered::Reused &&
              rig3.rowsFor(out3) == 1 && rig3.last().checked);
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

    // The report view does not wrap, so the report has to: the real list reads
    // 80 Creation Club masters, which joined on one line is a scrollbar.
    lod_preflight::Facts facts;
    for (int i = 0; i < 80; ++i)
        facts.scannedMasters << QStringLiteral("ccbgssse%1-averylongishname.esl")
                                    .arg(i, 3, 10, QLatin1Char('0'));
    facts.absentMasters << QStringLiteral("Dragonborn.esm");
    const QStringList lines = LodFlow::renderFindings({}, facts)
                                  .split(QLatin1Char('\n'));
    int longest = 0;
    for (const QString &l : lines) longest = std::max(longest, int(l.size()));
    check("no line of the report is wider than the window", longest <= 80,
          QString::number(longest));
    const int indented =
        int(std::count_if(lines.cbegin(), lines.cend(), [](const QString &l) {
            return l.startsWith(QStringLiteral("    ccbgssse"));
        }));
    check("and the names are all still there, indented under their heading",
          LodFlow::renderFindings({}, facts).contains(QStringLiteral("ccbgssse079")) &&
              indented > 1,
          QString::number(indented));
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
    proton_tools::Prefix                         prefix;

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

        prefix.appId        = QStringLiteral("489830");
        prefix.compatdata   = root + QStringLiteral("/compatdata/489830");
        prefix.runner       = root + QStringLiteral("/proton");
        prefix.steamClient  = root + QStringLiteral("/steam");
        prefix.runnerExists = true;
        flow.setPrefixResolver(
            [this](const QString &, const QString &) { return prefix; });
        flow.setGameRunningProbe([](const QString &) { return false; });
        flow.setToolLocator(
            [](const tool_locate::Request &) { return tool_locate::Candidate{}; });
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

    int rowsFor(const QString &path) const
    {
        int n = 0;
        for (const ModEntry &e : shell.modelStore.all())
            if (QDir::cleanPath(e.modPath) == QDir::cleanPath(path)) ++n;
        return n;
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
        rig.flow.setToolFolderPicker([&](const QString &current, const QString &) {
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
    {
        // No folder set, but one is found whose log names this Data folder:
        // stored and reported, the picker never asked.
        PreRig        rig(false, false);
        const QString manifest = rig.markDeployed();
        Settings::setToolDir(rig.shell.gameId, QStringLiteral("dyndolod"), QString());
        int picks = 0;
        rig.flow.setToolFolderPicker([&](const QString &, const QString &) {
            ++picks;
            return QString();
        });
        QList<tool_locate::Request> requests;
        rig.flow.setToolLocator([&](const tool_locate::Request &req) {
            requests << req;
            tool_locate::Candidate c;
            c.dir           = rig.tools;
            c.tier          = 3;
            c.log.present   = true;
            c.log.dataDir   = rig.data;
            c.log.outputDir = rig.mods + QStringLiteral("/DynDOLOD_Output");
            c.log.written   = QDateTime::currentDateTime();
            return c;
        });
        rig.answer = [](int) { return LodFlow::PreflightAnswer::Continue; };
        rig.flow.onGenerateLods();
        check("one report", waitFor([&] { return rig.asked.size() == 1; }));
        const tool_locate::Request req = requests.value(0);
        check("the request names the tool, the game and this Data folder",
              requests.size() == 1 && req.key == QStringLiteral("dyndolod") &&
                  req.dataDir == rig.data && req.gameTag == QStringLiteral("SSE") &&
                  req.exeCandidates.contains(QStringLiteral("DynDOLODx64.exe")) &&
                  req.alsoRequired.contains(QStringLiteral("TexGenx64.exe")) &&
                  req.logRelPath == QStringLiteral("Logs/DynDOLOD_SSE_log.txt") &&
                  req.shallowRoots.contains(rig.mods) && req.registryFile.isEmpty(),
              req.key + QLatin1Char(' ') + req.logRelPath + QLatin1Char(' ') +
                  req.shallowRoots.join(','));
        check("the folder is stored without asking",
              picks == 0 && Settings::toolDir(rig.shell.gameId,
                                              QStringLiteral("dyndolod")) == rig.tools);
        check("the report is clean and says where DynDOLOD was found and why",
              rig.asked.size() == 1 && rig.asked.first().empty() &&
                  rig.rendered.value(0).contains(rig.tools) &&
                  rig.rendered.value(0).contains(QStringLiteral("DynDOLOD_Output")) &&
                  rig.passed == 1,
              rig.rendered.value(0));
        QFile::remove(manifest);
    }
    {
        // Two folders with the exes and no log: a suggestion, not a fact.
        // Nothing stored; the picker starts at the better one; both listed.
        PreRig        rig(false, false);
        const QString manifest = rig.markDeployed();
        Settings::setToolDir(rig.shell.gameId, QStringLiteral("dyndolod"), QString());
        const QString other = rig.root + QStringLiteral("/old/DynDOLOD");
        QStringList   picks;
        rig.flow.setToolFolderPicker([&](const QString &current, const QString &) {
            picks << current;
            return rig.tools;
        });
        int looked = 0;
        rig.flow.setToolLocator([&](const tool_locate::Request &) {
            ++looked;
            tool_locate::Candidate c;
            c.dir  = rig.tools;
            c.tier = 1;
            c.alternatives << other;
            return c;
        });
        rig.answer = [](int n) {
            return n == 1 ? LodFlow::PreflightAnswer::Fix
                          : LodFlow::PreflightAnswer::Continue;
        };
        rig.flow.onGenerateLods();
        check("asked twice: the suggestion, then the pick",
              waitFor([&] { return rig.asked.size() == 2; }));
        if (rig.asked.size() == 2) {
            const lod_preflight::Finding *f = rig.asked.first().firstFixable();
            check("the first report wants the folder and lists both candidates",
                  f && f->kind == Kind::ToolFolderMissing &&
                      f->detail == QStringList{rig.tools, other},
                  f ? f->detail.join(',') : QString());
            check("the report shows them under their heading",
                  rig.rendered.value(0).contains(T(Tk::lod_pf_tool_folder_candidates)) &&
                      rig.rendered.value(0).contains(other));
            check("the picker started at the suggestion", picks == QStringList{rig.tools},
                  picks.join(','));
            check("the pick is remembered, looked for only once, and the second report "
                  "passes",
                  Settings::toolDir(rig.shell.gameId, QStringLiteral("dyndolod")) ==
                          rig.tools &&
                      looked == 1 && rig.asked.at(1).empty() && rig.passed == 1);
        }
        QFile::remove(manifest);
    }
}

// The whole wizard over a scratch game: a stand-in proton that plays TexGen
// and DynDOLOD, a real DeployFlow deploying into the scratch Data/, and the
// list and Plugins.txt read back at the end.
//
// `staleRel` plays TexGen's own refusal: a Data-relative path that, if it is
// still in the game folder when TexGen starts, makes it log the message of
// 2026-12-18 and exit instead of generating. Empty = no check.
QString fakeProtonForBoth(const QString &dir, const QString &templatePlugin,
                          const QString &ranFile, const QString &staleRel = {})
{
    const QString path = dir + QStringLiteral("/proton");
    writeFile(
        path,
        QStringLiteral(
            "#!/bin/sh\n"
            "printf '%s\\n' \"$*\" >> '%1'\n"
            "exedir=$(dirname \"$2\")\n"
            "out=\n"
            "data=\n"
            "for a in \"$@\"; do case \"$a\" in -o:Z:*) out=$(printf '%s' \"$a\" | "
            "sed 's/^-o:Z://; s#\\\\#/#g') ;; -d:Z:*) data=$(printf '%s' \"$a\" | "
            "sed 's/^-d:Z://; s#\\\\#/#g') ;; esac; done\n"
            "mkdir -p \"$exedir/Logs\"\n"
            "case \"$(basename \"$2\")\" in\n"
            "  TexGenx64.exe)\n"
            "    if [ -n '%3' ] && [ -e \"$data/%3\" ]; then printf 'TexGen starting "
            "session\\nError: Found stitched object LOD textures from earlier TexGen "
            "generation installed in game folder.\\n' >> "
            "\"$exedir/Logs/TexGen_SSE_log.txt\"; exit 1; fi\n"
            "    mkdir -p \"$out/textures/terrain/lodgen\"\n"
            "    : > \"$out/textures/terrain/lodgen/treepineforest01_0004b016.dds\"\n"
            "    printf 'TexGen starting session\\n[01:59] TexGen completed "
            "successfully\\n' >> \"$exedir/Logs/TexGen_SSE_log.txt\" ;;\n"
            "  DynDOLODx64.exe)\n"
            "    mkdir -p \"$out/meshes/terrain\" \"$out/textures\"\n"
            "    : > \"$out/meshes/terrain/tamriel.4.0.0.bto\"\n"
            "    cp '%2' \"$out/DynDOLOD.esm\"; cp '%2' \"$out/DynDOLOD.esp\"; cp "
            "'%2' \"$out/Occlusion.esp\"\n"
            "    printf 'DynDOLOD starting session\\n[54:02] User says \"Save and "
            "Exit\"\\n"
            "[54:02] Saving Z:\\\\x\\\\DynDOLOD_Output\\\\DynDOLOD.esm\\n[54:05] "
            "Saving Z:\\\\x\\\\DynDOLOD_Output\\\\DynDOLOD.esp\\n"
            "[54:06] Saving Z:\\\\x\\\\DynDOLOD_Output\\\\Occlusion.esp\\n' >> "
            "\"$exedir/Logs/DynDOLOD_SSE_log.txt\" ;;\n"
            "esac\n"
            "exit 0\n")
            .arg(ranFile, templatePlugin, staleRel),
        /*executable=*/true);
    return path;
}

void writeBytes(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(bytes);
}

void testWizard()
{
    std::cout << "\n[lod_flow: the whole wizard over a scratch game]\n";
    PreRig rig(/*dirtyUpdate=*/false, /*dllNgAbove=*/false);
    // The deploy needs the game's own master in Data/ (DynDOLOD's plugins name
    // it) and the prefix folder where Plugins.txt lives.
    writeBytes(rig.data + QStringLiteral("/Skyrim.esm"), syntheticPlugin(0));
    const QString templatePlugin = rig.root + QStringLiteral("/template.esp");
    writeBytes(templatePlugin, syntheticPlugin(0));
    const QString local =
        rig.root + QStringLiteral("/steamapps/compatdata/489830/pfx/drive_c/users/"
                                  "steamuser/AppData/Local/Skyrim Special Edition");
    writeFile(local + QStringLiteral("/Plugins.txt"), QStringLiteral("# header\r\n"));
    const QString manifest            = rig.markDeployed();
    const QString ran                 = rig.root + QStringLiteral("/ran.txt");
    rig.prefix.runner                 = fakeProtonForBoth(rig.root, templatePlugin, ran);
    const proton_tools::Prefix prefix = rig.prefix;
    rig.flow.setPrefixResolver(
        [prefix](const QString &, const QString &) { return prefix; });
    rig.answer = [](int) { return LodFlow::PreflightAnswer::Continue; };
    QStringList cleared;
    rig.flow.setClearOutputQuestion([&](const QString &folder) {
        cleared << folder;
        return LodFlow::YesNo::Yes;
    });
    // A stale TexGen_Output from an earlier run, as a row the user kept.
    const QString texOut = rig.mods + QStringLiteral("/TexGen_Output");
    writeFile(texOut + QStringLiteral("/textures/old.dds"), QStringLiteral("old"));
    rig.shell.modelStore.insertAt(0, modRow(texOut, false));
    int  wizardEnds = 0;
    bool wizardOk   = false;
    QObject::connect(&rig.flow, &LodFlow::wizardFinished, [&](bool ok) {
        ++wizardEnds;
        wizardOk = ok;
    });
    int toolRuns = 0;
    QObject::connect(&rig.flow, &LodFlow::toolStarted,
                     [&](const QString &) { ++toolRuns; });

    rig.flow.onGenerateLods();
    check("the wizard ran to its end", waitFor([&] { return wizardEnds == 1; }, 30000),
          QString::number(wizardEnds));
    check("and reports success", wizardOk);
    const QString ranText = readFile(ran);
    check("both tools ran, TexGen first",
          toolRuns == 2 && ranText.contains(QStringLiteral("TexGenx64.exe")) &&
              ranText.indexOf(QStringLiteral("TexGenx64.exe")) <
                  ranText.indexOf(QStringLiteral("DynDOLODx64.exe")),
          ranText);
    check("the stale TexGen_Output was emptied first, and only it",
          cleared == QStringList{QStringLiteral("TexGen_Output")} &&
              !QFileInfo::exists(texOut + QStringLiteral("/textures/old.dds")),
          cleared.join(','));
    const int n = rig.shell.modelStore.count();
    check("TexGen_Output and DynDOLOD_Output are the last two rows, ticked",
          n >= 4 && rig.shell.modelStore.at(n - 2).modPath == texOut &&
              rig.shell.modelStore.at(n - 2).checked &&
              rig.shell.modelStore.at(n - 1).modPath.endsWith(
                  QStringLiteral("/DynDOLOD_Output")) &&
              rig.shell.modelStore.at(n - 1).checked);
    check("the reused row made no twin", rig.rowsFor(texOut) == 1);
    check("TexGen's textures reached Data/",
          QFileInfo::exists(rig.data + QStringLiteral("/textures/terrain/lodgen")));
    check("DynDOLOD's plugins reached Data/",
          QFileInfo::exists(rig.data + QStringLiteral("/DynDOLOD.esm")) &&
              QFileInfo::exists(rig.data + QStringLiteral("/Occlusion.esp")));
    const QString plugins = readFile(local + QStringLiteral("/Plugins.txt"));
    check("Plugins.txt activates the three, the esm first",
          plugins.contains(QStringLiteral("*DynDOLOD.esm")) &&
              plugins.contains(QStringLiteral("*DynDOLOD.esp")) &&
              plugins.contains(QStringLiteral("*Occlusion.esp")) &&
              plugins.indexOf(QStringLiteral("*DynDOLOD.esm")) <
                  plugins.indexOf(QStringLiteral("*DynDOLOD.esp")),
          plugins);
    check(
        "the report names both rows and the plugins",
        !rig.shell.reports.isEmpty() &&
            rig.shell.reports.last().second.contains(QStringLiteral("DynDOLOD_Output")) &&
            rig.shell.reports.last().second.contains(QStringLiteral("DynDOLOD.esm")),
        rig.shell.reports.isEmpty() ? QString() : rig.shell.reports.last().second);
    check("the deploys ran quietly: one report in all", rig.shell.reports.size() == 1,
          QString::number(rig.shell.reports.size()));
    check("the load order was sorted with LOOT to finish", rig.shell.lootSorts == 1,
          QString::number(rig.shell.lootSorts));
    check("and the health check went into the report",
          !rig.shell.reports.isEmpty() &&
              rig.shell.reports.last().second.contains(T(Tk::lod_report_doctor_clean)),
          rig.shell.reports.isEmpty() ? QString() : rig.shell.reports.last().second);

    // The button's question: are these the LODs for this list?
    using LodState = LodFlow::LodState;
    check("the LODs are current for the list now",
          rig.flow.lodState() == LodState::Current);
    const QString lodRecord =
        resolveUserStatePath(QStringLiteral("lod_generated_modlist.fingerprint"));
    check("and the record sits beside the manifest", QFileInfo::exists(lodRecord));
    const QUuid resourcesRow = rig.shell.modelStore.rowId(0);
    rig.shell.setRowChecked(resourcesRow, false);
    check("a mod unticked: stale", rig.flow.lodState() == LodState::Stale);
    rig.shell.setRowChecked(resourcesRow, true);
    check("ticked again: current - the record is content, not time",
          rig.flow.lodState() == LodState::Current);
    rig.shell.loadOrderValue << QStringLiteral("Another.esp");
    check("the load order changed: stale", rig.flow.lodState() == LodState::Stale);
    rig.shell.loadOrderValue.removeLast();
    const QUuid dynRow = rig.shell.modelStore.rowId(rig.shell.modelStore.count() - 1);
    rig.shell.setRowChecked(dynRow, false);
    check("DynDOLOD_Output unticked: never - the LODs are not in the game",
          rig.flow.lodState() == LodState::Never);
    rig.shell.setRowChecked(dynRow, true);
    check("and back", rig.flow.lodState() == LodState::Current);
    int      emitted = 0;
    QString  lastTip;
    LodState lastState = LodState::Unsupported;
    QObject::connect(&rig.flow, &LodFlow::lodStateChanged,
                     [&](LodState st, const QString &tip) {
                         ++emitted;
                         lastState = st;
                         lastTip   = tip;
                     });
    rig.shell.settled = false;
    rig.flow.refreshLodState();
    check("no answer while the install probe has not settled", emitted == 0);
    rig.shell.settled = true;
    rig.flow.refreshLodState();
    check("refresh emits the state with its tooltip",
          emitted == 1 && lastState == LodState::Current &&
              lastTip == T(Tk::toolbar_generate_lods_tip_current));
    int deployStates = 0;
    QObject::connect(&rig.deploy, &DeployFlow::deployStateChanged,
                     [&] { ++deployStates; });
    rig.deploy.updateDeployHint();
    check("the deploy hint says it ran even without a banner", deployStates == 1);
    QFile::remove(lodRecord);

    QFile::remove(manifest);
    QFile::remove(
        resolveUserStatePath(QStringLiteral("deploy_manifest_modlist.fingerprint")));
    QDir(resolveUserStatePath(QStringLiteral("deploy_backup_modlist")))
        .removeRecursively();
}

void testWizardStopsOnAFailedTool()
{
    std::cout << "\n[lod_flow: the wizard stops where a tool fails]\n";
    PreRig        rig(false, false);
    const QString manifest = rig.markDeployed();
    rig.prefix.runner =
        fakeProton(rig.root, rig.root + QStringLiteral("/ran.txt"), Mood::Fails);
    const proton_tools::Prefix prefix = rig.prefix;
    rig.flow.setPrefixResolver(
        [prefix](const QString &, const QString &) { return prefix; });
    rig.answer      = [](int) { return LodFlow::PreflightAnswer::Continue; };
    int  wizardEnds = 0;
    bool wizardOk   = true;
    QObject::connect(&rig.flow, &LodFlow::wizardFinished, [&](bool ok) {
        ++wizardEnds;
        wizardOk = ok;
    });
    rig.flow.onGenerateLods();
    check("the wizard ended", waitFor([&] { return wizardEnds == 1; }, 30000));
    check("as a failure, with a report naming TexGen",
          !wizardOk && !rig.shell.reports.isEmpty() &&
              rig.shell.reports.last().first.contains(QStringLiteral("TexGen")));
    check("no output row was made",
          rig.rowsFor(rig.mods + QStringLiteral("/TexGen_Output")) == 0 &&
              rig.rowsFor(rig.mods + QStringLiteral("/DynDOLOD_Output")) == 0);
    check("Data/ was left alone",
          !QFileInfo::exists(rig.data + QStringLiteral("/textures")));
    QFile::remove(manifest);
}

// A manifest saying these Data-relative paths were deployed from `mod`, which
// is what lets the next deploy's diff take them back out of Data/.
QString markDeployedFiles(const QList<QPair<QString, QString>> &relsAndMods)
{
    QStringList files;
    for (const auto &rm : relsAndMods)
        files << QStringLiteral(
                     "{\"rel\":\"%1\",\"mod\":\"%2\",\"method\":\"hardlink\"}")
                     .arg(rm.first, rm.second);
    const QString path =
        resolveUserStatePath(QStringLiteral("deploy_manifest_modlist.json"));
    writeFile(path, QStringLiteral("{\"format\":\"nerevarine_deploy_manifest\","
                                   "\"version\":1,\"files\":[%1]}")
                        .arg(files.join(QLatin1Char(','))));
    return path;
}

// What the test rigs leave beside the test binary.
void clearDeployState()
{
    QFile::remove(resolveUserStatePath(QStringLiteral("deploy_manifest_modlist.json")));
    QFile::remove(
        resolveUserStatePath(QStringLiteral("deploy_manifest_modlist.fingerprint")));
    QFile::remove(
        resolveUserStatePath(QStringLiteral("lod_generated_modlist.fingerprint")));
    QDir(resolveUserStatePath(QStringLiteral("deploy_backup_modlist")))
        .removeRecursively();
}

// The failure of 2026-12-18: the output folder was emptied, but its files were
// still in Data/ when TexGen started, because the deploy that takes them out
// ran after the tool. The stand-in TexGen refuses exactly as the real one did,
// so this fails unless the clearing deploy happens first.
void testWizardTakesTheOldGenerationOutOfDataFirst()
{
    std::cout << "\n[lod_flow: the earlier generation leaves Data/ before TexGen "
                 "starts]\n";
    PreRig rig(/*dirtyUpdate=*/false, /*dllNgAbove=*/false);
    writeBytes(rig.data + QStringLiteral("/Skyrim.esm"), syntheticPlugin(0));
    const QString templatePlugin = rig.root + QStringLiteral("/template.esp");
    writeBytes(templatePlugin, syntheticPlugin(0));
    const QString local =
        rig.root + QStringLiteral("/steamapps/compatdata/489830/pfx/drive_c/users/"
                                  "steamuser/AppData/Local/Skyrim Special Edition");
    writeFile(local + QStringLiteral("/Plugins.txt"), QStringLiteral("# header\r\n"));

    // The earlier run's output: a ticked row, and its files in Data/.
    const QString texOut = rig.mods + QStringLiteral("/TexGen_Output");
    const QString stale =
        QStringLiteral("textures/DynDOLOD/lod/DynDOLOD_Tamriel.dds");
    writeFile(texOut + QLatin1Char('/') + stale, QStringLiteral("old"));
    writeFile(rig.data + QLatin1Char('/') + stale, QStringLiteral("old"));
    // A mod of the user's that ships an object LOD texture of its own: it stays
    // whatever the wizard does, so the run window has to say so.
    const QString bruma = rig.mods + QStringLiteral("/Beyond Skyrim Bruma");
    const QString shipped =
        QStringLiteral("textures/DynDOLOD/lod/DynDOLOD_BSHeartland.dds");
    writeFile(bruma + QLatin1Char('/') + shipped, QStringLiteral("mod"));
    writeFile(rig.data + QLatin1Char('/') + shipped, QStringLiteral("mod"));
    rig.shell.modelStore.append(modRow(bruma, true));
    rig.shell.modelStore.append(modRow(texOut, true));
    const QString manifest = markDeployedFiles(
        {{stale, QStringLiteral("TexGen_Output")},
         {shipped, QStringLiteral("Beyond Skyrim Bruma")}});

    const QString ran = rig.root + QStringLiteral("/ran.txt");
    rig.prefix.runner = fakeProtonForBoth(rig.root, templatePlugin, ran, stale);
    const proton_tools::Prefix prefix = rig.prefix;
    rig.flow.setPrefixResolver(
        [prefix](const QString &, const QString &) { return prefix; });
    rig.answer = [](int) { return LodFlow::PreflightAnswer::Continue; };
    QStringList cleared;
    rig.flow.setClearOutputQuestion([&](const QString &folder) {
        cleared << folder;
        return LodFlow::YesNo::Yes;
    });
    QList<QStringList> strayAsked;
    rig.flow.setStrayOutputQuestion([&](const QStringList &rels) {
        strayAsked << rels;
        return LodFlow::YesNo::No;
    });
    int  wizardEnds = 0;
    bool wizardOk   = false;
    QObject::connect(&rig.flow, &LodFlow::wizardFinished, [&](bool ok) {
        ++wizardEnds;
        wizardOk = ok;
    });

    rig.flow.onGenerateLods();
    check("the wizard ran to its end", waitFor([&] { return wizardEnds == 1; }, 30000),
          QString::number(wizardEnds));
    check("TexGen generated instead of stopping on the earlier output", wizardOk,
          rig.shell.reports.isEmpty() ? QString() : rig.shell.reports.last().second);
    check("the stale texture was gone from Data/ before TexGen read it",
          !QFileInfo::exists(rig.data + QLatin1Char('/') + stale));
    check("the output folder was emptied first", cleared == QStringList{
                                                     QStringLiteral("TexGen_Output")},
          cleared.join(','));
    check("the mod's own LOD texture stayed",
          QFileInfo::exists(rig.data + QLatin1Char('/') + shipped));
    check("and nothing was called stray: the list owns it", strayAsked.isEmpty(),
          strayAsked.isEmpty() ? QString() : strayAsked.first().join(','));
    check("the report says to answer Ignore if TexGen asks about it",
          !rig.shell.reports.isEmpty() &&
              rig.shell.reports.last().second.contains(QStringLiteral("Ignore")),
          rig.shell.reports.isEmpty() ? QString() : rig.shell.reports.last().second);
    QFile::remove(manifest);
    clearDeployState();
}

// Files of a generation this manager never deployed - a run the user made by
// hand - cannot be taken out by a manifest diff. They are deleted only on an
// explicit yes.
void testWizardAsksAboutStrayLodFiles()
{
    std::cout << "\n[lod_flow: an earlier generation nothing owns, in the game "
                 "folder]\n";
    for (const bool erase : {true, false}) {
        PreRig rig(/*dirtyUpdate=*/false, /*dllNgAbove=*/false);
        writeBytes(rig.data + QStringLiteral("/Skyrim.esm"), syntheticPlugin(0));
        const QString templatePlugin = rig.root + QStringLiteral("/template.esp");
        writeBytes(templatePlugin, syntheticPlugin(0));
        const QString local =
            rig.root + QStringLiteral("/steamapps/compatdata/489830/pfx/drive_c/users/"
                                      "steamuser/AppData/Local/Skyrim Special Edition");
        writeFile(local + QStringLiteral("/Plugins.txt"), QStringLiteral("# header\r\n"));
        const QString marker =
            QStringLiteral("textures/DynDOLOD/lod/TexGen_SSE.ini");
        const QString version = QStringLiteral("textures/DynDOLOD/lod/version.ini");
        writeFile(rig.data + QLatin1Char('/') + marker, QStringLiteral("x"));
        writeFile(rig.data + QLatin1Char('/') + version, QStringLiteral("x"));
        const QString manifest = rig.markDeployed(); // "{}" - nothing is ours

        rig.prefix.runner = fakeProtonForBoth(
            rig.root, templatePlugin, rig.root + QStringLiteral("/ran.txt"));
        const proton_tools::Prefix prefix = rig.prefix;
        rig.flow.setPrefixResolver(
            [prefix](const QString &, const QString &) { return prefix; });
        rig.answer = [](int) { return LodFlow::PreflightAnswer::Continue; };
        QList<QStringList> asked;
        rig.flow.setStrayOutputQuestion([&](const QStringList &rels) {
            asked << rels;
            return erase ? LodFlow::YesNo::Yes : LodFlow::YesNo::No;
        });
        int wizardEnds = 0;
        QObject::connect(&rig.flow, &LodFlow::wizardFinished,
                         [&](bool) { ++wizardEnds; });

        rig.flow.onGenerateLods();
        check("the wizard ran to its end", waitFor([&] { return wizardEnds == 1; }, 30000),
              QString::number(wizardEnds));
        check("asked about both files of the earlier generation, by path",
              asked.size() == 1 &&
                  asked.first() == QStringList{marker, version},
              asked.isEmpty() ? QString() : asked.first().join(','));
        if (erase) {
            check("yes: they are gone from the game folder",
                  !QFileInfo::exists(rig.data + QLatin1Char('/') + marker) &&
                      !QFileInfo::exists(rig.data + QLatin1Char('/') + version));
        } else {
            check("no: they are left where they are",
                  QFileInfo::exists(rig.data + QLatin1Char('/') + marker));
            check("and the report says the tools may stop on them",
                  !rig.shell.reports.isEmpty() &&
                      rig.shell.reports.last().second.contains(
                          T(Tk::lod_stray_kept).arg(2)),
                  rig.shell.reports.isEmpty() ? QString()
                                              : rig.shell.reports.last().second);
        }
        QFile::remove(manifest);
        clearDeployState();
    }
}

// A stand-in proton playing xEdit's QuickAutoClean: it puts the clean copy
// of the plugin named last on the command line over the one in Data/, and
// writes xEdit's log line.
QString fakeProtonForXEdit(const QString &dir, const QString &ranFile,
                           const QString &cleanPlugin, const QString &dataDir)
{
    const QString path = dir + QStringLiteral("/proton");
    writeFile(path,
              QStringLiteral(
                  "#!/bin/sh\n"
                  "printf '%s\\n' \"$*\" >> '%1'\n"
                  "exedir=$(dirname \"$2\")\n"
                  "for a in \"$@\"; do last=\"$a\"; done\n"
                  "cp '%2' '%3'/\"$last\"\n"
                  "printf 'SSEEdit 4.0.4 (Quick Auto Clean) starting session\\n[00:00] "
                  "Quick Clean mode finished.\\n' >> \"$exedir/SSEEdit_log.txt\"\n"
                  "exit 0\n")
                  .arg(ranFile, cleanPlugin, dataDir),
              /*executable=*/true);
    return path;
}

// xEdit found on the machine (the prefix's registry, here played by the
// locator): no download-or-pick question, the folder stored, the run goes ahead.
void testXEditFound()
{
    std::cout << "\n[lod_flow: xEdit found, not asked for]\n";
    PreRig        rig(/*dirtyUpdate=*/true, /*dllNgAbove=*/false);
    const QString manifest = rig.markDeployed();
    const QString clean    = rig.root + QStringLiteral("/clean.esm");
    writeBytes(clean, syntheticPlugin(0));
    const QString xedit = rig.root + QStringLiteral("/xEdit404");
    writeFile(xedit + QStringLiteral("/xTESEdit.exe"), QStringLiteral("MZ"));
    const QString ran = rig.root + QStringLiteral("/ran.txt");
    rig.prefix.runner = fakeProtonForXEdit(rig.root, ran, clean, rig.data);
    const proton_tools::Prefix prefix = rig.prefix;
    rig.flow.setPrefixResolver(
        [prefix](const QString &, const QString &) { return prefix; });
    int sourceAsked = 0;
    rig.flow.setXEditSourceQuestion([&] {
        ++sourceAsked;
        return LodFlow::XEditSource::Cancel;
    });
    QList<tool_locate::Request> requests;
    rig.flow.setToolLocator([&](const tool_locate::Request &req) {
        requests << req;
        tool_locate::Candidate c;
        if (req.key == QLatin1String("xedit")) {
            c.dir          = xedit;
            c.tier         = 3;
            c.fromRegistry = true;
        }
        return c;
    });
    rig.answer = [](int n) {
        return n == 1 ? LodFlow::PreflightAnswer::Fix : LodFlow::PreflightAnswer::Cancel;
    };
    rig.flow.onGenerateLods();
    check("the pre-flight ran twice",
          waitFor([&] { return rig.asked.size() == 2; }, 30000),
          QString::number(rig.asked.size()));
    const tool_locate::Request req = requests.value(0);
    check("xEdit alone was looked for, with the prefix's registry and its log name",
          requests.size() == 1 && req.key == QStringLiteral("xedit") &&
              req.registryFile ==
                  rig.prefix.compatdata + QStringLiteral("/pfx/user.reg") &&
              req.logRelPath == QStringLiteral("SSEEdit_log.txt") &&
              req.exeCandidates.first() == QStringLiteral("xTESEdit.exe") &&
              req.siblingsOf == QStringList{rig.tools},
          req.registryFile + QLatin1Char(' ') + req.logRelPath + QLatin1Char(' ') +
              req.siblingsOf.join(','));
    check("nobody was asked where xEdit is", sourceAsked == 0);
    check("the folder is remembered",
          Settings::toolDir(rig.shell.gameId, QStringLiteral("xedit")) == xedit);
    check("the status bar said which xEdit is used",
          !rig.shell.statuses.isEmpty() && rig.shell.statuses.join(' ').contains(xedit),
          rig.shell.statuses.join(" | "));
    const QString ranText = readFile(ran);
    check("and xEdit ran on Update.esm from that folder",
          ranText.contains(xedit + QStringLiteral("/xTESEdit.exe")) &&
              ranText.trimmed().endsWith(QStringLiteral("Update.esm")),
          ranText);
    QFile::remove(manifest);
}

void testQuickAutoClean()
{
    std::cout << "\n[lod_flow: the masters cleaned one at a time, the originals kept]\n";
    PreRig        rig(/*dirtyUpdate=*/true, /*dllNgAbove=*/false);
    const QString manifest = rig.markDeployed();
    const QString clean    = rig.root + QStringLiteral("/clean.esm");
    writeBytes(clean, syntheticPlugin(0));
    const QByteArray dirtyBytes = syntheticPlugin(2);
    const QString    xedit      = rig.root + QStringLiteral("/xEdit 4.0.4");
    const QString    ran        = rig.root + QStringLiteral("/ran.txt");
    rig.prefix.runner           = fakeProtonForXEdit(rig.root, ran, clean, rig.data);
    const proton_tools::Prefix prefix = rig.prefix;
    rig.flow.setPrefixResolver(
        [prefix](const QString &, const QString &) { return prefix; });
    // No xEdit folder set: the question is asked, the download "installs" it.
    int sourceAsked = 0;
    rig.flow.setXEditSourceQuestion([&] {
        ++sourceAsked;
        return LodFlow::XEditSource::Download;
    });
    QStringList roots;
    rig.flow.setDownloader([&](const QString &toolsRoot, QString *) {
        roots << toolsRoot;
        writeFile(xedit + QStringLiteral("/xTESEdit.exe"), QStringLiteral("MZ"));
        return xedit;
    });
    // First report: Fix (the deleted references); second: Cancel.
    rig.answer = [](int n) {
        return n == 1 ? LodFlow::PreflightAnswer::Fix : LodFlow::PreflightAnswer::Cancel;
    };
    rig.flow.onGenerateLods();
    check("the pre-flight ran twice",
          waitFor([&] { return rig.asked.size() == 2; }, 30000),
          QString::number(rig.asked.size()));
    if (rig.asked.size() < 2) return;
    check("the first report blocked on Update.esm's deletions",
          rig.asked.first().firstFixable() && rig.asked.first().firstFixable()->kind ==
                                                  lod_preflight::Kind::DeletedReferences);
    check("xEdit was asked for once and downloaded under the tools root",
          sourceAsked == 1 && roots.size() == 1 &&
              roots.first().endsWith(QStringLiteral("/tools")),
          roots.join(','));
    check("the folder is remembered",
          Settings::toolDir(rig.shell.gameId, QStringLiteral("xedit")) == xedit);
    const QString ranText = readFile(ran);
    check("xEdit ran once, on Update.esm, with the QuickAutoClean switches",
          ranText.count(QStringLiteral("xTESEdit.exe")) == 1 &&
              ranText.contains(QStringLiteral("-quickautoclean")) &&
              ranText.contains(QStringLiteral("-IKnowWhatImDoing")) &&
              ranText.trimmed().endsWith(QStringLiteral("Update.esm")),
          ranText);
    const QString backup =
        rig.mods + QStringLiteral("/_Original_Master_Backups/Update.esm");
    QFile b(backup);
    check("the original was kept, byte for byte",
          b.open(QIODevice::ReadOnly) && b.readAll() == dirtyBytes);
    const int n = rig.shell.modelStore.count();
    check("the backup folder is a row at the bottom, disabled",
          n >= 3 &&
              rig.shell.modelStore.at(n - 1).modPath.endsWith(
                  QStringLiteral("/_Original_Master_Backups")) &&
              !rig.shell.modelStore.at(n - 1).checked);
    const plugin_deleted::Report now = plugin_deleted::scan(
        rig.data + QStringLiteral("/Update.esm"), QStringLiteral("Skyrim.esm"));
    check("Update.esm in Data is clean now", now.valid && !now.dirty());
    check("the second report no longer blocks on it",
          !findKind(rig.asked.at(1), lod_preflight::Kind::DeletedReferences));
    check("the cleaning was reported",
          !rig.shell.reports.isEmpty() &&
              rig.shell.reports.last().second.contains(QStringLiteral("Update.esm")));
    QFile::remove(manifest);
}

void testQuickAutoCleanWithNothingToClean()
{
    std::cout << "\n[lod_flow: the menu entry with clean masters]\n";
    PreRig rig(false, false);
    rig.flow.onRunQuickAutoClean();
    check("it says so and runs nothing",
          rig.shell.reports.size() == 1 &&
              rig.shell.reports.first().second == T(Tk::lod_qac_nothing) &&
              !QFileInfo::exists(rig.root + QStringLiteral("/ran.txt")));
}

void testLodStateWithoutARecord()
{
    std::cout << "\n[lod_flow: the LODs button before any run]\n";
    using LodState = LodFlow::LodState;
    PreRig rig(false, false);
    check("nothing recorded: never", rig.flow.lodState() == LodState::Never);
    int     emitted = 0;
    QString tip;
    QObject::connect(&rig.flow, &LodFlow::lodStateChanged,
                     [&](LodState, const QString &t) {
                         ++emitted;
                         tip = t;
                     });
    rig.flow.refreshLodState();
    check("the tooltip says so",
          emitted == 1 && tip == T(Tk::toolbar_generate_lods_tip_never));

    Rig morrowind(Mood::Finishes);
    morrowind.shell.gameId = QStringLiteral("morrowind");
    check("a game DynDOLOD does not know: unsupported",
          morrowind.flow.lodState() == LodState::Unsupported);
}

// PG Patcher is the one preset that takes none of the xEdit family's
// switches and knows a narrower set of games than the LOD tools, so those
// two things are what a regression would break.
void testPGPatcherPreset()
{
    std::cout << "\n[PG Patcher: its own switches, its own games]\n";
    using namespace tool_presets;
    const Preset *pg = find(Kind::PGPatcher);
    check("the preset exists", pg != nullptr);
    if (!pg) return;

    Paths paths;
    paths.dataDir = QStringLiteral("/game/Data");
    paths.modsDir = QStringLiteral("/mods");
    paths.toolDir = QStringLiteral("/mods/PGPatcher/PGPatcher");

    const QStringList args = arguments(*pg, QStringLiteral("skyrimspecialedition"), paths);
    // No arguments at all. "--autostart" was passed at first and measured on
    // 2026-12-20: with no saved configuration there is nothing to start, so
    // it exits 0 after twelve seconds having written no log, no settings and
    // no output. Launched bare it stays up and shows its launcher, which is
    // where the game folder and the output folder are set.
    check("no arguments: the launcher is what the user has to answer",
          args.isEmpty(), args.join(QLatin1Char(' ')));
    check("and certainly not --autostart",
          !args.contains(QStringLiteral("--autostart")));

    // The Skyrim family only: it ships Mutagen.Bethesda.Skyrim.dll alone.
    for (const char *id : {"skyrimspecialedition", "skyrimanniversaryedition", "skyrim",
                           "skyrimvr", "enderal", "enderalspecialedition"})
        check(QStringLiteral("supports %1").arg(QLatin1String(id)).toUtf8().constData(),
              supports(*pg, QLatin1String(id)));
    for (const char *id : {"fallout4", "starfield", "oblivion", "falloutnewvegas"})
        check(QStringLiteral("not %1, whose records it cannot read")
                  .arg(QLatin1String(id)).toUtf8().constData(),
              !supports(*pg, QLatin1String(id)));

    check("the output folder is where the preset says",
          outputDir(*pg, paths) == QStringLiteral("/mods/PGPatcher_Output"),
          outputDir(*pg, paths));
    // One log name whatever the game, unlike TexGen's and DynDOLOD's.
    check("the log is PGPatcher.log beside the exe",
          logPath(*pg, paths, QStringLiteral("skyrimspecialedition")) ==
                  paths.toolDir + QStringLiteral("/PGPatcher.log") &&
              logPath(*pg, paths, QStringLiteral("skyrim")) ==
                  logPath(*pg, paths, QStringLiteral("skyrimvr")),
          logPath(*pg, paths, QStringLiteral("skyrimspecialedition")));
    check("its folder is remembered apart from the LOD tools'",
          LodFlow::toolDirKey(*pg) == QStringLiteral("pgpatcher"));

    // With no success marker the verdict rests on the output, and a run with
    // nothing to show for it must never read as a success.
    const Judgement ok =
        judge(*pg, QString(), {QStringLiteral("meshes")}, 0, false, false);
    check("output present, exit 0: not claimed as success, asked about instead",
          ok.verdict == Verdict::Uncertain, ok.reason);
    const Judgement none = judge(*pg, QString(), {}, 0, false, false);
    check("no output: a failure", none.verdict == Verdict::Failed, none.reason);
}
} // namespace

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("nerevarine-test");
    QCoreApplication::setApplicationName("lod-flow-test");
    QStandardPaths::setTestModeEnabled(true);
    // The deployed marker goes in a folder of this test's own, not beside the
    // binary where test_flows writes its manifests (user_state_paths.h).
    QTemporaryDir userState;
    overrideUserStateDir(userState.path());
    // English when the translations are where a build puts them (one
    // directory up from the tests); the report checks allow for bare keys.
    Translator::init(QStringLiteral("english"));

    testRegisterOutput();
    testRunTool();
    testFollowUp();
    testHelpers();
    testPreflight();
    testWizard();
    testWizardTakesTheOldGenerationOutOfDataFirst();
    testWizardAsksAboutStrayLodFiles();
    testWizardStopsOnAFailedTool();
    testQuickAutoClean();
    testQuickAutoCleanWithNothingToClean();
    testXEditFound();
    testLodStateWithoutARecord();
    testPGPatcherPreset();
    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
