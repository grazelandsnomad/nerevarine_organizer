#pragma once

// LodFlow - the Windows tools a Bethesda modlist is finished with, run from
// here: TexGen and DynDOLOD for distant LOD, xLODGen for terrain LOD, xEdit's
// QuickAutoClean for the masters DynDOLOD refuses to run over, and any exe
// of the user's. Over the WindowShell and the DeployFlow, like the other
// flows; the window reaches it through the Tools menu.
//
// What a run is, whichever tool: the command for the game's Proton prefix
// (proton_tools.h), the switches the preset knows (tool_presets.h), the
// program watched behind a modal log window (process_log_dialog.h), its own
// log read for the verdict (tool_runner.h), and then - for a tool that
// writes a mod folder - that folder made a row at the bottom of the list,
// ticked, with a deploy offered. That last step is what the user did by
// hand on 2026-12-16 for TexGen_Output and DynDOLOD_Output, and what every
// LOD guide tells people to do in their mod manager.
//
// What the wizard does before any of that: empties the two output folders and
// deploys, so the game folder holds no earlier generation when the tools read
// it. The tools refuse otherwise - TexGen stops on "Found stitched object LOD
// textures from earlier TexGen generation installed in game folder" and
// DynDOLOD will not generate over its own plugins - and emptying the folder
// alone is not enough, because the files are in Data/ until a deploy diffs
// them away (2026-12-18: that deploy used to run after the tool, not before).
//
// Why the run is modal and adoption is paused while it lasts: the tools read
// Data/ for up to an hour, so a deploy under them would have them generate
// from a mixture of two lists; and the output folder appears in the library
// before the flow registers it, so the window's own folder adoption, which
// fires on activation, would make it an unticked row in the middle first.
// registerOutput() handles that order too (it never makes a second row), but
// the pause keeps the list still while the tool runs.
//
// The questions and the two things that touch the outside - the prefix
// lookup and the run itself - are injectable, so a test drives a whole run
// over a FakeShell with a shell script standing in for proton.

#include "lod_preflight.h"
#include "lod_relevance.h"
#include "process_log_dialog.h"
#include "proton_tools.h"
#include "tool_locate.h"
#include "tool_presets.h"
#include "tool_runner.h"

#include <QObject>
#include <QUuid>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>

class DeployFlow;
class GameAdapter;
class QNetworkAccessManager;
class QTimer;
class WindowShell;

class LodFlow : public QObject {
    Q_OBJECT
public:
    LodFlow(WindowShell &shell, DeployFlow &deploy, QObject *parent = nullptr);

public slots:
    // Tools > Generate LODs: the pre-flight (lod_preflight.h) with its fixes,
    // then TexGen and DynDOLOD with their outputs registered and deployed.
    void onGenerateLods();
    // Tools > Run a tool in the game's Proton prefix: pick a preset or an
    // exe, see the arguments, run, and have the output registered.
    void onRunToolInProton();
    // Tools > Clean the game's masters with xEdit QuickAutoClean: the plugins
    // DynDOLOD would stop on, cleaned one at a time with the originals kept.
    void onRunQuickAutoClean();
    // The ◈ PG Patcher button, beside the LODs one: parallax, complex material
    // and PBR written into the list's meshes, its output registered and
    // deployed like a LOD tool's.
    //
    // It sits there because the order matters and the tool says so itself:
    // "DynDoLOD and TexGen outputs must be disabled prior to running
    // PGPatcher. It is recommended to generate LODs after running PGPatcher
    // with the PGPatcher output enabled." So this runs first and the LODs
    // after, and a run with a LOD output still enabled is stopped with that
    // sentence rather than left to fail an hour in.
    void onRunPGPatcher();
    // Tools > Tool folders: where DynDOLOD, xEdit and xLODGen live for this game.
    void onToolLocations();
    // Tools > Check modlist health: the modlist doctor's four checks, reported.
    void onCheckModlistHealth();

public:
    // What every run needs about the current game. Nothing when the game has
    // no Data/, none of the tools know it, or it has no Proton prefix; with
    // `tell` the reason is shown first.
    struct Context {
        QString              gameId;
        const GameAdapter   *adapter = nullptr;
        QString              dataDir;
        QString              modsDir;
        proton_tools::Prefix prefix;
        tool_presets::Paths  paths; // dataDir, modsDir, the scratch dir; toolDir per run
    };
    std::optional<Context> context(bool tell);

    struct Run {
        const tool_presets::Preset *preset = nullptr; // null = a custom exe
        QString                     label;            // what the dialogs call it
        QString                     exePath;
        QStringList                 args;
        QString                     outputDir; // registered on success when non-empty
        bool    registerOutput = true;         // on success, make that folder a row
        QString header;  // the dialog's header; the generic one when empty
        QString logPath; // the tool's own log, tailed and judged; may be empty
    };
    // The run alone: toolStarted, the program, toolFinished, the verdict.
    tool_runner::Result runTool(const Context &ctx, const Run &run);
    // The run and what follows it: the output folder registered and a deploy
    // offered on success, a question on an uncertain verdict, a report on a
    // failure.
    void runAndFollowUp(const Context &ctx, const Run &run);
    // A tool's output folder as a ticked row at the bottom of the list. An
    // existing row (the user's, or one adoption made first) is ticked, marked
    // changed for the deploy and moved; a new one is installed in place.
    // Missing when the folder does not exist. Never makes a second row.
    enum class Registered { Missing, Added, Reused };

    // Whether the LODs in the list are the LODs for the list. Recorded when
    // the wizard finishes: the enabled mods with their install dates and the
    // load order, the wizard's own output rows left out (registering them
    // must not make the result stale). Stale is not "anything changed" but
    // "something that LOD is made of changed" - a mod that ships no mesh, no
    // texture and no worldspace edit comes and goes without asking for
    // another hour of DynDOLOD (lod_relevance.h). Never when nothing was
    // recorded or the DynDOLOD_Output row is gone, disabled or uninstalled -
    // whatever was generated once, it is not in the game.
    enum class LodState { Unsupported, Never, Stale, Current };
    Q_ENUM(LodState)
    QString  lodFingerprint() const;
    // The list the record is written from and compared against
    // (lod_relevance.h): the enabled mods with their install dates, and the
    // load order.
    lod_relevance::Snapshot lodSnapshot() const;
    LodState lodState() const;
    // Recomputes and emits lodStateChanged (and pgPatcherStateChanged, which
    // follows the list in the same way). Nothing while the install probe has
    // not settled: the rows are still assumptions then, and the probe's
    // epilogue asks again.
    void refreshLodState();

    // Whether this list can run PG Patcher at all: its folder is already
    // remembered, or a row in the list provides PGPatcher.exe. The button is
    // hidden otherwise, because a tool nobody installed is a button that can
    // only ask for a folder.
    //
    // Cheap on purpose - this runs with every deploy-state change. The row's
    // FOLDER NAME is matched first and only a match is looked at on disk, so
    // a 500-mod list with no PG Patcher costs 500 string compares and no
    // filesystem call.
    bool pgPatcherPresent() const;

    // The guided cleaning: xEdit found (downloaded or picked), the originals
    // copied to <modsDir>/_Original_Master_Backups and that folder a DISABLED
    // row at the bottom, then QuickAutoClean on each plugin and a rescan.
    // True when every plugin came out clean; false stops at the first that
    // did not, or when xEdit could not be had.
    bool       cleanMasters(const Context &ctx, const QStringList &plugins);
    Registered registerOutput(const QString &folder);

    // The folder remembered for a preset (TexGen and DynDOLOD share one).
    static QString toolDirKey(const tool_presets::Preset &preset);
    // The first of `candidates` present in `dir`, matched without case.
    static QString firstExistingExe(const QString &dir, const QStringList &candidates);

    // The pre-flight report as text: one block per finding, the scanned
    // masters, or the all-clear.
    static QString renderFindings(const lod_preflight::Findings &findings,
                                  const lod_preflight::Facts    &facts);

    // -- Test seams. The defaults are the real thing: resolvePrefix, a
    // tool_runner::run behind the window's dialog, and message boxes.
    enum class YesNo { Yes, No };
    // The pre-flight report's answer: Continue (only offered when nothing
    // blocks), Fix (the first fixable finding), or Cancel.
    enum class PreflightAnswer { Continue, Fix, Cancel };
    using PreflightQuestion = std::function<PreflightAnswer(
        const lod_preflight::Findings &, const QString &rendered)>;
    void setPreflightQuestion(PreflightQuestion f) { m_askPreflight = std::move(f); }
    // Whether the game's exe is running (launch_watch by default).
    void setGameRunningProbe(std::function<bool(const QString &exeName)> f)
    {
        m_gameRunning = std::move(f);
    }
    // A tool folder picker; empty = cancelled. The title is the caller's,
    // because this serves more than one tool: it used to be worded for
    // DynDOLOD alone and asked a user looking for PG Patcher to "Pick the
    // DynDOLOD folder (TexGenx64.exe and DynDOLODx64.exe)".
    void setToolFolderPicker(
        std::function<QString(const QString &current, const QString &title)> f)
    {
        m_pickToolFolder = std::move(f);
    }
    // Where a tool's folder is looked for when none is set (tool_locate::find
    // by default): the pre-flight, the QuickAutoClean step and the two dialogs
    // all go through it. A test hands back a folder, or nothing.
    using ToolLocator =
        std::function<tool_locate::Candidate(const tool_locate::Request &)>;
    void setToolLocator(ToolLocator f) { m_locate = std::move(f); }
    using PrefixResolver =
        std::function<proton_tools::Prefix(const QString &appId, const QString &anchor)>;
    using Runner = std::function<tool_runner::Result(
        const ProcessLogDialog::Labels &labels, const proton_tools::Command &cmd,
        const tool_presets::Preset &preset, const QString &logPath,
        const QString &outputDir)>;
    void setPrefixResolver(PrefixResolver f) { m_resolve = std::move(f); }
    void setRunner(Runner f) { m_run = std::move(f); }
    // "The tool exited without its completion line; did it finish?" - No
    // without a window, since a success nobody saw must not be claimed.
    void setUncertainQuestion(std::function<YesNo(const QString &label)> f)
    {
        m_askUncertain = std::move(f);
    }
    // "Deploy now so the game sees the new row?"
    void setDeployQuestion(std::function<YesNo(const QString &folder)> f)
    {
        m_askDeploy = std::move(f);
    }
    // "The output folder from an earlier run is there; empty it first?" Yes
    // without a window: the tools stop on their own earlier output, so a run
    // that keeps it is a run that does not happen.
    void setClearOutputQuestion(std::function<YesNo(const QString &folder)> f)
    {
        m_askClear = std::move(f);
    }
    // "An earlier generation's files are in the game folder and no row owns
    // them; delete them?" No without a window: Data/ is shared with the game
    // and nothing we did not put there is taken out unasked (bethesda_deploy.h).
    void setStrayOutputQuestion(std::function<YesNo(const QStringList &relPaths)> f)
    {
        m_askStray = std::move(f);
    }
    // Where xEdit comes from when no folder is set: the pinned 4.0.4 download,
    // a folder the user picks, or nothing.
    enum class XEditSource { Download, Pick, Cancel };
    void setXEditSourceQuestion(std::function<XEditSource()> f)
    {
        m_askXEditSource = std::move(f);
    }
    void setXEditFolderPicker(std::function<QString(const QString &current)> f)
    {
        m_pickXEditFolder = std::move(f);
    }
    // Installs xEdit under `toolsRoot` and returns the folder holding its exe;
    // empty with `error` filled when it could not (tool_fetch by default).
    using Downloader = std::function<QString(const QString &toolsRoot, QString *error)>;
    void setDownloader(Downloader f) { m_download = std::move(f); }

signals:
    void toolStarted(const QString &label);
    void toolFinished();
    // The pre-flight came back clean and the user chose to continue.
    void preflightPassed();
    // The wizard ended: the output rows are registered and deployed (ok), or
    // a step failed, was cancelled, or a deploy did not run.
    void wizardFinished(bool ok);
    // The LODs button's state and the tooltip that explains it.
    void lodStateChanged(LodFlow::LodState state, const QString &tooltip);
    // Whether the PG Patcher button should be there at all.
    void pgPatcherStateChanged(bool present);

private:
    ProcessLogDialog::Labels labelsFor(const QString &label,
                                       const QString &header = {}) const;
    // The xEdit folder, after a download or a pick when none is set; empty
    // when the user declined or it failed (told).
    QString ensureXEdit(const Context &ctx);
    // The originals copied aside and registered as a disabled row; the folder,
    // or empty when a copy failed.
    QString backupMasters(const Context &ctx, const QStringList &plugins);
    // The pre-flight: the list's inputs gathered on this thread; on a worker
    // behind the overlay the folder looked for when none is set, the mods'
    // folders read and the masters scanned; then the report and its answer.
    void runPreflight(const Context &ctx);
    struct PreflightResult {
        lod_preflight::Facts   facts;
        lod_preflight::Scan    scan;
        tool_locate::Candidate found; // what the look-up gave, when it ran
        bool                   looked = false;
    };
    void onPreflightScanned(const Context &ctx, PreflightResult result);
    // The request for one tool's folder: exes and log from the presets, the
    // usual roots, the other tools' folders as siblings, the prefix's registry.
    tool_locate::Request locateRequest(const Context &ctx, const QString &key) const;
    // The UI's sentence for why a found folder is believed.
    static QString locatedEvidence(const tool_locate::Candidate &c,
                                   const QString                &gameTag);
    // One fix applied, then the pre-flight runs again so the report always
    // describes the list as it is now.
    void applyFix(const Context &ctx, const lod_preflight::Finding &finding);
    // What a clean pre-flight leads to.
    void onPreflightPassed(const Context &ctx);
    // The wizard proper. Each tool run blocks on its modal dialog; each deploy
    // is asynchronous and continues through its callback, so the steps are
    // methods, not a loop.
    struct Wizard {
        Context     ctx;
        Registered  texGen   = Registered::Missing;
        Registered  dyndolod = Registered::Missing;
        QString     texGenOut, dyndolodOut, toolDir;
        QStringList notes; // warnings for the final report
        QString     deploySummary;
        // Object LOD textures a mod in the list ships, found in Data/ after the
        // earlier generation was taken out: the line that tells the user to
        // answer "Ignore" when TexGen asks about them.
        QString modTexturesNote;
        // An earlier generation was taken out of the game folder for this run,
        // so until it finishes the game has no distant LOD. Every report after
        // that point says so.
        bool clearedOutputs = false;
    };
    std::unique_ptr<Wizard> m_wizard;
    // Before the first tool: both output folders emptied and the deploy run, so
    // the game folder holds no earlier generation while the tools read it. The
    // deploy's manifest diff is what takes the old files out of Data/, and it
    // has to happen BEFORE the run - a deploy afterwards is too late, which is
    // what stopped TexGen on 2026-12-18.
    void clearPreviousOutputs();
    // That deploy's epilogue: what an earlier generation still leaves in Data/,
    // told apart by who owns it, then the first tool.
    void afterOutputsCleared(const QString &summary, bool ok);
    void runTexGen();
    void                    afterTexGenDeployed(const QString &summary, bool ok);
    void                    runDynDOLOD();
    void                    afterDynDOLODDeployed(const QString &summary, bool ok);
    // One tool step: the folder emptied if wanted, the run, the verdict with
    // its question, the registration. False when the wizard stopped here.
    bool  wizardStep(const tool_presets::Preset &preset, const QString &label,
                     Registered &registered, QString &outputDir);
    void  finishWizard(bool ok);
    void  abortWizard(const QString &title, const QString &body);
    QUuid rowIdFor(const QString &modPath) const;

    WindowShell                            &m_shell;
    DeployFlow                             &m_deploy;
    PrefixResolver                          m_resolve;
    Runner                                  m_run;
    std::function<YesNo(const QString &)>   m_askUncertain;
    std::function<YesNo(const QString &)>   m_askDeploy;
    std::function<YesNo(const QString &)>   m_askClear;
    std::function<YesNo(const QStringList &)> m_askStray;
    std::function<XEditSource()>            m_askXEditSource;
    std::function<QString(const QString &)> m_pickXEditFolder;
    Downloader                              m_download;
    QNetworkAccessManager                  *m_net = nullptr;
    PreflightQuestion                       m_askPreflight;
    std::function<bool(const QString &)>    m_gameRunning;
    std::function<QString(const QString &, const QString &)> m_pickToolFolder;
    ToolLocator                             m_locate;
    QTimer                                 *m_progressTimer = nullptr;
    LodState                                m_lastLodState  = LodState::Unsupported;
    bool                                    m_lodStateKnown = false;
    bool                                    m_lastPgPresent = false;
    bool                                    m_pgStateKnown  = false;
};
