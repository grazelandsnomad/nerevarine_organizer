#pragma once

// proton - pure path construction for files that live inside a Proton/Steam
// compatibility prefix (steamapps/compatdata/<appid>/pfx/drive_c/...).
//
// Bethesda games run under Proton on Linux, so their per-user config - the
// engine .ini and, crucially for load-order management, Plugins.txt - lives
// inside the prefix's emulated Windows user profile, NOT under the real $HOME.
// Locating those files means walking from a Steam library's compatdata root
// down through a couple of layout variants that differ across Proton versions
// ("Documents/My Games" vs "My Documents/My Games").
//
// These helpers BUILD the candidate paths; the caller probes them against the
// filesystem (and honours any user override) - so this stays pure (no QFileInfo,
// no $HOME, no QSettings) and the layout logic is unit-testable in isolation.

#include <QString>
#include <QStringList>

namespace proton {

// "<compatdataRoot>/<appId>/pfx/drive_c/users/steamuser" - the emulated
// Windows user profile inside the prefix.  Empty if either input is empty.
QString prefixUserDir(const QString &compatdataRoot, const QString &appId);

// "<compatdataRoot>/<appId>/pfx/user.reg" - the prefix's per-user registry,
// which is where a DLL override has to be recorded for a mod's wrapper DLL to
// be loaded at all (see dll_overrides).  Empty if either input is empty.
QString userRegPath(const QString &compatdataRoot, const QString &appId);

// "<prefixUserDir>/AppData/Local[/<folder>]" - where Bethesda Plugins.txt
// lives (e.g. AppData/Local/Oblivion/Plugins.txt).  `folder` optional.
QString localAppData(const QString &prefixUserDir, const QString &folder = {});

// Candidate "Documents/My Games[/<folder>]" dirs under the prefix user dir,
// in probe order: the newer "Documents/My Games" first, then the older
// "My Documents/My Games".  Where the engine .ini lives.  `folder` optional.
QStringList myGamesDirs(const QString &prefixUserDir, const QString &folder = {});

// Candidate "Documents[/<sub>]" dirs under the prefix user dir, in probe
// order: the newer "Documents" first, then the XP-era "My Documents".
//
// The sibling of myGamesDirs, for the games that keep their MODS there rather
// than their ini (GameAdapter::documentsSubdir): Dragon Age's
// BioWare/Dragon Age/packages/core/override, Divinity's Larian Studios/...
// /Mods. `sub` may name several levels; it is appended as given.
QStringList documentsDirs(const QString &prefixUserDir, const QString &sub = {});

// Map "<lib>/steamapps/common" roots (the shape game_profiles hands out for
// installed games) to their sibling "<lib>/steamapps/compatdata" roots.
// Inputs that don't end in "/steamapps/common" are skipped; result is
// de-duplicated, order preserved.
QStringList compatdataRootsFromCommon(const QStringList &commonRoots);

// The compatdata root that an install path implies, or empty when the path is
// not inside a Steam library. "<lib>/steamapps/common/<game>/Data" gives
// "<lib>/steamapps/compatdata" - which is the ONLY way to find the prefix of a
// game on a second drive, since Steam puts the prefix in the same library as
// the game and the default locations name only the first one.
QString compatdataRootForInstall(const QString &installPath);

// Does a remembered path inside a prefix still belong to one of `roots`?
//
// Steam keeps a game's prefix in the library the game itself is installed in.
// Move the game to another drive and Steam builds a FRESH prefix in the new
// library and leaves the old one behind - complete, readable, and no longer
// the one the game runs in. A remembered Plugins.txt guarded only by "the
// file is still there" therefore keeps choosing the abandoned copy, and the
// load order gets written somewhere the game will never read. Measured on a
// real install reinstalled onto a second NVMe: Data/ resolved to the new
// library while Plugins.txt still named the old one, a month stale.
//
// True for any path that is not inside a steamapps/compatdata at all: that is
// a path the user set by hand - a Heroic or Lutris prefix, a flatpak layout -
// and overriding a deliberate choice would be worse than the staleness.
bool prefixPathBelongsTo(const QString &path, const QStringList &compatdataRoots);

} // namespace proton
