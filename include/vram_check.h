#ifndef VRAM_CHECK_H
#define VRAM_CHECK_H

// vram_check - what else is holding video memory, asked just before launch.
//
// A modern game does not get told how much video memory the card has. It asks
// DXGI for a BUDGET, and the budget is what is left after everything else on
// the card has taken its share. So a desktop with a browser, a screenshot
// tool and a settings window open hands the game a smaller card than the one
// it paid for, and the game responds by evicting and refetching textures -
// which shows up as a collapsed 1% low rather than as a lower average, and
// looks for all the world like a mod problem.
//
// Measured on this machine on 2026-12-20, with an RTX 5070 (12,227 MiB):
//
//   plasmashell  301    kwin_wayland 291     <- the desktop, cannot be closed
//   chrome       525    steamwebhelper 279   <- windows, and 1,589 MiB in all
//   systemsettings 130  python3 52
//
// The game's overlay read "8.18 / 8.51 GB, 96.1%" at the time. 8.51 GB was
// never the card; it was the budget, about 1.6 GB of which had been taken by
// things the user had finished with hours earlier. The fix costs nothing and
// no mod has to be removed, but only if somebody says which windows.
//
// WHAT THIS DELIBERATELY DOES NOT DO: it does not close anything, and it
// never names the compositor or the shell. Closing plasmashell to reclaim 301
// MiB is advice that ends the session, so those are classified and skipped
// rather than offered. A running game is skipped too, because relaunching
// with the old one still up is a different problem with a different answer.
//
// Chrome is the instructive case and the reason tab-freezing is not the
// answer here. Chrome had 38 processes and 17 renderers, and the renderers
// held ZERO between them: every byte was in the single --type=gpu-process,
// which owns all the textures. Freezing or discarding a tab frees RAM, not
// VRAM. So this check names the browser, once, with its real total, and
// leaves what to do about it to the person reading.
//
// NVIDIA only for now, via `nvidia-smi -q -x` (90 ms, the one call that
// reports graphics processes and not just compute ones). amdgpu exports the
// same facts per process through DRM fdinfo, which would slot in behind
// gather() without any of the rest of this changing.

#include <QByteArray>
#include <QList>
#include <QString>

namespace vram_check {

// What a process is, as far as advice is concerned.
enum class Role {
    Closable,   // a window; close it and the memory comes back
    Essential,  // compositor or shell; closing it ends the session
    Game,       // something already running under Wine/Proton
};

// One process on the card, as nvidia-smi reports it.
struct Process {
    int     pid  = 0;
    QString command;   // the full command nvidia-smi gives
    QString name;      // friendlyName(command)
    qint64  mib  = 0;
    Role    role = Role::Closable;
};

struct Facts {
    bool   available = false;   // nvidia-smi ran and its XML parsed
    qint64 totalMiB  = 0;
    qint64 usedMiB   = 0;
    QList<Process> processes;   // every process, whatever its role
};

// One row of advice. Processes are grouped by name and summed, because
// "steamwebhelper x2, 279 MiB" is one thing to close and two rows would
// read as two.
struct Holder {
    QString name;
    qint64  mib   = 0;
    int     procs = 1;
};

struct Findings {
    qint64 totalMiB = 0;
    qint64 usedMiB  = 0;
    qint64 reclaimableMiB = 0;  // the sum of `closable`
    QList<Holder> closable;     // biggest first
    bool empty() const { return closable.isEmpty(); }
};

// Name a process the way a person would: the basename of its argv[0], with
// Windows separators understood, so "/opt/google/chrome/chrome --type=gpu"
// is "chrome" and "Z:\...\SkyrimSE.exe" is "SkyrimSE.exe".
QString friendlyName(const QString &command);

// The compositor and the desktop shell, which are never advice.
bool isEssential(const QString &name);

// Something already running under Wine/Proton, by its Windows-shaped path.
bool isGame(const QString &command);

// Parse `nvidia-smi -q -x`. Pure: XML in, facts out, so the classifying and
// the grouping can be tested without a GPU in the machine.
Facts parse(const QByteArray &xml);

// Run nvidia-smi and parse it. Facts{} (available == false) when there is no
// nvidia-smi, when it fails, or when it does not answer inside `timeoutMs` -
// a check that cannot answer must not hold up a launch.
Facts gather(int timeoutMs = 2000);

// The verdict. `selfPid` is this process, which is never advice either.
// Nothing under `minHolderMiB` is worth naming, and nothing is reported at
// all unless the total clears `minTotalMiB`: this dialog is shown before
// every launch, and one that fires over 40 MiB is one people learn to click
// past.
Findings evaluate(const Facts &facts, int selfPid = 0,
                  qint64 minHolderMiB = 64, qint64 minTotalMiB = 256);

} // namespace vram_check

#endif // VRAM_CHECK_H
