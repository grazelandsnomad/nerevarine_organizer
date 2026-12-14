#ifndef SAVE_CHECK_H
#define SAVE_CHECK_H

// save_check - will the save behind "Continue" still load?
//
// A Bethesda save records the exact plugin list it was made with, in order,
// because every form id in it is an index into that list. Take a plugin away
// and the indices behind it mean something else; take 277 away and the game
// dies on the loading screen with nothing written down anywhere.
//
// That happened on 2026-12-14. A save from a year earlier needed 401 plugins
// and 277 of them were no longer in Data/ at all - the list had been rebuilt
// since. The game started fine, every script-extender plugin loaded, the
// Creation Club content re-indexed, and then "Continue" crashed. Finding out
// why meant decoding the save by hand, because nothing on the machine knew.
//
// The manager already holds both halves of that answer before the game is
// started: the load order it just deployed, and a saves folder it can resolve
// (proton_paths::myGamesDirs). This module reads the one fact it was missing.
//
// Pure in the way skse_check and kid_check are pure: a path goes in, values
// come out. No QSettings, no widgets, no global state, so the call a launch
// makes is the call a test makes.
//
// What a save looks like, as verified against a real Skyrim SE file:
//
//   0     "TESV_SAVEGAME"
//   13    headerSize (u32)
//   17    version(4) saveNumber(4) playerName(wstring) playerLevel(4)
//         playerLocation(wstring) gameDate(wstring) playerRaceEditorId(wstring)
//         playerSex(2) curExp(4) lvlUpExp(4) filetime(8)
//         shotWidth(4) shotHeight(4) compressionType(2)
//   then  screenshot, shotWidth * shotHeight * 4 bytes
//   then  uncompressedLen(u32) compressedLen(u32)
//   body  formVersion(1) pluginInfoSize(4) count(1) wstring[count]
//         lightCount(2) wstring[lightCount]
//
// The plugin table sits at the very front of the body, so a save whose body
// is 24 MB is read by decompressing about 200 KB of it and stopping. That
// matters: this runs on every launch.

#include <QDateTime>
#include <QByteArray>
#include <QString>
#include <QStringList>

namespace save_check {

// How the body after the header is stored. A save that says anything else is
// reported unreadable rather than guessed at - a wrong guess here invents a
// plugin list, and a plugin list is what the whole verdict rests on.
enum class Compression { None = 0, Zlib = 1, Lz4 = 2 };

// One save, as far as this needs to know it.
struct Save {
    QString     file;        // file name only, for the message
    QString     character;   // "Siegfried"
    QString     location;    // "Moorside Inn"
    int         level = 0;
    QDateTime   saved;       // the file's own time; the in-game date is not one
    // Full plugins then light ones, in the order the save lists them. That
    // order is load order at the time, and is what the form ids index.
    QStringList plugins;
    bool        valid = false;
};

// The masters every Skyrim save names and no load order file lists: Plugins.txt
// holds only what the user can turn off. A diff that does not know this reports
// Skyrim.esm as missing, which is both alarming and wrong.
QStringList implicitMasters();

// Read one save. Invalid for anything that is not a save, is truncated, or is
// stored a way this cannot read.
Save read(const QByteArray &image, const QString &fileName = {});

// The newest save in `savesDir` by modification time, read. Invalid when the
// folder is absent or holds none - a profile that has never been played is not
// a problem to report.
Save readNewest(const QString &savesDir);

struct Findings {
    Save        save;
    // Named by the save, absent from the load order, and not an implicit
    // master. In the save's own order, so the first one listed is the earliest
    // thing to go wrong.
    QStringList missing;
    int         needed = 0;   // how many the save names in total

    // Nothing to say: no readable save, or every plugin it needs is there.
    bool empty() const { return !save.valid || missing.isEmpty(); }
};

// The Creation Club content the game loads by itself, read from the "*.ccc"
// file beside Data/. Seventy-five of them on a stock Anniversary Edition, and
// no load order file names one: the game reads that list whatever the manager
// wrote. Leave them out of the comparison and every save looks like it is
// missing the Fishing and Saints & Seducers plugins.
QStringList creationClubPlugins(const QString &gameRoot);

// The plugins a Plugins.txt names, asterisks stripped. The game's own file is
// the last word on what loads, and it is not the same list the manager keeps:
// on a real profile seven .esl files were active in Plugins.txt and absent
// from the managed order, and four of them were named by the save - which
// reported four mods gone that were sitting in Data/ and loading. Union both.
QStringList activePlugins(const QString &pluginsTxtPath);

// Compare a save against the plugins that will actually load. `loadOrder` is
// matched without case, as Windows would, and implicitMasters() is folded in
// for you. The caller is responsible for adding creationClubPlugins() - the
// one thing here that needs the game folder, and so cannot be done from the
// save alone.
Findings evaluate(const Save &save, const QStringList &loadOrder);

// Exposed for its own test: LZ4 block decoding, stopping once `want` bytes are
// out. A match may overlap the output it is copying from - that is ordinary in
// LZ4 and is the case a byte-wise copy gets right and a memcpy does not.
QByteArray lz4Decode(const QByteArray &src, int want);

} // namespace save_check

#endif // SAVE_CHECK_H
