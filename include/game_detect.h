#ifndef GAME_DETECT_H
#define GAME_DETECT_H

// game_detect - which of the games we support does this machine actually have?
//
// The game dropdown used to list a hardcoded set of adapters whether or not the
// user owned any of them. Answering "is it installed" honestly needs three
// things the old code did not have: somewhere to put the answer, a way to pay
// for it off the UI thread, and a rule for telling apart two editions that
// share one install.
//
// -- Cost -------------------------------------------------------------------
//
// The per-game locators in GameProfileRegistry each rebuild the whole store
// picture from scratch: steamLibraryRoots() re-reads and re-parses
// libraryfolders.vdf, findGogGameExe re-parses Heroic's GOG library cache
// (megabytes) and then brute-forces a grid of 8 roots x 5 folder spellings.
// Run once per game over the full catalogue that is thousands of syscalls and
// dozens of JSON parses, and scan_cache.h records this kind of library at
// 8.1 ms per directory stat and 103 ms per directory open.
//
// So the store evidence is gathered ONCE into a Roots, and every game is
// answered from it. The cascade is also ordered by price: a path the profile
// already recorded costs one stat and ends it, and the expensive GOG/Lutris
// legs only run for a game Steam did not account for.
//
// -- The edition problem ----------------------------------------------------
//
// Skyrim Special Edition and Anniversary Edition are two adapters sharing one
// Steam app, one folder and one SkyrimSE.exe. Nothing on disk separates them
// except that exe's own FileVersion - 1.5.97 is SE, 1.6 and up is AE - so a
// pure path check reports BOTH installed for everyone. Adapters that need it
// say so with GameAdapter::editionNeedsRuntime(), and only those pay for the
// version read (game_runtime::probe reads the whole executable, 37 MB for
// Skyrim). The read is memoised by path, so the SE/AE pair costs one read.
//
// -- Defaults ---------------------------------------------------------------
//
// Presence::Unknown is 0 and is what any absent or older cache entry reads
// back as. Unknown means "nobody has looked", which is NOT "not installed":
// a default meaning absent would empty the dropdown for every existing
// install the first time a new build ran. The menu shows Unknown games.
//
// Qt Core only, and every location is an argument, so tests can point the
// whole thing at a QTemporaryDir without a window.

#include "pe_info.h"
#include "store_scan.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

class GameAdapter;

namespace game_detect {

enum class Presence : int {
    Unknown   = 0,   // not looked at yet - see the Defaults note above
    Installed = 1,
    Missing   = 2,
};

struct Result {
    Presence         presence = Presence::Unknown;
    QString          exePath;                 // existence-checked when set
    pe_info::Version runtime;                 // only where the adapter asks
    // False only when the install found is definitely the sibling edition's
    // (an SE profile on a 1.6+ install). True whenever we cannot tell.
    bool             editionMatches = true;
    // The profile already has mods in it. Keeps a game the user has modded
    // visible even when the install has moved or gone.
    bool             hasMods        = false;
    // The engine this profile plays through is installed
    // (GameAdapter::runtimePresent). False only for a game that runs through a
    // separate program - nv-rs - on a machine without it: the install found is
    // the vanilla game's, which has an entry of its own.
    bool             runtimePresent = true;

    bool installed() const { return presence == Presence::Installed; }
    // What the Manage games dialog asks: may this game be marked as found here?
    bool detected()  const
    {
        return presence != Presence::Missing && editionMatches && runtimePresent;
    }
};

// Everything the store layer knows, read once and shared by every game.
// Building it is the expensive part; probe() against it is cheap.
struct Roots {
    QStringList                            steamAppsDirs;
    QStringList                            steamCommonDirs;
    QList<store_scan::HeroicInstall>       heroic;
    QHash<QString, store_scan::StoreTitle> heroicTitles;
    // Only those that exist, so the GOG folder grid can be skipped entirely
    // on the usual machine that has none of them.
    QStringList                            gogRoots;
};

// Reads libraryfolders.vdf, Heroic's installed.json and its library cache.
// Blocking and I/O heavy: call it on a worker, never on the UI thread.
Roots gatherRoots();

// The usual GOG install roots, existence-filtered. Exposed for tests.
QStringList existingGogRoots();

// One game's answer. Blocking; `roots` supplies the shared store evidence.
Result probe(const GameAdapter *a, const Roots &roots);

// Every adapter in `games`, keyed by adapter id. Blocking - this is the
// function a worker runs.
QHash<QString, Result> sweep(const QList<const GameAdapter *> &games,
                             const Roots &roots);

// -- Persistence (QSettings, `gamedetect/<id>/...`) -------------------------
//
// So the first paint after launch shows the last known answer instead of an
// empty menu. The stored exe size and mtime invalidate the version read when
// the game is patched or reinstalled.

QHash<QString, Result> loadCache();
void                   saveCache(const QHash<QString, Result> &results);

} // namespace game_detect

#endif // GAME_DETECT_H
