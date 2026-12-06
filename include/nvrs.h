#ifndef NVRS_H
#define NVRS_H

// nvrs - the engine facts for managing Fallout: New Vegas mods under nv-rs.
//
// nv-rs (github.com/slaterain/nv-rs) is Fallout: New Vegas's own program
// translated piece by piece into Rust: a native Linux binary that is pointed
// at an existing install and reads everything - Data/, the BSAs, the exe it
// checks the version of - from there. The Fallout equivalent of OpenMW and
// OpenGothic, and the only way these mods run natively on Linux.
//
// Its launcher has a mode for a mod manager's game, `play.sh --mod-manager`:
// the install's Data/ as the manager deployed it, and the plugin list the
// manager wrote into the game's Proton prefix - FalloutNV/plugins.txt under
// drive_c/users/<user>/AppData/Local, any spelling (crates/game-folders,
// prefix_local_appdata) - with file timestamps deciding the load order as the
// game does (crates/esm, load_order.rs). That is exactly what the Bethesda
// deploy here produces for Fallout: New Vegas, so the deploy is shared with
// the vanilla profile and only what RUNS the result differs. The saves and
// inis of that mode live in nv-rs's own folder, in a profile called `manager`
// (play.sh: documents=$own/$profile/Documents/My Games/FalloutNV), which is
// why the ini the archive list is written to is resolved here and not in a
// prefix.
//
// One rule changes what a modlist can hold: nv-rs is a Rust program and never
// loads an x86 DLL. xNVSE, JIP LN NVSE, JohnnyGuitar NVSE and UI Organizer
// are built into it; every other NVSE plugin, exe patcher or d3d9 wrapper has
// nothing to run it - play.sh says so at launch, once per DLL
// (nvse_not_built_in). The seeded forbidden list and the DLL check below are
// that rule, applied before the game is started rather than read out of a log
// afterwards.
//
// Pure where it can be: paths in, values out, QtCore only, so it is unit-tested.

#include "forbidden_mods.h"

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

namespace nvrs {

// The game id the nv-rs profile is registered under (game_adapters.cpp).
QString gameId();

// nv-rs's own folder: $XDG_DATA_HOME/nv-rs, else ~/.local/share/nv-rs - the
// program's own rule (crates/game-folders: "$XDG_DATA_HOME, else
// ~/.local/share"; a relative XDG_DATA_HOME is ignored, as the spec says).
QString ownDir();

// Where --mod-manager keeps the game's Documents, and so the Fallout.ini the
// engine reads in that mode. Made by nv-rs on the first such start; until then
// there is no ini to edit and the deploy says nothing, as it does for a prefix
// the game has never written (createIfMissing is false for this game).
QString managerIniDir();

// Is nv-rs on this machine: its own folder exists (made on the first start),
// or a program is where findProgram looks.
bool installed();

// The program to run: `stored` while it still exists, else the usual places
// (~/.local/bin/fnv-rs or nv-rs, then PATH). Empty when nothing is found.
QString findProgram(const QString &stored);

// What to run for a chosen file. play.sh and a wrapper script of the user's
// are run as they are. The nv-viewer binary itself is not: play.sh is what
// finds the game, keeps the profile and reads the plugin list, so a chosen
// binary maps to the play.sh beside it - ../play.sh in the release tarball
// (app/nv-viewer), ../../distribution/unix/play.sh in a source tree
// (target/release/nv-viewer). Empty when neither is there.
QString playShFor(const QString &chosen);

struct Command {
    QString                        program;
    QStringList                    args;
    QList<QPair<QString, QString>> env;
    QString                        workingDir;
    bool valid() const { return !program.isEmpty(); }
};

// The launch for `chosen`: `play.sh --mod-manager`, in play.sh's folder.
// NV_D3D9=wgpu goes in unless the environment names a renderer already:
// play.sh exports the sound and settings variables but not the renderer
// (Play.exe does that on Windows), and without it the run stops in frame 0
// with "no renderer chosen". NV_RS_PROGRAM names the binary when `chosen`
// was one, which is how play.sh is told to run that build.
Command commandFor(const QString &chosen);

// The files in a mod folder that have nothing to load them under nv-rs:
// every .dll (an NVSE plugin under nvse/plugins/, a d3d9 or dinput8 wrapper,
// the extender's own nvse_*.dll) and nvse_loader.exe. Relative to the folder,
// sorted, matched without case. Empty for a folder that is not there.
QStringList dllPayload(const QString &modDir);

// "I know this mod's DLLs do nothing here." One entry per mod folder, as the
// per-game setting keeps them (Settings::acknowledgedDlls): the folder, a tab,
// its dllPayload() joined with '|'. Silent while the payload is the same; a DLL
// added to the folder later is news again. acknowledge() replaces an older
// entry for the folder; prune drops entries whose folder is gone.
QString     ackEntry(const QString &modDir, const QStringList &dlls);
bool        isAcknowledged(const QStringList &entries, const QString &modDir,
                           const QStringList &dlls);
QStringList acknowledge(QStringList entries, const QString &modDir, const QStringList &dlls);
QStringList pruneAcknowledged(QStringList entries);

// The nv-rs profile's forbidden list as it starts (forbidden_mods.cpp loads
// it the first time; from then on the file is the user's). Three kinds of
// entry: the four that are built in, the NVSE DLL plugins every New Vegas
// list reaches for, and the exe patcher. Nexus ids as the pages give them.
QList<ForbiddenMod> forbiddenSeed();

} // namespace nvrs

#endif // NVRS_H
