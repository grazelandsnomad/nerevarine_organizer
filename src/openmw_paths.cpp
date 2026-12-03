#include "openmw_paths.h"

#include "settings.h"

#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>

namespace openmw_paths {

namespace {

QString flatpakId()
{
    return QString::fromLatin1(kFlatpakId);
}

} // namespace

bool isFlatpak(const QString &binary)
{
    if (binary.isEmpty()) return false;
    const QString path = QDir::fromNativeSeparators(binary);
    // The wrapper flatpak exports, or a file in the deployed tree
    // (<installation>/app/org.openmw.OpenMW/<arch>/<branch>/...).
    return QFileInfo(path).fileName() == flatpakId() ||
           path.contains(QStringLiteral("/flatpak/app/") + flatpakId() +
                         QLatin1Char('/'));
}

QString configDirFor(const QString &binary, const QString &home)
{
    // The sandbox's XDG_CONFIG_HOME. Flathub's OpenMW sets no override of its
    // own, so it reads <home>/.var/app/<id>/config/openmw.
    if (isFlatpak(binary))
        return home + QStringLiteral("/.var/app/") + flatpakId() +
               QStringLiteral("/config/openmw");
#ifdef Q_OS_WIN
    return home + QStringLiteral("/Documents/My Games/OpenMW");
#else
    return home + QStringLiteral("/.config/openmw");
#endif
}

Command commandFor(const QString &binary, const QString &command)
{
    if (!isFlatpak(binary)) return {binary, {}};
    return {QStringLiteral("flatpak"),
            {QStringLiteral("run"), QStringLiteral("--command=") + command, flatpakId()}};
}

QString processNameFor(const QString &binary, const QString &command)
{
    // Inside the sandbox the program keeps its own name; the wrapper's name
    // is never a running process.
    if (isFlatpak(binary)) return command;
    return QFileInfo(binary).fileName();
}

QString flatpakWrapper(const QString &home)
{
    for (const QString &dir :
         {QStringLiteral("/var/lib/flatpak/exports/bin/"),
          home + QStringLiteral("/.local/share/flatpak/exports/bin/")}) {
        const QString wrapper = dir + flatpakId();
        if (QFileInfo::exists(wrapper)) return wrapper;
    }
    return {};
}

QString locateBinary(const QString &stored)
{
    // 1. Explicit per-profile path takes precedence.
    if (!stored.isEmpty() && QFileInfo::exists(stored)) return stored;

    // 2. Probe PATH.
    const QStringList pathEnv = qEnvironmentVariable("PATH").split(
#ifdef Q_OS_WIN
        ';'
#else
        ':'
#endif
    );
    const QStringList binNames = {
#ifdef Q_OS_WIN
        "openmw.exe", "openmw-launcher.exe"
#else
        "openmw", "openmw-launcher"
#endif
    };
    for (const QString &dir : pathEnv)
        for (const QString &bn : binNames) {
            QString candidate = QDir(dir).filePath(bn);
            if (QFileInfo::exists(candidate)) return candidate;
        }

    // 3. Platform-specific conventional locations.
#ifdef Q_OS_WIN
    const QStringList win = {
        "C:/Program Files/OpenMW/openmw.exe",
        "C:/Program Files (x86)/OpenMW/openmw.exe",
        QDir::homePath() + "/AppData/Local/OpenMW/openmw.exe",
    };
    for (const QString &p : win)
        if (QFileInfo::exists(p)) return p;
#else
    const QStringList nix = {
        "/usr/bin/openmw",
        "/usr/local/bin/openmw",
    };
    for (const QString &p : nix)
        if (QFileInfo::exists(p)) return p;

    const QString flatpak = flatpakWrapper(QDir::homePath());
    if (!flatpak.isEmpty()) return flatpak;

    const QStringList more = {
        "/snap/bin/openmw",
        // Lutris ships its own OpenMW runner; if the user installed it via the
        // Lutris runner manager the binary lives under runners/openmw/<ver>/.
        QDir::homePath() + "/.local/share/lutris/runners/openmw/openmw",
        QDir::homePath() +
            "/.var/app/net.lutris.Lutris/data/lutris/runners/openmw/openmw",
    };
    for (const QString &p : more)
        if (QFileInfo::exists(p)) return p;

    // Lutris runner-manager installs versioned subdirs (e.g. openmw/0.49.0/openmw).
    for (const QString &runnersRoot :
         {QDir::homePath() + "/.local/share/lutris/runners/openmw",
          QDir::homePath() + "/.var/app/net.lutris.Lutris/data/lutris/runners/openmw"}) {
        QDir d(runnersRoot);
        if (!d.exists()) continue;
        const QStringList versions =
            d.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
        for (const QString &v : versions) {
            const QString cand = runnersRoot + "/" + v + "/openmw";
            if (QFileInfo::exists(cand)) return cand;
        }
    }
#endif

    return QString();
}

QString configDir()
{
    // Only Morrowind runs on OpenMW, so its paths are the ones that count.
    const QString id       = QStringLiteral("morrowind");
    const QString start    = Settings::openmwPath(id);
    const QString launcher = Settings::openmwLauncherPath(id);

    static QMutex  mutex;
    static bool    known = false;
    static QString knownStart, knownLauncher, dir;

    const QMutexLocker lock(&mutex);
    if (!known || start != knownStart || launcher != knownLauncher) {
        const QString binary = locateBinary(QFileInfo::exists(start) ? start : launcher);

        dir           = configDirFor(binary, QDir::homePath());
        knownStart    = start;
        knownLauncher = launcher;
        known         = true;
    }
    return dir;
}

QString configFile(const QString &name)
{
    return configDir() + QLatin1Char('/') + name;
}

} // namespace openmw_paths
