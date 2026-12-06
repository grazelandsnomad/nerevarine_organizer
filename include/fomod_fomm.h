#pragma once

// fomod_fomm - READING, not running, Nexus Mod Manager's and FOMM's old
// "scripted" FOMOD installers.
//
// Most FOMODs are an XML file the wizard reads (fomodwizard.h). A few older
// mods ship a C# program instead: `fomod/script.cs`, a subclass of FOMM's
// `FalloutNewVegasBaseScript`, which draws its own WinForms pages and calls
// back into the manager to copy files. Running one would mean hosting a .NET
// runtime AND reimplementing FOMM's whole installer API - a Windows mod
// manager inside this one - so nothing here runs them, and no mod manager on
// Linux does. The mod then installs exactly as it came, with its options still
// in their own folders, which looks finished and loads almost nothing:
// Fallout Character Overhaul 3.0 keeps its entire overhaul in `Main/`, so the
// game looks for `Data/Main/textures` and finds nothing.
//
// It does not have to be run. What such a script DOES is declarative - a flat
// list of calls naming a source and where it goes:
//
//     //Must Be Installed
//     InstallFolderFromFomod("Main/meshes","meshes");
//     InstallFileFromFomod("FCOMaster.esm");
//     //Teeth Textures - Clean - Page 2
//     if (checkCT == true)
//         InstallFolderFromFomod("TeethClean/textures","textures");
//
// and which of them are alternatives is in its click handlers, where picking one
// unticks another:
//
//     checkboxCT.Click += delegate(object sender, EventArgs args) {
//         checkCT = buttonCheck(ref checkboxCT, checkCT);
//         if (checkDT == true) checkDT = buttonCheck(ref checkboxDT, checkDT);
//     };
//
// with a comment above each block naming the page and the option, because the
// generator these scripts come from writes them that way. So the script is
// parsed, its options are offered as checkboxes (fommwizard.h), and the picks
// become the same fomod_install::Plan the XML wizard produces - the existing
// worker then does the copying and promotes the result. Parsing beats
// emulating: no runtime, no API, no WinForms.
//
// Qt Core only, so every rule here is tested against sources built in the test.

#include "bain_hint.h"
#include "fomod_install.h"

#include <QList>
#include <QSet>
#include <QString>

namespace fomod_fomm {

// One copy the installer performs. `src` is relative to the mod root as the
// script spells it (backslashes normalised); `dst` is where it goes, relative
// to the install dir, and is empty for a file that keeps its own name.
struct Step {
    QString src;
    QString dst;
    bool    isFolder = true;   // which call it came from; the disk decides in copiesFor
};

// One option the installer offers: the page it sits on, its name there, and
// the copies it performs. `mandatory` is the block the script performs
// whatever the user picks ("Must Be Installed").
struct Option {
    QString     page;
    QString     name;        // empty when the comment named only a block
    bool        mandatory = false;
    QList<Step> steps;
    // The script's own variable for this option, from the guard its install
    // block sits behind ("if (checkCT == true)"). Empty for the mandatory
    // block, which has no guard. It is the identity the click handlers use,
    // and the only one that survives between the script's two sections: the
    // comments do not match across them ("Clean" in the install block,
    // "Clean Textures" in the handlers).
    QString     var;

    // Stable across a reinstall, so a remembered pick still finds its option
    // after the mod is re-downloaded.
    QString key() const;
};

// `fomod/script.cs` (or `script.vb`) under `modRoot`, empty when there is
// none. Case-insensitive, as the archives are authored on Windows.
QString scriptPath(const QString &modRoot);

// The script's text, empty when it cannot be read.
QString readScript(const QString &modRoot);

// The options the script treats as alternatives, as its click handlers say:
// a handler that unticks another option's variable when its own is picked
// ("if (checkDT == true) checkDT = buttonCheck(...)" inside checkboxCT's).
// Each set holds two or more Option::key()s; a script whose handlers touch only
// their own variable yields nothing and every option stays independent.
//
// Read, not guessed: the page an option sits on says nothing about this - FCO's
// "Other Options" page is additive while its "Teeth Textures" page is a choice.
QList<QSet<QString>> exclusiveGroups(const QString &source, const QList<Option> &options);

// Every option `source` offers, in the order the script performs them. Empty
// when the source holds no such calls - then it is not one of the generated
// kind and the caller must fall back to a plain install. Calls that span more
// than one line are not read: no generated script writes them that way.
QList<Option> parse(const QString &source);

// The copies for the mandatory options plus the picked ones, in script order,
// so a later option overwrites an earlier one exactly as the installer would.
//
// `archiveRoot` is consulted for two things the script cannot be trusted on: a
// source it names that the archive does not have is left out, and whether a
// source is a folder is decided by the disk (FCO passes a FILE to the folder
// call - `InstallFolderFromFomod("NoNPCEdits/FCOMaster.esm","FCOMaster.esm")`).
QList<fomod_install::PlannedCopy> copiesFor(const QList<Option> &options,
                                            const QSet<QString> &pickedKeys,
                                            const QString &archiveRoot);

// What is known about one option before the user decides: whether its name
// names a mod the modlist has, and whether the download holds its files at all.
struct Verdict {
    bain::PackageVerdict mod;               // Unknown unless the name said something
    bool                 available = true;  // false: nothing of it is in the download
};

// The masters the plugins of `o` declare that nothing here can supply: not the
// game's own (`gamePluginsLower`, which no modlist lists) and not a plugin this
// same archive installs - FCO's patches all name FCOMaster.esm, which its
// mandatory block provides, and `all` is what clears it. The rule and its
// reason are bain::foreignMasters', which cannot be reused: it reads
// Morrowind's TES3 headers, while these are the TES4 header of Oblivion
// through Starfield (plugins::readMasters).
//
// Hard evidence about an option, and the only kind available for a name like
// "Project Brazil": its patch declares ProjectBrazil.esm, so without that mod
// the plugin cannot load whatever the option is called.
QStringList foreignMasters(const Option &o, const QList<Option> &all,
                           const QString &archiveRoot,
                           const QSet<QString> &gamePluginsLower);

// A verdict per option, in `options` order. Mandatory options are never judged
// - they are not the user's to choose - and come back Unknown and available.
//
// The modlist half is bain_hint/mod_match, the matchers the other two pickers
// use, so all three answer this question the same way - and asymmetrically,
// which is the point:
//
//   POSITIVE  the modlist is asked about the option's name directly
//             (mod_match::installedUnderAnyName). A hit is a fact and needs no
//             licence, so a one-word companion name - "Delilah", "Willow" - is
//             matched and the option is offered ticked.
//   MISS      only bain::judgeOne may say it, which needs a marker ("Patch for
//             X") and a target it is confident of. Everything else stays
//             Unknown and silent, because most option names are variants, not
//             mods: reading a miss off "Hair Textures", "No NPC Edits" or
//             "Clean" would badge half an installer as missing mods.
//
// `available` is the existence test copiesFor already applies, lifted so the
// picker can say it: Fallout Character Overhaul's own installer asks for
// "BrrezePatch/textures" - a typo for BreezePatch - so that option can copy
// nothing, and silently doing nothing is the one outcome worth naming.
//
// The masters of the plugins an option installs are the third input, and they
// outrank both of the above wherever they are readable: see foreignMasters.
// `availablePluginsLower` is every plugin filename the MODLIST provides, lower
// -cased, and `gamePluginsLower` every one the installed GAME does. Both EMPTY
// or COMPLETE, never partial: a half-filled set makes a satisfied master look
// unsatisfiable, which is the one direction that unticks something wanted. An
// empty `availablePluginsLower` turns the master pass off and leaves the name
// pass alone.
QList<Verdict> judge(const QList<Option> &options, const QString &archiveRoot,
                     const QStringList &installedModNames, const QString &ownModName,
                     const QSet<QString> &availablePluginsLower = {},
                     const QSet<QString> &gamePluginsLower = {});

} // namespace fomod_fomm
