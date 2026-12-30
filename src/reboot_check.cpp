#include "reboot_check.h"

#include <QDir>
#include <QFileInfo>
#include <QString>
#include <QSysInfo>
#include <QtGlobal>

namespace reboot_check {

QStringList defaultMarkers()
{
    return {QStringLiteral("/run/reboot-required"),
            QStringLiteral("/var/run/reboot-required")};
}

QStringList defaultModuleRoots()
{
    // FHS layouts plus NixOS activation symlinks. Without the NixOS entries
    // this false-fires there, where modules live under
    // /run/{booted,current}-system/kernel-modules/lib/modules/<v>.
    return {QStringLiteral("/usr/lib/modules"),
            QStringLiteral("/lib/modules"),
            QStringLiteral("/run/booted-system/kernel-modules/lib/modules"),
            QStringLiteral("/run/current-system/kernel-modules/lib/modules")};
}

bool pending(const QStringList &markers, const QString &kernelVersion,
             const QStringList &moduleRoots)
{
    for (const QString &m : markers)
        if (QFileInfo::exists(m)) return true;

    // No answer is not a stale answer.
    if (kernelVersion.isEmpty()) return false;

    for (const QString &root : moduleRoots)
        if (QFileInfo::exists(QDir(root).filePath(kernelVersion))) return false;
    return true;
}

} // namespace reboot_check

bool isRebootPending()
{
#ifdef Q_OS_LINUX
    return reboot_check::pending(reboot_check::defaultMarkers(),
                                 QSysInfo::kernelVersion(),
                                 reboot_check::defaultModuleRoots());
#else
    return false;
#endif
}
