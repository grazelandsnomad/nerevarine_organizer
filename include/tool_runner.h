#pragma once

// tool_runner - one run of a Windows tool, start to verdict.
//
// Moves the tool's previous session log aside, runs the command (behind a
// ProcessLogDialog when there is a window; headless over a plain QProcess
// when there is none, which is how the tests drive it), gives the log two
// seconds to appear once the program has exited, lists which of the preset's
// outputs exist, and hands all of it to tool_presets::judge.
//
// Why the log is moved first: TexGen and DynDOLOD append sessions to one
// file, so a completion line from last week would otherwise be sitting in
// the text this run is judged on. judge() reads only the last session as a
// second guard, but a run that never got as far as writing a session line
// would still have had the old one to show.
//
// Output names are compared without case: the tools write "Textures" and
// "meshes" as they please, and a Linux filesystem keeps what they wrote.

#include "process_log_dialog.h"
#include "proton_tools.h"
#include "tool_presets.h"

#include <QString>
#include <QStringList>

class QWidget;

namespace tool_runner {

struct Result {
    tool_presets::Judgement   judgement;
    ProcessLogDialog::Outcome process;
    QString                   logText; // the log after the run, whole file
    QStringList outputsPresent;        // the preset's expected + optional outputs found
    QString     previousLog;           // where the earlier log was moved, or empty
};

Result run(QWidget *parent, const ProcessLogDialog::Labels &labels,
           const proton_tools::Command &cmd, const tool_presets::Preset &preset,
           const QString &logPath, const QString &outputDir);

// Is the slash-separated `rel` present under `root`, in any case?
bool existsNoCase(const QString &root, const QString &rel);
// The preset's expected and optional outputs that exist under `outputDir`,
// as the preset spells them.
QStringList outputsPresent(const tool_presets::Preset &preset, const QString &outputDir);
// The file's text, UTF-8 with a Latin-1 fallback; empty when absent.
QString readLog(const QString &path);

} // namespace tool_runner
