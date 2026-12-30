#ifndef UE4SS_MODS_H
#define UE4SS_MODS_H

// ue4ss_mods - the file that makes a UE4SS script mod load.
//
// An Unreal game has two kinds of mod and only one of them needs anything
// written. A .pak mod drops into Content/Paks/~mods and the engine reads it
// with no loader at all. A SCRIPT mod - Lua or a DLL - is read by UE4SS, an
// injected dll the player installs themselves, and UE4SS loads only what
// `Mods/mods.txt` names:
//
//     <FolderName> : 1        enabled
//     <FolderName> : 0        present and switched off
//
// So a script mod placed in the right folder and left out of that file does
// nothing whatsoever, which is exactly the kind of silent nothing this app
// exists to stop. Avowed's adapter has carried a comment saying so since the
// game was added; this is that comment answered.
//
// -- Why not mod_order::merge -------------------------------------------
//
// Kingdom Come's and Conan's lists are one id a line, so merging them is a
// set union that keeps order, which is what mod_order::merge does. A
// mods.txt line is a name AND a flag, and the name is the key: an existing
// `Foo : 0` and our `Foo : 1` are the same mod, which merge() would see as
// two different strings and name twice. Hence a merge of its own here,
// keyed on the name.
//
// -- What is left alone --------------------------------------------------
//
// UE4SS ships mods of its own (BPModLoaderMod, ConsoleEnablerMod,
// ConsoleCommandsMod and the rest) and they are named in the file it
// installs. The player may have switched some off, and may have added lines
// for mods they manage by hand. All of that is the player's, so an entry
// this list does not own keeps its name, its flag and its position, exactly
// as mod_order::merge keeps a player's own entries.
//
// A line naming a folder that is no longer there - our mod, unticked and
// taken out again - is deliberately NOT removed or flipped. That is UE4SS's
// ordinary case: it is what the file looks like after anyone removes a mod
// by hand, the loader skips the entry, and rewriting what the player wrote
// to tidy up an entry the loader already ignores is not worth the risk of
// touching a line that was theirs.
//
// Qt Core only; tested off a QTemporaryDir.

#include "bethesda_deploy.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace ue4ss {

// The file UE4SS reads, inside the Mods folder.
extern const char *const kModsTxtName;

// One line of mods.txt, parsed. A line that is a comment, blank, or has no
// " : " is kept verbatim and reported as `raw` with an empty name, so
// rewriting the file cannot lose anything that was in it.
struct Entry {
    QString name;      // "" for a line this does not understand
    bool    enabled = false;
    QString raw;       // the line exactly as it was
};

// Parse the contents of a mods.txt. Order is the file's.
QList<Entry> parseModsTxt(const QString &text);

// The lines of the file to write: every existing entry in its own order and
// with its own flag, then the mods of `ours` that it did not already name,
// each `<name> : 1`. One of `ours` the file DOES name is switched on where it
// stands rather than moved to the end - UE4SS reads the file top to bottom,
// and a mod the player ordered deliberately keeps its place.
//
// `ours` is in list order. Comparison is case-folded: UE4SS is a Windows
// program and reads these names as Windows does.
QStringList modsTxt(const QList<Entry> &existing, const QStringList &ours);

struct Generated {
    QList<bethesda_deploy::DeploySource> sources;   // what was handed in, plus ours
    int         named  = 0;    // this list's script mods named in mods.txt
    int         kept   = 0;    // entries named before them and left alone
    QStringList modsFor;       // their folder names, in list order
};

// `sources` plus a mods.txt when at least one of them places a script mod.
//
// A script mod is recognised by where the routes aimed it: a source whose
// destination is `<modsSubdir>/<Name>` or below. `gameRoot` is read for the
// mods.txt already there, so it has to be the install as the player has it,
// with any earlier deployment taken out. `stagingDir` is emptied and
// rewritten. `label` is the row the generated file is deployed under, so
// undeploy takes it back out with everything else.
//
// The existing file is NOT consumed: the deploy backs up what it displaces
// and undeploy puts it back, which is what keeps the player's own lines
// recoverable.
Generated withGenerated(const QList<bethesda_deploy::DeploySource> &sources,
                        const QString &modsSubdir, const QString &gameRoot,
                        const QString &stagingDir, const QString &label);

} // namespace ue4ss

#endif // UE4SS_MODS_H
