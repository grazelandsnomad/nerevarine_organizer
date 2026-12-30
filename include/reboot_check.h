#ifndef REBOOT_CHECK_H
#define REBOOT_CHECK_H

// Heuristic: returns true when the running kernel has no matching modules
// on disk. Catches the Debian /run/reboot-required marker and the Arch-style
// pacman-wiped /usr/lib/modules/<old> case. NixOS modules under
// /run/{booted,current}-system/kernel-modules are also accepted. Sandboxed
// or atypical layouts can still false-fire, so callers should offer an
// override.

#include <QString>
#include <QStringList>

bool isRebootPending();

namespace reboot_check {

// The same decision, against paths given rather than this machine's. The
// no-argument version above is this one with the real values, which is what
// makes the rule testable at all: the running kernel's modules either are
// there or are not, and no test can arrange that for the machine it runs on.
//
// `markers` are files whose mere presence means a reboot is due (Debian
// writes one). `moduleRoots` are directories that would hold a folder named
// for `kernelVersion`. An empty kernel version answers false: not knowing
// what is running is not evidence that it is stale.
bool pending(const QStringList &markers, const QString &kernelVersion,
             const QStringList &moduleRoots);

// What isRebootPending() passes: /run/reboot-required and its /var twin, and
// the FHS plus NixOS module roots. Exposed so a test can show the real lists
// are the ones used, rather than restating them.
QStringList defaultMarkers();
QStringList defaultModuleRoots();

} // namespace reboot_check

#endif // REBOOT_CHECK_H
