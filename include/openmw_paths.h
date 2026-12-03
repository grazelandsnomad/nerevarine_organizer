#pragma once

// openmw_paths - which OpenMW the user has, and where it keeps its config.
//
// The app writes openmw.cfg and launcher.cfg and reads openmw.log from
// OpenMW's config folder, and that folder depends on the build. The Flathub
// OpenMW runs in a sandbox that keeps its own copy under
// ~/.var/app/org.openmw.OpenMW and never reads ~/.config/openmw. Every path
// used to be ~/.config/openmw, so with the Flatpak the app wrote a config the
// game never saw. The folder now follows the OpenMW the app starts: the path
// set for Start, else the one this machine has.
//
// The pure functions take what they need as arguments and are unit-tested.
// configDir() reads the settings and the disk, and caches the answer.

#include <QString>
#include <QStringList>

namespace openmw_paths {

// The Flathub OpenMW's application id. Its export wrapper in flatpak's
// exports/bin has the same name.
inline constexpr char kFlatpakId[] = "org.openmw.OpenMW";

// True when `binary` is the Flathub OpenMW: its export wrapper, or a file in
// its installed tree.
bool isFlatpak(const QString &binary);

// The folder where the OpenMW behind `binary` keeps openmw.cfg, launcher.cfg,
// settings.cfg and openmw.log. `home` is the user's home folder.
QString configDirFor(const QString &binary, const QString &home);

// What Start or Launcher runs. `command` names the program in the install:
// "openmw" for the game, "openmw-launcher" for the launcher. A plain build
// runs `binary` itself. The Flatpak's wrapper always opens the launcher, its
// default command, so for the Flatpak the program is named through
// `flatpak run --command=`.
struct Command {
    QString     program;
    QStringList args;
};
Command commandFor(const QString &binary, const QString &command);

// The name `command` runs under once started from `binary`, which is what the
// launcher watch looks for in the process list.
QString processNameFor(const QString &binary, const QString &command);

// The Flatpak's export wrapper, installed system-wide or for this user. Empty
// when the Flatpak isn't installed.
QString flatpakWrapper(const QString &home);

// The OpenMW binary to go by. That is `stored` when the file exists; otherwise
// the first one found on PATH, in the usual install folders, the Flatpak's
// exports, snap, or a Lutris runner. Empty when there is none.
QString locateBinary(const QString &stored);

// configDirFor() of the OpenMW in use: Morrowind's Start path, else its
// Launcher path, else what locateBinary() finds. Cached until either setting
// changes; safe to call from any thread.
QString configDir();

// A file in configDir(), e.g. "openmw.cfg" or "openmw.log".
QString configFile(const QString &name);

} // namespace openmw_paths
