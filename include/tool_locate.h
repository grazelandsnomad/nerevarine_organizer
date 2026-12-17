#pragma once

// tool_locate - where a Windows tool already is on this machine, so a user who
// ran TexGen, DynDOLOD or xEdit by hand is not asked for a folder the app can
// see for itself.
//
// What a previous run leaves behind (checked on the real machine, 2026-12-17):
// the tool folder holds the exes and, once it has run, Logs/DynDOLOD_SSE_log.txt
// whose session opens with "Using Skyrim Special Edition Data Path: Z:\...\Data\"
// and "Using Output Path: Z:\...\DynDOLOD_Output\". So a folder can be
// CONFIRMED as the DynDOLOD that generated for this very game. The output it
// wrote says nothing about where the tool is (the plugin header only names the
// version), and DynDOLOD writes no registry; xEdit does, as the script file
// association in the prefix's user.reg, written by the last xEdit run there.
//
// The search is bounded, never a disk walk. Two kinds of root, one listing
// each, name-filtered: the user's folders (Downloads, home, Documents, Games,
// the desktop, the app's own tools folder, the folder beside a tool already
// known) are looked into one level deeper under subfolders whose name suggests
// tools or mods - that is where "Downloads/dyndolod_whatever/DynDOLOD" lives;
// the mod library, its parent, the game folder, the Steam libraries and the
// parents of the *_Output rows are listed one level only, since their
// subfolders are mods and games by the hundred. A name-filtered
// QDir::entryList costs the one opendir, and a folder that passes the name
// filter costs one stat per exe name - the budget a spinning disk sets
// (100 ms per cold opendir, 8 ms per stat; mods-library-location in memory).
//
// Ranking: tier 3, its log names this profile's Data folder (or the registry
// names it); tier 2, it ran for this game tag from somewhere else; tier 1, the
// exes are there. The preset exe lists also accept the 2.x names (TexGen.exe,
// DynDOLOD.exe), so within a tier a 3.x marker (DynDOLOD_QuickStart.html or
// Summary/) wins, then the newest log, then the shallowest path. firm() says
// whether a hit may be stored without asking: tier 2 or better, or the only
// folder with the exes at all.
//
// Qt Core only; no settings, no UI. The wording lives with the flow.

#include <QDateTime>
#include <QString>
#include <QStringList>

namespace tool_locate {

struct Request {
    QString     key;           // "dyndolod" | "xedit" | "xlodgen" (LodFlow::toolDirKey)
    QStringList exeCandidates; // the exe looked for, preferred first, exact spelling
    QStringList alsoRequired;  // one of these must be there too (dyndolod: TexGen's)
    QStringList folderHints;   // extra folder-name patterns ("*sseedit*"), case-insensitive
    QString     logRelPath;    // the tool's log, relative: "Logs/DynDOLOD_SSE_log.txt"
    QString     gameTag;       // "SSE": for the evidence text
    QString     dataDir;       // this profile's Data/; a log naming it confirms the folder
    QStringList roots;         // looked into two levels (defaultRoots().deep)
    QStringList shallowRoots;  // listed one level (defaultRoots().shallow)
    QStringList siblingsOf;    // folders whose parent is looked into too (the other tool's)
    QString     registryFile;  // "<compatdata>/pfx/user.reg", for xEdit's association
};

struct LogFacts {
    bool      present = false;
    QString   dataDir;   // "Using ... Data Path:" of the last session, Linux form
    QString   outputDir; // "Using Output Path:", Linux form
    QDateTime written;   // the log's last modification
};

struct Candidate {
    QString     dir;      // empty when nothing was found
    int         tier = 0; // 3 confirmed for this game, 2 ran for this tag, 1 exes only
    bool        fromRegistry = false;
    LogFacts    log;
    QString     evidence;     // one English sentence for the application log
    QStringList alternatives; // the other folders with the exe, best first

    [[nodiscard]] bool firm() const
    {
        return tier >= 2 || (tier == 1 && alternatives.isEmpty());
    }
};

// The usual places, existing only, deduplicated. `deep`: Downloads, home,
// Documents, Games, the desktop, the app's tools folder. `shallow`: the
// library and its parent, the game folder and its Tools, every Steam library
// and its Tools, the parent of each row path ending in "_Output".
struct Roots {
    QStringList deep;
    QStringList shallow;
};
Roots defaultRoots(const QString &modsDir, const QString &gameRoot,
                   const QStringList &rowPaths);

// The first of `candidates` present in `dir`, matched without case (one
// listing); its path. For a folder already chosen, not for the search.
QString exeIn(const QString &dir, const QStringList &candidates);

// The last session of `<toolDir>/<logRelPath>` read for its Data and Output
// paths. present=false when there is no such file (or it is absurdly large).
LogFacts logFacts(const QString &toolDir, const QString &logRelPath);

// The folder of the exe Wine's user.reg associates with the tool's scripts
// (`@="Z:\\...\\xTESEdit.exe \"%1\""`, backslashes doubled), when that exe is
// one of `exeCandidates` and still exists. Empty otherwise.
QString fromRegistry(const QString &userReg, const QStringList &exeCandidates);

Candidate find(const Request &req);

} // namespace tool_locate
