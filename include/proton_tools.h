#pragma once

// proton_tools - run a Windows program inside a game's own Proton prefix, and
// know whether it can be done before trying.
//
// The Bethesda tooling (TexGen, DynDOLOD, xLODGen, xEdit) is Windows-only and
// has to see the game exactly as the game sees itself: the same prefix, so it
// finds Plugins.txt and Skyrim.ini under drive_c/users/steamuser, and the real
// Z:\ paths for Data/ and the mod library (wine_path.h). Steam records all of
// that in compatdata/<appid>/config_info when it sets the prefix up:
//
//   line 1  Proton version                  ("11.0-100")
//   line 2  a path inside that Proton build (".../Proton - Experimental/files/share/fonts/")
//   line 4  the Steam client install path   ("/home/x/.local/share/Steam")
//
// From line 2 the Proton root is whatever precedes "/files/", and <root>/proton
// is the runner: `proton run <exe> [args]` with STEAM_COMPAT_DATA_PATH naming
// the compatdata folder and STEAM_COMPAT_CLIENT_INSTALL_PATH present (its value
// is not checked by the script, its absence is a KeyError - heroic_launch.h
// has the experiment). SteamAppId/SteamGameId are set so a PROTON_LOG=1 added
// by hand lands in ~/steam-<appid>.log instead of being forced off.
//
// The prefix lives in the SAME Steam library as the game, which on a
// multi-drive machine is not the one under $HOME, so it is found by cutting
// the game's path (Data/ or the exe - the tools themselves live anywhere) at
// "/steamapps/" before trying the default libraries. That is the half of
// deploy_flow.cpp's launchViaProton that was worth sharing; the game launch
// still runs through it.
//
// Exit codes: `proton run` exits with the program's own code (sys.exit(rc)
// around subprocess.call), so a Command's exit code is the tool's. For the
// xEdit family that number means little - the tools judge themselves by their
// logs (tool_presets.h) - but it is at least not Proton's.
//
// resolvePrefix reads the filesystem (path-explicit, no settings, tests pass a
// temp library); build() is pure.

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

namespace proton_tools {

struct Prefix {
    QString appId;
    QString compatdata;  // ".../steamapps/compatdata/<appId>"
    QString runner;      // "<proton root>/proton", as config_info records it
    QString steamClient; // STEAM_COMPAT_CLIENT_INSTALL_PATH
    bool    runnerExists = false;
    // Why valid() is false, one word for the log: "no-appid", "no-compatdata",
    // "no-config-info", "config-info-short", "no-proton-root", "no-runner".
    QString            problem;
    [[nodiscard]] bool valid() const { return runnerExists && !runner.isEmpty(); }
};

// "$HOME/.local/share/Steam" and "$HOME/.steam/steam", the libraries tried
// when the anchor is not inside one.
QStringList defaultSteamLibraries();

// The prefix for `appId`, anchored on a path inside the game's Steam library
// (its Data/ folder or its exe). compatdata and runner are filled as far as
// config_info allows even when the runner file is gone, so a caller with a
// runner of its own (the one the running game uses) can still use the prefix.
Prefix resolvePrefix(const QString &appId, const QString &anchorPath,
                     const QStringList &fallbackLibraries = defaultSteamLibraries());

struct Command {
    QString                        program; // the runner, or the exe itself on Windows
    QStringList                    args;    // {"run", exe, args...}
    QList<QPair<QString, QString>> env;     // layered over subprocess::childEnvironment()
    QString                        workingDir; // the exe's own folder
    [[nodiscard]] bool             valid() const { return !program.isEmpty(); }
};

// Pure. Invalid when the prefix is or the exe is empty.
Command build(const Prefix &prefix, const QString &exePath,
              const QStringList &exeArgs = {});

// The exe run directly, no runner and no environment: what a native Windows
// build would do. The only place Q_OS_WIN is consulted is forThisOs().
Command buildNative(const QString &exePath, const QStringList &exeArgs = {});

// buildNative on Windows, build() everywhere else.
Command forThisOs(const Prefix &prefix, const QString &exePath,
                  const QStringList &exeArgs = {});

} // namespace proton_tools
