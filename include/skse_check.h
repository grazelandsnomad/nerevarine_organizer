#ifndef SKSE_CHECK_H
#define SKSE_CHECK_H

// skse_check - whether the script-extender plugins on disk can run against
// the game that is installed.
//
// The case this exists for, measured on a real profile: Skyrim updated itself
// to 1.7.99, the user updated SKSE and the Address Library along with it, and
// the game still died at startup with
//
//   REL/ID.h(164): Unsupported address library format: 5
//   This means this script extender plugin is incompatible with the address
//   library available for this version of the game.
//
// Nothing in that message says which mod it is talking about, and it is not
// the mod anybody would suspect. SKSE was right, the Address Library was
// right; what was wrong was every OTHER plugin. The address library ships one
// database per game version, each stamped with a format number, and the one
// for 1.7.99 is format 5 while every database before it is 1 or 2. A plugin
// compiled before that format existed reads the header, does not recognise
// it, and stops the game. Eight mods were in that state and the dialog named
// none of them - it named a DLL, and the first one to load at that.
//
// What can be known for certain, all of it already on disk:
//
//   * the game's own version, out of the executable (see pe_info)
//   * the format of each address-library database, out of its first bytes
//   * for each plugin, when it was built and whether it uses the address
//     library at all - a plugin that scans for byte signatures instead is
//     untouched by any of this and must not be blamed for it
//
// What cannot: whether a given plugin's compiled-in code accepts format 5.
// There is no field for it. So the rule is chronological and says so: a
// plugin built before the game version existed was not built for it.
//
// Except where the script extender itself has already decided. SKSE 2.3 added
// a flag for exactly this question - kVersionIndependentEx_AddressLibraryV5,
// "I read the new encoding" - and refuses any address-library plugin built
// before its cut-off that does not set it, without the game ever reaching the
// address library. So the record is read first and the dates only cover the
// window SKSE trusts blindly; and a refusal is reported as what it is, since
// the game runs afterwards without that plugin rather than stopping.
//
// Measured again a week later, that sentence was wrong. Skyrim went to
// 1.7.104, which kept format 5, and "built before the executable" listed
// Engine Fixes - built for 1.7.99 the day before, reading format 5, running
// on 1.7.104 unchanged - beside three mods that really were behind, under a
// heading that blamed the game version. The line is the format's, not the
// executable's. Its date is written nowhere, so it is bounded from above by
// the oldest same-format database's file stamp and by the oldest plugin that
// declares a runtime of that format, and never moved later than the
// executable's own stamp; a plugin declaring such a runtime is taken at its
// word whatever its date. When this very game version introduced the format,
// the executable's stamp is the line, as before.
//
// Pure. Facts in, findings out, no filesystem and no wording - the sentences
// live in the dialog as literal T() keys so the parity check can see them.

#include "pe_info.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>

namespace skse_check {

// One versionlib-<runtime>.bin / version-<runtime>.bin from the Address
// Library, identified by the header it starts with.
struct Database {
    QString          file;
    pe_info::Version runtime;
    int              format = 0;
    // The file's modification time. Not a build stamp - a .bin carries none -
    // but a deployed link resolves to the mod library's copy, which keeps the
    // archive's own time (the 1.7.99 database says 2026-08-20, the 1.6.x ones
    // 2024). A copy made at deploy time says when it was copied instead, which
    // evaluate() is safe against: it never moves a date later than the
    // executable's own stamp.
    QDateTime        stamp;
    bool valid() const { return format > 0 && runtime.valid; }
};

// One .dll in the game's script-extender plugin folder, with the mod that put
// it there.
struct Plugin {
    QString             file;      // "EngineFixes.dll"
    QString             mod;       // owning mod, empty if the manifest has none
    QDateTime           built;
    pe_info::SksePlugin declared;
};

struct Facts {
    pe_info::Version game;          // from the game executable
    QDateTime        gameBuilt;     // its linker stamp
    QString          loaderFile;       // "skse64_1_7_99.dll", if one is there
    pe_info::Version loaderRuntime;    // the runtime that name claims
    // Set by gather() when no *se64_loader.exe / *se_loader.exe sits in the
    // game root. Default false so tests constructing Facts directly without a
    // disk scan stay unaffected unless they exercise the missing-exe path.
    bool             loaderExeMissing = false;
    QList<Database>  databases;
    QList<Plugin>    plugins;
    // Fallback date anchor: the newest address-library database's file
    // stamp, used when the game executable carries no usable one.
    QDateTime        newestDatabase;
};

struct Stale {
    // What the user will actually see. The script extender decides this
    // itself for plugins built before its cut-off (see kSkseTrustsBuildsFrom
    // in the .cpp): it refuses them with "A DLL plugin has failed to load
    // correctly" and the game then runs without them. The ones it lets
    // through are the ones that reach the address library and stop the game.
    // Two outcomes, two sentences: "your game will not start" is false for
    // half of this list and sends people to fix the wrong thing.
    enum class Outcome { StopsTheGame, RefusedBySkse };

    QString          mod;
    QString          file;
    QDateTime        built;
    Outcome          outcome = Outcome::StopsTheGame;
    // The runtime the plugin's own record names, when it names a real one.
    // Authors who set an independence flag sometimes leave a placeholder
    // there (MergeMapper says 1.0.0), so it is only ever extra weight behind
    // the build date, never the reason on its own. Always older than
    // Findings::formatSince: a record naming that runtime or a later one
    // keeps the plugin off the list.
    pe_info::Version declaredFor;
};

struct Findings {
    pe_info::Version game;
    QList<Stale>     stale;
    bool             loaderMismatch  = false;
    // True when SKSE plugin DLLs are deployed in Data/SKSE/Plugins but the
    // script extender itself (either its runtime DLL or its loader exe) is
    // missing from the game root - without it, Start falls back to the game's
    // launcher and none of those plugins load.
    bool             missingLoader   = false;
    int              pluginCount     = 0;
    // The script extender found beside the game, and the runtime it hooks.
    // Carried even when it matches, because "the extender is not what is out
    // of date here" is only worth saying with the file name behind it.
    QString          loaderFile;
    pe_info::Version loaderRuntime;
    bool             missingDatabase = false;
    int              databaseFormat  = 0;   // the format that triggered `stale`
    // The first game version, among the databases on disk, whose address
    // library has the format the game's own does. Equal to `game` when this
    // version introduced it (1.7.99, format 5); older when the game kept a
    // format it inherited (1.7.104, still 5) - which is when "built for an
    // older version of the game" stops being the reason, and the dialog has
    // to say what is.
    pe_info::Version formatSince;
    // The date a plugin had to be built on or after to be left alone.
    QDateTime        anchor;
    // How `stale` splits by outcome, so the dialog can say it without
    // counting rows itself.
    int              refused  = 0;
    int              stopping = 0;

    bool empty() const {
        return stale.isEmpty() && !loaderMismatch && !missingLoader
               && !missingDatabase;
    }
};

// Read a database's header: format, then the runtime it is for. Needs the
// first 20 bytes; anything shorter comes back invalid.
Database parseAddressLibraryHeader(const QByteArray &head,
                                   const QString &file = QString());

// Read the facts off disk. FS-touching but path-explicit - every location is
// the caller's to resolve and there is no $HOME, no QSettings and no global
// state here - so the same call a launch makes is the one a test or a probe
// can make against a real install.
//
// `owners` maps a Data-relative path, lowercased, to the mod that deployed it;
// the deploy manifest already records exactly that. A file with no entry keeps
// an empty mod rather than being guessed at.
Facts gather(const QString &gameExePath, const QString &gameRoot,
             const QString &pluginsDir, const QHash<QString, QString> &owners);

// The verdict. Findings are ordered by mod name so the dialog is stable.
Findings evaluate(const Facts &facts);

} // namespace skse_check

#endif // SKSE_CHECK_H
