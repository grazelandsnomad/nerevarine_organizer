#pragma once

// ProcessLogDialog - run a program behind a modal window that shows what it
// prints as it prints it, and what it writes to its own log file.
//
// This was the LOOT sort dialog in mainwindow_config.cpp, generalised for the
// Proton tool runs (tool_runner.h). What the generalisation adds:
//
//   - A tail of the tool's own log. TexGen, DynDOLOD and xEdit are Windows
//     GUI programs: nothing of theirs reaches stdout, and what Proton prints
//     there is Wine's own noise. Their progress is in Logs/<tool>_<game>_log.txt,
//     appended as they go, so that file is polled and its new lines shown,
//     each prefixed "[log] " so the two streams can be told apart.
//   - Cancel kills the process GROUP. `proton` is a Python wrapper around
//     wine around the exe; QProcess::kill() on the wrapper alone leaves the
//     Windows program running with no window to stop it from. The child is
//     started in its own session (setsid) so one signal reaches all of them.
//   - Idle and sleep inhibited while it runs (systemd-inhibit, when it is on
//     PATH). A DynDOLOD run is an hour with nobody touching the keyboard, and
//     on 2026-12-18 one ended at 01:54 with the session reporting no outputs
//     - the screen had gone - and the Wine side dying 24 seconds later.
//
// Modal on purpose: the callers run tools that read the game's Data/ for up
// to an hour, and a deploy under them would have them generate from a mixture
// of two lists. The window stays up after the exit so the output can be read;
// the one button is Cancel while running and Close afterwards.
//
// The strings are the caller's (Labels): this file has no T() of its own, so
// the LOOT dialog keeps its loot_dialog_* keys and the tool runs have theirs.

#include <QDialog>
#include <QList>
#include <QPair>
#include <QProcess>
#include <QString>
#include <QStringList>

class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTimer;

class ProcessLogDialog : public QDialog {
    Q_OBJECT
public:
    struct Labels {
        QString title;
        QString header;  // what is happening and what the user should do
        QString command; // "%1" = the command line
        QString running;
        QString cancel;
        QString close;
        QString cancelled;
        QString crashed;     // failed to start, or crashed
        QString doneOk;      // exited with 0
        QString doneNonzero; // "%1" = the exit code
    };
    struct Outcome {
        bool    started   = false;
        bool    cancelled = false;
        bool    crashed   = false; // QProcess::CrashExit, or never started
        int     exitCode  = -1;
        QString stdoutText; // everything the process printed (merged channels)
        QString tailText;   // everything the tailed log gained during the run
    };

    // `tailFile` may be empty: then only the process output is shown.
    ProcessLogDialog(QWidget *parent, const Labels &labels, const QString &program,
                     const QStringList                    &args,
                     const QList<QPair<QString, QString>> &extraEnv,
                     const QString &workingDir, const QString &tailFile);

    // Starts the program and runs modally until it exits and the user closes
    // the window, or the user cancels. `started` is false when the program
    // could not be started at all; the window is not shown then.
    Outcome run();

private:
    void appendText(const QString &text);
    void pollTail();
    void onFinished(int code, QProcess::ExitStatus status);
    void onButton();
    void killProcessGroup();
    // systemd-inhibit holding idle and sleep off for as long as it lives, so
    // an hour of DynDOLOD is not cut short by the screen going out. Nothing
    // depends on it: no systemd-inhibit, no inhibitor, same run.
    void startInhibitor(const QString &why);
    void stopInhibitor();

    Labels          m_labels;
    QString         m_tailFile;
    qint64          m_tailOffset = 0;
    QProcess       *m_proc       = nullptr;
    QProcess       *m_inhibit    = nullptr;
    QTimer         *m_tailTimer  = nullptr;
    QLabel         *m_status     = nullptr;
    QPlainTextEdit *m_log        = nullptr;
    QPushButton    *m_button     = nullptr;
    Outcome         m_outcome;
    bool            m_finished = false;
};
