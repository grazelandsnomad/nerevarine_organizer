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
    // logText came from the debug log's tail: the tool left no log of
    // its own, which is itself worth saying in a report.
    bool        fromDebugLog = false;
};

Result run(QWidget *parent, const ProcessLogDialog::Labels &labels,
           const proton_tools::Command &cmd, const tool_presets::Preset &preset,
           const QString &logPath, const QString &outputDir);

// The preset's expected and optional outputs that exist under `outputDir`,
// as the preset spells them.
QStringList outputsPresent(const tool_presets::Preset &preset, const QString &outputDir);
// The file's text, UTF-8 with a Latin-1 fallback; empty when absent.
QString readLog(const QString &path);

// The last `maxBytes` of a file, cut forward to the next line start so no
// half line is read, decoded like the log it is. For the debug log, which
// these tools write as they go and which runs to hundreds of megabytes.
QString readLogTail(const QString &path, qint64 maxBytes);

// The tool's debug log beside its ordinary one: "<x>_log.txt" has
// "<x>_Debug_log.txt" next to it.
//
// The ordinary log is written when the tool exits cleanly, so a run that was
// closed mid-save leaves none - and then the only account of what happened is
// the debug log, which was being written all along. On 2026-12-18 DynDOLOD
// generated everything, failed all three plugin saves with "Error saving
// DynDOLOD.esm: Operation aborted", and the organizer could only report "no
// completion in the log and the output is missing", because the log it reads
// did not exist.
QString debugLogPathFor(const QString &logPath);

} // namespace tool_runner
