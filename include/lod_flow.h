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

#include "process_log_dialog.h"
#include "proton_tools.h"
#include "tool_presets.h"
#include "tool_runner.h"

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

class DeployFlow;
class GameAdapter;
class WindowShell;

class LodFlow : public QObject {
    Q_OBJECT
public:
    LodFlow(WindowShell &shell, DeployFlow &deploy, QObject *parent = nullptr);

public slots:
    // Tools > Run a tool in the game's Proton prefix: pick a preset or an
    // exe, see the arguments, run, and have the output registered.
    void onRunToolInProton();
    // Tools > Tool folders: where DynDOLOD, xEdit and xLODGen live for this game.
    void onToolLocations();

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
    // False when the folder does not exist. Never makes a second row.
    bool registerOutput(const QString &folder);

    // The folder remembered for a preset (TexGen and DynDOLOD share one).
    static QString toolDirKey(const tool_presets::Preset &preset);
    // The first of `candidates` present in `dir`, matched without case.
    static QString firstExistingExe(const QString &dir, const QStringList &candidates);

    // -- Test seams. The defaults are the real thing: resolvePrefix, a
    // tool_runner::run behind the window's dialog, and message boxes.
    enum class YesNo { Yes, No };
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

signals:
    void toolStarted(const QString &label);
    void toolFinished();

private:
    ProcessLogDialog::Labels labelsFor(const QString &label) const;

    WindowShell                          &m_shell;
    DeployFlow                           &m_deploy;
    PrefixResolver                        m_resolve;
    Runner                                m_run;
    std::function<YesNo(const QString &)> m_askUncertain;
    std::function<YesNo(const QString &)> m_askDeploy;
};
